"""Switch contracts and production split-query visibility (host C fixture)."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = next(p for p in Path(__file__).resolve().parents if (p / 'android/host').is_dir())
HOST = Path(os.environ.get('W6_HOST', ROOT / 'android/host'))


class RenderSwitchTests(unittest.TestCase):
    def test_switch_contracts(self):
        query = (HOST / 'rhi_vk_queries.inc').read_text()
        context = (HOST / 'rhi_vk_context.inc').read_text()
        gl = (HOST / 'd3d9_gl.c').read_text()
        self.assertIn('vk_userdata_switch("vulkan-no-precise", 0)', query)
        self.assertIn('[vk] vulkan-no-precise=%d', query)
        self.assertIn('int no_precise = vk_no_precise_enabled();', context)
        self.assertIn('!!features.occlusionQueryPrecise && !no_precise', context)
        self.assertIn('static int gles_ring4 = -1;', gl)
        self.assertIn('if (gles_ring4 >= 0) return;', gl)
        self.assertIn('gles_ring4 = 0;', gl)
        self.assertIn('"%s/gles-ring4"', gl)
        self.assertIn('[gl] gles-ring4=%d', gl)
        self.assertIn('ring_switch_init();', gl)
        self.assertIn('(gles_ring4 == 1 ? 4u : 3u)', gl)
        self.assertIn('ring_fence_flushed[ring_segment] || waits > 0', gl)
        self.assertIn('ring_fence_flushed[i] = 1;', gl)
        self.assertIn('UINT64_C(10000000000)', gl)

    def test_ring_waits(self):
        if os.name == "nt" and not shutil.which("cc"):
            self.skipTest("host C fixture requires cc")
        gl = (HOST / 'd3d9_gl.c').read_text()
        start = gl.index('static void ring_frame_end(void)')
        end = gl.index('\nstatic void ring_release', start)
        fixture = r"""
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
typedef unsigned GLenum;
typedef uintptr_t GLsync;
#define GL_SYNC_GPU_COMMANDS_COMPLETE 1
#define GL_SYNC_FLUSH_COMMANDS_BIT 2
#define GL_ALREADY_SIGNALED 3
#define GL_CONDITION_SATISFIED 4
#define GL_WAIT_FAILED 5
#define RING_SEGMENTS (gles_ring4 == 1 ? 4u : 3u)
static int gles_ring4, ring_state = 1, calls, timeout_once;
static uint32_t ring_segment, ring_used;
static GLsync ring_fence[4];
static unsigned char ring_fence_flushed[4];
static uint64_t ring_overflows, ring_overflow_log_ns;
static unsigned flags_seen[4];
static uint64_t void_perf_now_ns(void) { return 100; }
static void void_log(const char *fmt, ...) { (void)fmt; }
static void glDeleteSync(GLsync s) { (void)s; }
static GLsync glFenceSync(unsigned a, unsigned b) { (void)a; (void)b; return 10; }
static unsigned glGetError(void) { return 0; }
static GLenum glClientWaitSync(GLsync s, unsigned flags, uint64_t ns) {
    assert(s && ns == 1000000000ull);
    flags_seen[calls++] = flags;
    if (timeout_once && calls == 1) return 0;
    return GL_ALREADY_SIGNALED;
}
/* PRODUCTION */
int main(void) {
    ring_fence[1] = 20; ring_fence_flushed[1] = 1;
    ring_frame_end(); assert(ring_segment == 1 && calls == 1 && flags_seen[0] == 2);
    gles_ring4 = 1; ring_segment = 3; ring_fence[0] = 20; ring_fence_flushed[0] = 1;
    calls = 0; ring_frame_end(); assert(ring_segment == 0 && calls == 1 && flags_seen[0] == 0);
    ring_segment = 0; ring_fence[1] = 20; ring_fence_flushed[1] = 0;
    calls = 0; timeout_once = 1; ring_frame_end();
    assert(calls == 2 && flags_seen[0] == 2 && flags_seen[1] == 0);
    return 0;
}
""".replace('/* PRODUCTION */', gl[start:end])
        with tempfile.TemporaryDirectory(prefix='ut3-w6-ring-') as tmp:
            source, binary = Path(tmp) / 'ring.c', Path(tmp) / 'ring'
            source.write_text(fixture)
            subprocess.run(['cc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                            str(source), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True, timeout=30)

    def test_split_query_visibility(self):
        if os.name == "nt" and not shutil.which("cc"):
            self.skipTest("host C fixture requires cc")
        fixture = (ROOT / 'tests/test_rhi_query_vk.c').read_text()
        fixture = fixture.replace('return "/nonexistent/ut3-query-fixture";',
                                  'return getenv("W6_USERDATA");')
        fixture = fixture.replace('/* PRODUCTION_VK_QUERIES */',
                                  (HOST / 'rhi_vk_queries.inc').read_text())
        fixture = fixture.replace('vk.precise_occlusion = 1;',
                                  'vk.precise_occlusion = !vk_no_precise_enabled();')
        fixture = fixture.replace('samples == 6328',
                                  'samples == (vk_no_precise_enabled() ? 1u : 6328u)')
        with tempfile.TemporaryDirectory(prefix='ut3-w6-query-') as tmp:
            tmp = Path(tmp)
            source, binary = tmp / 'query.c', tmp / 'query'
            source.write_text(fixture)
            subprocess.run(['cc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
                            '-Wno-unused-function', '-I' + str(ROOT / 'reference/dxvk/include/vulkan/include'),
                            str(source), '-o', str(binary)], check=True)
            for value in (None, '0', '1'):
                switch = tmp / 'vulkan-no-precise'
                if value is not None:
                    switch.write_text(value)
                env = dict(os.environ, W6_USERDATA=str(tmp))
                subprocess.run([str(binary)], env=env, check=True, timeout=30)


if __name__ == '__main__':
    unittest.main()
