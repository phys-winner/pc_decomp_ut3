"""Mode-1 declaration tokens through real D3D consumers and generated caller ABI."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
case = r'''
    assert(rhi_shader_token_on() && mode == 1);
    uint32_t d3d_before = d3d_objects;
    prepare(out, input, 0, 0, 0);
    rhi_shader_decl_entry();
    uint32_t sl7_decl_ref = MEM32(out);
    RhiShaderResource *sl7_decl = rhi_shader_find(sl7_decl_ref, RHI_SHADER_DECL_KIND);
    assert(sl7_decl && sl7_decl_ref == sl7_decl->guest + 4);
    assert(MEM32(sl7_decl->guest) == 0 && sl7_decl->payload.object->cls == NULL);
    assert(d3d_objects == d3d_before);
    assert(sl7_decl->payload.decl->count == 4);
    assert(sl7_decl->payload.decl->elements[0].stream == 0 && sl7_decl->payload.decl->elements[0].offset == 0);

    unsigned com_before = com_calls;
    prepare(0x200, sl7_decl_ref, 0, 0, 0);
    dev_SetVertexDeclaration(); assert(g_eax == D3D_OK);
    assert(device.st.decl == sl7_decl->payload.decl);
    assert(com_calls == com_before && d3d_objects == d3d_before);
    prepare(0x200, out, 0, 0, 0);
    dev_GetVertexDeclaration(); assert(g_eax == D3D_OK && MEM32(out) == sl7_decl_ref);
    assert(com_calls == com_before && sl7_decl->payload.object->refs == 4);
    unsigned bad_before = bad_decl_calls;
    prepare(0x200, 0x77770000, 0, 0, 0);
    dev_SetVertexDeclaration();
    assert(g_eax == D3DERR_INVALIDCALL && bad_decl_calls == bad_before + 1);
    assert(com_calls == com_before && d3d_objects == d3d_before);
    prepare(sl7_decl_ref, 0, 0, 0, 0);
    rhi_shader_decl_remove();
    assert(sl7_decl->payload.object->refs == 3);

    MEM32(code_array) = vs_code; prepare(out, code_array, 0, 0, 0); rhi_shader_vs_entry();
    uint32_t sl7_vs_ref = MEM32(out);
    MEM32(code_array) = ps_code; prepare(out, code_array, 0, 0, 0); rhi_shader_ps_entry();
    uint32_t sl7_ps_ref = MEM32(out);
    prepare(out, sl7_decl_ref, 0, sl7_vs_ref, sl7_ps_ref); rhi_shader_bss_entry();
    uint32_t sl7_bss_ref = MEM32(out);
    MEM32(0x200) = 0x3000;
    MEM32(0x315c) = 0x715c; MEM32(0x3170) = 0x7170; MEM32(0x31ac) = 0x71ac;
    MEM32(0x4000) = 0x200; MEM32(0x20c) = 0x3100; MEM32(0x3100) = 0x3000; MEM32(0x3158) = 0x7158;
    unsigned create_before = sl7_generated_create_calls;
    mode = 0; g_esp = 0x8000; g_ecx = 0x4000; MEM32(g_esp) = 0; MEM32(g_esp + 4) = 0x5000;
    sub_01592510_generated(); mode = 1;
    assert(g_esp == 0x8008 && sl7_generated_create_calls == create_before + 1);
    assert(sl7_create_elements == 0x5000 && MEM32(sl7_create_out) == 0x770004);
    /* The mode-0 probe's FS slot overlaps the UE decl. Restore it, then run the real creator. */
    for (unsigned i = 0; i < 4; ++i) memcpy(GPTR(input + 16 * i), ue[i], 5);
    MEM32(input + 256) = 4;
    MEM32(0x1DEB3E8) = 0x6000; MEM32(0x6000) = 0x6100; MEM32(0x6100 + 0x1A8) = 0x71A8;
    uint32_t gen_out = 0x2200; MEM32(gen_out) = 0;
    unsigned creates_before = sl7_generated_create_calls, wraps_before = com_wraps, originals_before = originals;
    int refs_before = sl7_decl->payload.object->refs;
    uint64_t rejects_before = rhi_shader_decl_rejects();
    g_esp = 0x9000; g_ecx = 0x3FA8; MEM32(g_esp) = 0; MEM32(g_esp + 4) = gen_out; MEM32(g_esp + 8) = input;
    sub_01592600_generated();
    assert(g_esp == 0x900c && g_eax == gen_out);
    uint32_t gen_ref = MEM32(gen_out);
    RhiShaderResource *gen = rhi_shader_find(gen_ref, RHI_SHADER_DECL_KIND);
    assert(gen == sl7_decl && gen_ref == gen->guest + 4);
    assert(gen->payload.object->cls == NULL);
    assert(gen->payload.decl->count == 4);
    assert(!memcmp(gen->payload.decl->elements, oracle.elements, 4 * sizeof gen->payload.decl->elements[0]));
    assert(gen->strides[0] == 16 && gen->strides[1] == 4 && gen->strides[2] == 12);
    assert(d3d_objects == d3d_before && com_wraps == wraps_before && originals == originals_before);
    assert(sl7_generated_create_calls == creates_before);
    assert(rhi_shader_decl_rejects() == rejects_before && rhi_shader_decl_offthread() == 0);
    while (sl7_decl->payload.object->refs > refs_before) rhi_shader_ref(sl7_decl, -1);
    assert(sl7_decl->payload.object->refs == refs_before);

    uint32_t direct_out = 0x2300;
    MEM16(0x2400) = 0; MEM16(0x2402) = 0; MEM8(0x2404) = 2; MEM8(0x2405) = 0; MEM8(0x2406) = 0; MEM8(0x2407) = 0;
    MEM16(0x2408) = 0xFF; MEM16(0x240A) = 0; MEM8(0x240C) = 17;
    wraps_before = com_wraps;
    prepare(0x200, 0x2400, direct_out, 0, 0);
    dev_CreateVertexDeclaration();
    assert(g_eax == D3D_OK);
    uint32_t direct_base = MEM32(direct_out);
    RhiShaderResource *direct = rhi_shader_find(direct_base + 4, RHI_SHADER_DECL_KIND);
    assert(direct && direct->guest == direct_base && direct->payload.object->cls == NULL && MEM32(direct->guest) == 0);
    assert(direct->payload.decl->count == 1 && d3d_objects == d3d_before && com_wraps == wraps_before + 1);
    assert(rhi_shader_decl_rejects() == rejects_before);

    MEM16(0x2600) = 0; MEM16(0x2602) = 0; MEM8(0x2604) = 99; MEM8(0x2605) = 0; MEM8(0x2606) = 0; MEM8(0x2607) = 0;
    MEM16(0x2608) = 0xFF; MEM32(direct_out) = 0x1111;
    prepare(0x200, 0x2600, direct_out, 0, 0); dev_CreateVertexDeclaration();
    assert(g_eax == D3DERR_INVALIDCALL && MEM32(direct_out) == 0);
    assert(rhi_shader_decl_rejects() == rejects_before + 1 && d3d_objects == d3d_before && com_wraps == wraps_before + 1);
    MEM32(direct_out) = 0x1111; prepare(0x200, 0, direct_out, 0, 0); dev_CreateVertexDeclaration();
    assert(g_eax == D3DERR_INVALIDCALL && MEM32(direct_out) == 0 && rhi_shader_decl_rejects() == rejects_before + 2);
    MEM32(direct_out) = 0x1111; prepare(0x200, 0x1FFFFF8, direct_out, 0, 0); dev_CreateVertexDeclaration();
    assert(g_eax == D3DERR_INVALIDCALL && MEM32(direct_out) == 0 && rhi_shader_decl_rejects() == rejects_before + 3);
    for (unsigned i = 0; i < 17; ++i) {
        uint32_t e = 0x2800 + i * 8u;
        MEM16(e) = 0; MEM16(e + 2) = (uint16_t)(i * 4u); MEM8(e + 4) = 2; MEM8(e + 5) = 0; MEM8(e + 6) = 0; MEM8(e + 7) = 0;
    }
    MEM32(direct_out) = 0x1111; prepare(0x200, 0x2800, direct_out, 0, 0); dev_CreateVertexDeclaration();
    assert(g_eax == D3DERR_INVALIDCALL && MEM32(direct_out) == 0);
    assert(rhi_shader_decl_rejects() == rejects_before + 4 && com_wraps == wraps_before + 1 && d3d_objects == d3d_before);
    MEM32(input + 256) = 17; prepare(out, input, 0, 0, 0); rhi_shader_decl_entry();
    assert(g_eax == out && MEM32(out) == 0 && originals == originals_before);
    assert(rhi_shader_decl_rejects() == rejects_before + 5 && d3d_objects == d3d_before);
    MEM32(input + 256) = 4;
    for (unsigned i = 0; i < 4; ++i) memcpy(GPTR(input + 16 * i), ue[i], 5);

    int sl7_refs = sl7_decl->payload.object->refs;
    wraps_before = com_wraps;
    prepare(0x200, 0x112, 0, 0, 0); dev_SetFVF();
    assert(g_eax == D3D_OK && device.st.fvf == 0x112);
    void_com_object *fvf_obj = device.st.decl;
    assert(fvf_obj && fvf_obj->cls == NULL);
    RhiShaderResource *fvf = rhi_shader_find(fvf_obj->guest + 4, RHI_SHADER_DECL_KIND);
    assert(fvf && fvf->payload.decl->count == 3 && d3d_objects == d3d_before && com_wraps == wraps_before + 1);
    prepare(0x200, 0x112, 0, 0, 0); dev_SetFVF();
    assert(g_eax == D3D_OK && com_wraps == wraps_before + 1 && device.st.decl == (void *)fvf_obj);
    prepare(0x200, sl7_decl_ref, 0, 0, 0); dev_SetVertexDeclaration();
    assert(g_eax == D3D_OK && device.st.decl == sl7_decl->payload.decl);
    assert(sl7_decl->payload.object->refs == sl7_refs);
    while (direct->payload.object->refs > 1) rhi_shader_ref(direct, -1);
    while (fvf->payload.object->refs > 1) rhi_shader_ref(fvf, -1);

    mode = 0; creates_before = sl7_generated_create_calls; MEM32(direct_out) = 0;
    prepare(0x200, 0x2400, direct_out, 0, 0); dev_CreateVertexDeclaration();
    assert(g_eax == D3D_OK && MEM32(direct_out) == 0x770004 && sl7_generated_create_calls == creates_before + 1);
    mode = 2; prepare(0x200, 0x2400, direct_out, 0, 0); dev_CreateVertexDeclaration();
    assert(g_eax == D3D_OK && MEM32(direct_out) == 0x770004 && sl7_generated_create_calls == creates_before + 2);
    assert(d3d_objects == d3d_before);
    mode = 1;
    unsigned generated_com_before = com_calls;
    prepare(sl7_bss_ref, 0, 0, 0, 0);
    sub_01597E70_generated();
    assert(g_esp == 0x8008);
    assert(device.st.decl == sl7_decl->payload.decl);
    assert(!memcmp(sl7_decl->payload.decl->elements, oracle.elements,
        (size_t)sl7_decl->payload.decl->count * sizeof sl7_decl->payload.decl->elements[0]));
    assert(device.st.vs == rhi_shader_payload(sl7_vs_ref));
    assert(device.st.ps == rhi_shader_payload(sl7_ps_ref));
    assert(com_calls == generated_com_before + 2); /* only shader payload lookups; decl lookup is native */
    assert(d3d_objects == d3d_before);

    prepare(0, 0, 0, 0, 0);
    rhi_shader_ref(rhi_shader_find(sl7_bss_ref - 8, RHI_REF_BSS), -1);
    d3d_state_release(&device.st);
    rhi_shader_forget_device(&device);
    rhi_shader_ref(sl7_decl, -1);
    rhi_shader_ref(rhi_shader_lookup(sl7_vs_ref), -1);
    rhi_shader_ref(rhi_shader_lookup(sl7_ps_ref), -1);
    drain();
    assert(!rhi_shader_lookup(sl7_decl_ref));
    assert(d3d_objects == d3d_before);
    puts("PASS mode-1 declaration token; generated CreateVertexDeclaration and sub_01597E70 SetVertexDeclaration ABI paths");
'''
env = os.environ.copy()
env["SL4_CASES"] = case
env["SL4_SKIP_ABSENT"] = "1"
env["SL7_GENERATED_DECL_CALLER"] = "1"
subprocess.run([sys.executable, "-B", str(ROOT / "tests/test_rhi_shader.py")], cwd=ROOT, env=env, check=True)

native = (ROOT / "android/host/rhi_native.inc").read_text(encoding="utf-8")
def function(signature):
    start = native.index(signature)
    brace = native.index("{", start)
    semi = native.find(";", start)
    while semi >= 0 and semi < brace:
        start = native.index(signature, start + 1)
        brace = native.index("{", start)
        semi = native.find(";", start)
    depth = 0
    for end in range(brace, len(native)):
        depth += (native[end] == "{") - (native[end] == "}")
        if depth == 0:
            return native[start:end + 1]
    raise AssertionError(signature)

bad_decl = function("static void rhi_native_bad_decl(void)")
skip_draw = function("static int rhi_skip_pending_draw(uint32_t sp, uint32_t bytes)")
source = r'''#include <assert.h>
#include <stdint.h>
static uint32_t g_eax, g_esp, g_ecx;
static int rhi_mode = 1, rhi_native_skip_pending, rhi_native_skip_invalid_decl;
static int rhi_native_lossy_skip_enabled(void) { return 1; }
static uint64_t rhi_native_fallbacks, rhi_native_skipped_draws;
static uint64_t rhi_native_fallback_kinds[2];
enum { RHI_FB_SHADER_BIND, RHI_FB_DRAW, RHI_FB_COUNT };
static unsigned rhi_fallback_kind;
static void rhi_note_native_fallback(const char *reason)
{ (void)reason; ++rhi_native_fallbacks; ++rhi_native_fallback_kinds[rhi_fallback_kind]; rhi_native_skip_pending=1; }
static void rhi_return(uint32_t sp, uint32_t bytes, uint32_t result)
{ g_eax=result; g_esp=sp+4+bytes; }
static void test_state_event(void) {}
#define RHI_STATE_FALLBACK(reason) do { (void)(reason); test_state_event(); rhi_note_native_fallback(reason); } while (0)
#define D3D_OK 0u
''' + bad_decl + "\n" + skip_draw + r'''
int main(void)
{
    rhi_native_bad_decl();
    assert(rhi_native_fallbacks == 1 && rhi_native_fallback_kinds[RHI_FB_SHADER_BIND] == 1);
    assert(rhi_native_skip_invalid_decl);
    assert(rhi_skip_pending_draw(0x1000, 0x1c));
    assert(g_eax == D3D_OK && g_esp == 0x1020);
    assert(rhi_native_skipped_draws == 1 && !rhi_native_skip_invalid_decl);
    assert(rhi_native_fallbacks == 1);
    return 0;
}
'''
source = (ROOT / "tests/rhi_slice_stubs.inc").read_text() + source
with tempfile.TemporaryDirectory(prefix="ut3-rhi-unknown-decl-") as temp:
    path = Path(temp) / "test.c"
    binary = Path(temp) / "test"
    path.write_text(source, encoding="utf-8")
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-function", "-Wno-unused-variable", str(path), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=10)
print("PASS unknown declaration counted and next generated draw is skipped without COM")
