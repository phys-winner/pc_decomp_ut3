"""Compile actual draw encoders, hooks and both backend adapters on a host."""
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
host = ROOT / "android/host"
thread = (host / "d3d9_thread.c").read_text()
api = (host / "d3d9_thread.inc").read_text()
internal = (host / "d3d9_internal.h").read_text()
gl = (host / "d3d9_gl.c").read_text().replace('#include "rhi_postfx.inc"', "")
native = (host / "rhi_native.inc").read_text()
vk = (host / "rhi_vk_draw.inc").read_text()
fixture = (ROOT / "tests/test_rhi_draws.c").read_text()
state = internal[internal.index("typedef struct d3d_state {"):internal.index("typedef struct d3d_stateblock {")]
dirty = api[api.index("#define D3D_RT_STATE_PIECES"):api.index("d3d_device *d3d_rt_device(void)")]
queue = thread[thread.index("uint32_t d3d_rt_dirty_bits["):thread.index("/* The frame number")]
queue += thread[thread.index("void d3d_rt_draw_record("):]
draws = gl[gl.index("/* Mode 2 hashes canonical backend inputs"):gl.index("/* ---------------------------------------------------------------- clear */")]
# UP has its own production queue/consumer fixture in test_rhi_up.py.
draws = draws.replace('#define RHI_UP_IMPLEMENTATION\n#include "rhi_up.inc"\n#undef RHI_UP_IMPLEMENTATION', '''
static struct { int armed; } rhi_up_qa;
static uint32_t rhi_up_legacy_window;
#define GPTR(a) ((void *)(uintptr_t)(a))
static int rhi_up_guest_span(const RhiDrawRecord *a, uint32_t data, uint32_t stride,
    uint32_t indices, int index32, RhiUPSpan *out)
{ (void)a;(void)data;(void)stride;(void)indices;(void)index32;(void)out;abort(); }
void rhi_up_compare_observe(uint32_t p, uint32_t n, uint32_t m, int i,
    const void *v, uint32_t s, const void *b, int w, uint32_t vb, uint32_t ib)
{ (void)p;(void)n;(void)m;(void)i;(void)v;(void)s;(void)b;(void)w;(void)vb;(void)ib;abort(); }
''')
hooks = native[native.index("#define RHI_STATS_MAP"):native.index("/* 01597B50 DrawPrimitiveUP")]
skip_helpers = native[native.index("static uint64_t rhi_native_skipped_draws;"):native.index("static void rhi_up_set_frequency(")]
hooks = hooks.replace("static void rhi_draw_indexed_primitive(void)",
                      "enum { RHI_FB_DRAW }; static unsigned rhi_fallback_kind; "
                      "static int rhi_native_lossy_skip_enabled(void) { return 0; } "
                      "static void rhi_note_native_fallback(const char *reason) { (void)reason; }\n"
                      "static int rhi_native_skip_pending, rhi_native_skip_invalid_decl;\n" + skip_helpers + "static void rhi_draw_indexed_primitive(void)")
start = vk.index("int rhi_vk_draw_record(")
vk_adapter = vk[start:vk.index("\nint rhi_vk_draw_up_record(", start)]
fixture = fixture.replace("/* STATE */", state).replace("/* DIRTY */", dirty)
fixture = fixture.replace("/* QUEUE */", queue).replace("/* DRAWS */", draws)
fixture = fixture.replace("/* HOOKS */", hooks).replace("/* VULKAN */", vk_adapter)
# The cost probe uses the production ring reservation, shrink, commit and
# publication paths. A simulated consumer retires records without GL work.
ring_globals = thread[thread.index("#define RING_BYTES"):thread.index("static int state_check;")]
ring_records = thread[thread.index("void *d3d_rt_begin("):thread.index("void d3d_rt_flush(")]
ring_records = re.sub(r"\bd3d_rt_(?:begin|commit_size|commit)\b", lambda m: "bench_" + m[0], ring_records)
stats = api[api.index("typedef struct {\n    uint64_t records, bytes;"):api.index("void d3d_rt_stats(")]
publish = thread[thread.index("static void publish(void)"):thread.index("/* The game's thread waits")]
fixture = fixture.replace("/* REAL_RING */", stats + ring_globals + """
static _Atomic(void *) render_thread_pointer;
#define on_render (__builtin_thread_pointer() == atomic_load_explicit(&render_thread_pointer, memory_order_relaxed))
#define INLINE_DEPTH 8
static int inline_depth, executing, to_render;
static uint8_t *inline_payload[INLINE_DEPTH];
static size_t inline_cap[INLINE_DEPTH];
static d3d_rt_fn inline_fn[INLINE_DEPTH];
static d3d_rt_stats_t stats;
#define RHI_TRACE_EVENT(...) ((void)0)
static void void_fatal(const char *format, ...) { (void)format; abort(); }
static void wake(_Atomic int *sleeping, int *condition) { (void)sleeping; (void)condition; }
static uint64_t game_wait(uint64_t position, int frames) { (void)position; (void)frames; abort(); }
""" + publish + ring_records)
fixture = (ROOT / 'tests/rhi_slice_stubs.inc').read_text() + fixture

with tempfile.TemporaryDirectory(prefix="ut3-rhi-draws-") as temp:
    source, binary = Path(temp) / "test.c", Path(temp) / "test"
    source.write_text(fixture)
    flags = ["cc", "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror",
             "-Wno-unused-function", "-Wno-unused-variable", "-pthread", "-I" + str(host)]
    subprocess.run([*flags, str(source), str(host / "rhi_context.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
