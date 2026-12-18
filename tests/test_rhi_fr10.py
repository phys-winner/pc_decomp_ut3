"""FR10 regressions against an actually patched scratch host; optional frozen proof."""
from pathlib import Path
import os
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / "android/host"
FROZEN = ROOT / "build/relay-20261202/snap-RH10"


def function(source, signature):
    start = source.index(signature)
    end = source.index("{", start) + 1
    depth = 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end] + "\n"


def run_tree(before=False, mutation=None):
    with tempfile.TemporaryDirectory(prefix="ut3-fr10-") as temp:
        temp = Path(temp)
        host = temp / "android/host"
        shutil.copytree(HOST, host)
        patch = ROOT / "tests/rh10_integration.patch"
        if before:
            for name in ("rhi_buffer.inc", "rhi_context.h", "rhi_context.c", "rhi_vk_resources.inc", "d3d9_resource.c"):
                shutil.copyfile(FROZEN / name, host / name)
            patch = FROZEN / "rh10_integration.patch"
        if '#define RHI_BUFFER_HOOKS' not in (host / 'd3d9_device.c').read_text():
            applied = subprocess.run(["git", "apply", "--unsafe-paths", *(["--include=android/host/d3d9_device.c"] if before else []), str(patch)], cwd=temp, capture_output=True, text=True)
            assert applied.returncode == 0, applied.stderr
        buffer = (host / "rhi_buffer.inc").read_text()
        if mutation:
            old, new = mutation
            assert old in buffer, old
            buffer = buffer.replace(old, new, 1)
        for signature, counter in (("static RhiBuffer *buffer_create_native(" if not before else "RhiBuffer *rhi_buffer_create(", "native_creates"),
                                   ("uint32_t rhi_buffer_lock(", "native_locks"), ("uint32_t rhi_buffer_unlock(", "native_unlocks")):
            start = buffer.index(signature)
            brace = buffer.index("{", start)
            buffer = buffer[:brace + 1] + f" ++{counter}; " + buffer[brace + 1:]
        (host / "rhi_buffer.inc").write_text(buffer)
        fixture = (ROOT / "tests/test_rhi_buffer.c").read_text()
        if before:
            fixture = re.sub(r"rhi_buffer_refcount\(([nvi])\)", r"\1->refs", fixture)
            fixture = fixture.replace("RhiBuffer *c = rhi_buffer_compare_candidate(ref); d3d_buffer *b = c->backend;", "d3d_buffer *b = void_com_host(ref - 4);")
        fixture = fixture.replace('int main(void)', 'int base_main(void)')
        declarations = r"""
void void_wait_stats_tick(uint32_t frame) { (void)frame; }
static unsigned native_creates, native_locks, native_unlocks, submitted_draws;
static uintptr_t watched_lo, watched_hi;
static void check_cpu_read(const void *src, size_t size) {
    uintptr_t lo = (uintptr_t)src, hi = lo + size;
    assert(!src || !watched_hi || hi <= watched_lo || lo >= watched_hi);
}
"""
        fixture = fixture.replace('static void mock_gen(', declarations + '\nstatic void mock_gen(', 1)
        fixture = fixture.replace('    (void)target; (void)usage; gpu_buffer *b', '    check_cpu_read(p, (size_t)size);\n    (void)target; (void)usage; gpu_buffer *b')
        fixture = fixture.replace('    (void)target; gpu_buffer *b', '    check_cpu_read(p, (size_t)size);\n    (void)target; gpu_buffer *b')
        device = (host / "d3d9_device.c").read_text()
        consumers = "\n".join(function(device, signature) for signature in (
            "void d3d_state_release(", "static inline uint32_t api_set_stream_source(",
            "static inline uint32_t api_set_stream_source_freq(", "static inline uint32_t api_set_indices(",
            "static inline void unbind_up_stream(", "COM_METHOD(dev, GetStreamSource,", "COM_METHOD(dev, GetIndices,",
            "static uint32_t vertex_count_for(", "COM_METHOD(dev, DrawPrimitive,", "COM_METHOD(dev, DrawIndexedPrimitive,", "COM_METHOD(dev, Present,"))
        stubs = r"""
#include "rhi_commands.h"
void rhi_draw_compare_vertices(uint32_t n) { (void)n; }
typedef struct { uint32_t primitive, base, min_index, start, count, indexed, hits; } rhi_draw_seen;
static rhi_draw_seen rhi_seen_draw;
static void d3d_gl_draw(d3d_device *d, ...) { (void)d; ++submitted_draws; }
static void d3d_gl_present(d3d_device *d) { (void)d; drain(); }
static void d3d_gl_frame_pace(void) {}
void void_postfx_present(uint32_t d) { (void)d; }
void d3d_rhi_present(void) {}
void ut3_adpf_work_end(void) {}
static void (*recomp_yield_hook)(void);
"""
        fixture = fixture.replace('/* PRODUCTION_CONSUMERS */', stubs + consumers)
        native = (host / "rhi_native.inc").read_text()
        fixture += r"""
enum { RHI_FB_DRAW }; static unsigned rhi_fallback_kind;
static int rhi_native_lossy_skip_enabled(void) { return 0; }
static void rhi_note_native_fallback(const char *reason) { (void)reason; }
enum { RHI_DRAW_INDEXED, RHI_DRAW };
static uint64_t rhi_calls[2], rhi_native_calls[2], rhi_native_skipped_draws;
static int rhi_native_skip_pending;
static int rhi_skip_pending_draw(uint32_t sp, uint32_t bytes)
{ (void)sp; (void)bytes; return 0; }
static void rhi_skip_current_draw(uint32_t sp, uint32_t bytes)
{ (void)sp; (void)bytes; ++rhi_native_skipped_draws; rhi_native_skip_pending = 0; }
static uint32_t rhi_primitive_type(uint32_t type) { return type == 0 ? 4u : type == 1 ? 5u : type == 2 ? 2u : 0; }
static int rhi_draw_stats(uint32_t type, uint32_t n) { (void)type; (void)n; return 1; }
#define RHI_TRACE_FALLBACK(...) ((void)0)
#define rhi_check(...) ((void)0)
#define rhi_check_draw(...) ((void)0)
#define host_or_null rhi_buffer_resolve
void sub_015979B0(void) { ++submitted_draws; }
void sub_01597840(void) { ++submitted_draws; }
void rhi_draw_submit(d3d_device *d, const RhiDrawRecord *a) { (void)d; (void)a; ++submitted_draws; }
void rhi_draw_compare_begin(d3d_device *d, const RhiDrawRecord *a, void *b) { (void)d; (void)a; (void)b; }
void rhi_draw_compare_end(d3d_device *d) { (void)d; }
"""
        fixture += function(native, "static void rhi_draw_indexed_primitive(void)")
        fixture += function(native, "static void rhi_draw_primitive(void)")
        fixture += (ROOT / "tests/test_rhi_fr10.inc").read_text()
        fixture += '\nint main(int argc, char **argv) { assert(argc == 2); return fr10(atoi(argv[1])); }\n'
        source, binary = temp / "test.c", temp / "test"
        fixture = (ROOT / 'tests/rhi_slice_stubs.inc').read_text() + fixture
        source.write_text(fixture)
        flags = ["cc", "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-Wno-unused-variable", "-pthread"]
        if os.environ.get("RH10_SANITIZE"):
            flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]
        built = subprocess.run([*flags, "-I" + str(host), str(source), str(host / "rhi_context.c"), "-o", str(binary)], capture_output=True, text=True)
        assert built.returncode == 0, built.stderr
        for finding in ([2] if mutation else range(1, 7)):
            result = subprocess.run([str(binary), str(finding)], cwd=temp, capture_output=True, text=True, timeout=30)
            expected_failure = before or mutation
            assert (result.returncode != 0) == bool(expected_failure), (finding, before, mutation, result.stdout, result.stderr)
            if mutation:
                assert 'buffer_counts.mismatches == mismatches' in result.stderr, result.stderr
            print(f'FR10 {finding}: {"frozen fails" if before else "native mutation detected" if mutation else "fixed passes"}', flush=True)


