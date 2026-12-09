"""Execute generated sub_01596A00 through guest memory/ICALL mapping; check lossless fallback."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / "android/host"
REPO = ROOT

native = (HOST / "rhi_native.inc").read_text(encoding="utf-8")
generated = (REPO / "generated/ut3/functions_0694.c").read_text(encoding="utf-8")
caller = generated[generated.index("void sub_01596A00(void) {"):generated.index("void sub_01596A70(void) {")]
assert "RECOMP_ICALL(eax)" in caller and "RECOMP_ICALL(edx)" in caller and "ret 0x14" in caller


def extract_function(source, signature):
    start = source.index(signature)
    while source[source.index(signature, start) + len(signature):].lstrip()[:1] != "{":
        start = source.index(signature, start + len(signature))
    brace = source.index("{", start + len(signature))
    depth = 0
    for end in range(brace, len(source)):
        if source[end] == "{":
            depth += 1
        elif source[end] == "}":
            depth -= 1
            if depth == 0:
                return source[start:end + 1] + "\n"
    raise AssertionError(signature)


macro_text = native[native.index("#define RHI_TRACE_FALLBACK"):native.index("/* Keep UE allocation")]
ret_text = extract_function(native, "static inline void rhi_return(uint32_t sp, uint32_t argument_bytes, uint32_t result)")
lossy_text = extract_function(native, "static int rhi_native_lossy_skip_enabled(void)")
note_text = extract_function(native, "static void rhi_note_native_fallback(const char *reason)")
scissor_text = extract_function(native, "static void rhi_set_scissor(void)")
draw_text = extract_function(native, "static void rhi_draw_primitive(void)")
skip_text = (extract_function(native, "static int rhi_skip_pending_draw(uint32_t sp, uint32_t bytes)") +
             extract_function(native, "static void rhi_skip_current_draw(uint32_t sp, uint32_t bytes)"))

fixture = r'''#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static uint32_t memory[0x02000000 / 4], g_esp, g_ecx, g_eax;
static uint32_t g_ebx, g_esi, g_edi, g_ebp, g_edx;
#define MEM32(a) memory[(uint32_t)(a) / 4]
#define ARG(i) MEM32(g_esp + 4 + 4 * (i))
#define RECOMP_REGS_LOCALS uint32_t esp=g_esp,eax=g_eax,ecx=g_ecx,ebx=g_ebx,esi=g_esi,edi=g_edi,ebp=g_ebp,edx=g_edx;
#define RECOMP_REGS_OUT() do {g_esp=esp;g_eax=eax;g_ecx=ecx;g_ebx=ebx;g_esi=esi;g_edi=edi;g_ebp=ebp;g_edx=edx;} while (0)
#define RECOMP_ENTER(va) ((void)(va))
#define RECOMP_FLAGS_IN() ((void)0)
#define RECOMP_FLAGS_OUT() ((void)0)
#define FK_NONE 0
#define FK_CMP 1
#define FK_TEST 2
#define FK_ADD 3
#define FK_EFLAGS 4
#define CMP_B(a,b) ((uint32_t)(a) < (uint32_t)(b))
#define TEST_Z(a,b) (!((a) & (b)))
#define PUSH32(sp,v) do {(sp)-=4; MEM32(sp)=(v);} while (0)
#define POP32_VAL(sp) ({uint32_t value=MEM32(sp);(sp)+=4;value;})
static uint32_t recomp_flags_sbb(uint32_t a,uint32_t b,uint32_t c) {(void)a;(void)b;(void)c;return 0;}
static void generated_icall(uint32_t target);
void sub_01596A00(void);
#define RECOMP_ICALL(target) do {g_esp=esp-4;MEM32(g_esp)=0;g_ecx=ecx;generated_icall(target);esp=g_esp;eax=g_eax;ecx=g_ecx;} while (0)
#define D3D_OK 0u
#define D3DERR_INVALIDCALL 0x8876086cu
enum { RHI_STATE_FALLBACK = 1, RHI_STATE_APPLY, RHI_STATE_SKIP, RHI_SCISSOR,
       RHI_DRAW, RHI_FB_VIEWPORT, RHI_FB_SCISSOR, RHI_FB_RT, RHI_FB_RENDER_STATE,
       RHI_FB_RASTER, RHI_FB_COLOR_WRITE, RHI_FB_SAMPLER, RHI_FB_STREAM,
       RHI_FB_SHADER_BIND, RHI_FB_CONSTANTS, RHI_FB_DRAW, RHI_FB_COUNT };
typedef struct { uint32_t rs[256], scissor[4]; void *indices; } state;
typedef struct { state st; int recording; } d3d_device;
typedef struct { uint32_t primitive, primitives, base_vertex, min_index, start_index, vertex_count, flags, reserved; } RhiDrawRecord;
static d3d_device device;
static int device_available;
static const char *switch_dir;
static uint64_t rhi_calls[8], rhi_native_calls[8];
static uint64_t rhi_native_fallbacks, rhi_native_fallback_kinds[RHI_FB_COUNT], rhi_native_skipped_draws;
static int rhi_native_skip_pending, rhi_native_skip_invalid_decl, rhi_mode = 1, rhi_trace_enabled;
static unsigned rhi_fallback_kind = RHI_FB_DRAW;
static int rhi_route_trap;
static uint64_t rhi_route_legacy_fallbacks;
static unsigned scissor_calls, render_state_calls, backend_draws, state_fallbacks;
enum { RHI_GUEST=0x1800, DEVICE_GUEST=0x2000, DEVICE_VTABLE=0x3000,
       SCISSOR_METHOD=0x4400, RENDER_STATE_METHOD=0x4410, ENTRY_SP=0x1000 };
static void rhi_trace_fallback(const char *reason) { (void)reason; }
static void rhi_state_event(unsigned event) { state_fallbacks += event == RHI_STATE_FALLBACK; }
static void rhi_state_count(unsigned event) { (void)event; }
static void api_set_scissor(d3d_device *d, const uint32_t rect[4]) { (void)d; (void)rect; }
static void api_set_render_state(d3d_device *d, unsigned state, uint32_t value) { (void)d; (void)state; (void)value; }
static void rhi_check(int a, const char *b, unsigned c, uint32_t d, uint32_t e) { (void)a; (void)b; (void)c; (void)d; (void)e; }
static int d3d_trace_active(void) { return 0; }
static d3d_device *rhi_device(uint32_t rhi) { (void)rhi; return device_available ? &device : NULL; }
static const char *rhi_trace_device_reason(uint32_t rhi) { (void)rhi; return "foreign-device"; }
static const char *void_data_dir(void) { return switch_dir; }
static void adapter_scissor_method(void)
{
    ++scissor_calls;
    assert(MEM32(g_esp + 4) == DEVICE_GUEST);
    uint32_t rect = MEM32(g_esp + 8);
    assert(MEM32(rect) == 10 && MEM32(rect + 4) == 20 && MEM32(rect + 8) == 50 && MEM32(rect + 12) == 80);
    g_eax = D3D_OK; g_esp += 12;
}
static void adapter_render_state_method(void)
{
    ++render_state_calls;
    assert(MEM32(g_esp + 4) == DEVICE_GUEST);
    assert(MEM32(g_esp + 8) == 0xae && MEM32(g_esp + 12) == 1);
    g_eax = D3D_OK; g_esp += 16;
}
static void generated_icall(uint32_t target)
{
    if (target == MEM32(DEVICE_VTABLE + 0x12c)) adapter_scissor_method();
    else { assert(target == MEM32(DEVICE_VTABLE + 0xe4)); adapter_render_state_method(); }
}
static void sub_01597840(void) { ++backend_draws; } /* lifted backend draw */
static uint32_t rhi_primitive_type(uint32_t type) { return type == 0 ? 4u : type == 1 ? 5u : type == 2 ? 2u : 0; }
static int rhi_draw_stats(uint32_t type, uint32_t count) { (void)type; (void)count; return 1; }
static void rhi_draw_compare_begin(d3d_device *d, const RhiDrawRecord *draw, void *buffer) { (void)d; (void)draw; (void)buffer; }
static void rhi_draw_compare_end(d3d_device *d) { (void)d; }
static int rhi_buffer_bindings_unlocked(d3d_device *d, int indexed) { (void)d; (void)indexed; return 1; }
static void rhi_draw_submit(d3d_device *d, const RhiDrawRecord *draw) { (void)d; (void)draw; ++backend_draws; }
static uint64_t rhi_native_skipped_draws;
typedef struct { uint32_t hits; } draw_seen;
static draw_seen rhi_seen_draw;
static void rhi_check_draw(int a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f, uint32_t g, uint32_t h)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; }
''' + macro_text + ret_text + lossy_text + note_text + skip_text + scissor_text + draw_text + "\n" + caller + r'''
static void generated_setter_then_draw(void)
{
    MEM32(RHI_GUEST + 0x0c) = DEVICE_GUEST;
    MEM32(DEVICE_GUEST) = DEVICE_VTABLE;
    MEM32(DEVICE_VTABLE + 0x12c) = SCISSOR_METHOD;
    MEM32(DEVICE_VTABLE + 0xe4) = RENDER_STATE_METHOD;
    MEM32(0x1dee008) = 0;
    g_esp = ENTRY_SP; g_ecx = RHI_GUEST;
    MEM32(g_esp) = 0xdeadbeef;
    MEM32(g_esp + 4) = 1; MEM32(g_esp + 8) = 10; MEM32(g_esp + 12) = 20;
    MEM32(g_esp + 16) = 50; MEM32(g_esp + 20) = 80;
    rhi_set_scissor();
    assert(g_esp == ENTRY_SP + 0x18 && g_eax == D3D_OK);
}
int main(int argc, char **argv)
{
    assert(argc == 2);
    switch_dir = argv[1];
    device_available = 0; rhi_mode = 1;
    generated_setter_then_draw();
    g_esp = 0x2000; g_ecx = RHI_GUEST;
    MEM32(g_esp + 4) = 0; MEM32(g_esp + 8) = 0; MEM32(g_esp + 12) = 2;
    rhi_draw_primitive();
    if (!rhi_native_lossy_skip_enabled()) {
        assert(scissor_calls == 1 && render_state_calls == 1 && backend_draws == 1);
        assert(rhi_native_fallbacks == 2 && rhi_native_fallback_kinds[RHI_FB_SCISSOR] == 1);
        assert(rhi_native_fallback_kinds[RHI_FB_DRAW] == 1 && rhi_native_skipped_draws == 0);
        puts("PASS default: setter used lifted fallback; following draw reached backend; native_fallbacks=2");
    } else {
        assert(scissor_calls == 0 && render_state_calls == 0 && backend_draws == 0);
        assert(rhi_native_fallbacks == 2 && rhi_native_fallback_kinds[RHI_FB_SCISSOR] == 1);
        assert(rhi_native_fallback_kinds[RHI_FB_DRAW] == 1 && rhi_native_skipped_draws == 1);
        puts("PASS strict rhi-trap=1: setter fallback counted; following draw skipped; COM/backend draws=0");
    }
    return 0;
}
'''

fixture = (ROOT / 'tests/rhi_slice_stubs.inc').read_text() + fixture

with tempfile.TemporaryDirectory(prefix="ut3-rhi-lossless-fallback-") as temp:
    root = Path(temp)
    source = root / "test.c"
    binary = root / "test"
    source.write_text(fixture, encoding="utf-8")
    if dump_path := os.environ.get("RHI_FALLBACK_DUMP"):
        Path(dump_path).write_text(fixture, encoding="utf-8")
    flags = ["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function", "-Wno-unused-variable", "-Wno-unused-label", "-Wno-unused-but-set-variable"]
    if os.environ.get("RHI_FALLBACK_SANITIZE"):
        flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]
    subprocess.run([*flags, str(source), "-o", str(binary)], check=True)
    for mode, value in (("default", None), ("disabled", b"0"), ("strict", b"1")):
        run_dir = root / mode
        run_dir.mkdir()
        if value is not None:
            (run_dir / "rhi-trap").write_bytes(value)
        subprocess.run([str(binary), str(run_dir)], check=True, timeout=10)