if os.environ.get("FR10_VERIFY_BEFORE"):
    run_tree(before=True)
run_tree()
for mutation in (
    ('memcpy(GPTR(out), initial, size);', 'memcpy(GPTR(out), initial, size); ((uint8_t *)GPTR(out))[0] ^= 1;'),
    ('rhi_buffer_lock(b, offset, size, flags, &out)', 'rhi_buffer_lock(b, offset + 1, size, flags, &out)'),
    ('!index && ARG(3) ? 0x10u : 0', '0'),
    ('uint32_t result = rhi_buffer_unlock(b);', 'uint32_t result = D3D_OK;'),
    ('return buffer_unlock(identity->backend);', 'uint32_t result = buffer_unlock(identity->backend); ((uint8_t *)GPTR(((d3d_buffer *)identity->backend)->shadow))[16] ^= 1; return result;'),
    ('uint32_t result = rhi_buffer_ref_change(b, delta);', 'uint32_t result = rhi_buffer_ref_change(b, 0);'),
    ('return delta > 0 ? (uint32_t)++o->refs : (uint32_t)o->refs;', 'return (uint32_t)o->refs + (delta > 0);'),
    ('buffer_lock(identity->backend, offset, size, flags, out)', 'buffer_lock(identity->backend, offset, size, flags ^ D3DLOCK_READONLY, out)'),
    ('MEM32(out) = b->guest + 4;', 'MEM32(out) = b->guest + 8;'),
    ('rhi_return(sp, index ? 20 : 16, out);', 'rhi_return(sp, index ? 20 : 12, out);'),
):
    run_tree(mutation=mutation)
