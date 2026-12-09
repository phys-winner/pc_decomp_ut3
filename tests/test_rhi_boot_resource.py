"""SLX4: late guest InitResource creates native BSS children after native boot."""
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def extend_fixture(fixture, host, live):
    from rh11_fixture import function
    generated = (live / 'generated/ut3/functions_0407.c').read_text()
    init = function(generated, 'void sub_00E656A0(void)')
    release = function(generated, 'void sub_00E65720(void)')
    # Execute both complete lifted resource lifecycle routines, including the
    # actual GIsRHIInitialized branch, list insertion/removal and virtual calls.
    support = r'''
static uint32_t g_ebx, g_ebp, g_esi, g_edi;
static unsigned slx4_walks, slx4_creates, slx4_releases;
static uint32_t slx4_refs[3], slx4_vs_code, slx4_ps_code;
static void rhi_boot_walk(unsigned slot)
{ assert(slot == 4 || slot == 12); ++slx4_walks; }
'''
    support += function((host / 'rhi_boot.inc').read_text(), 'static void rhi_boot_notify(void)')
    support += r'''
static void slx4_thread_check(void) { g_eax = 1; g_esp += 4; }
static void slx4_assertion(void) { abort(); }
static void slx4_resource_call(uint32_t va)
{
    uint32_t sp = g_esp, ecx = g_ecx;
    if (va == 0x1111) {
        prepare(0xB000, 0xA000, 0, 0, 0); rhi_shader_decl_entry();
        slx4_refs[0] = MEM32(0xB000);
        MEM32(0xB100) = slx4_vs_code;
        prepare(0xB000, 0xB100, 0, 0, 0); rhi_shader_vs_entry(); slx4_refs[1] = MEM32(0xB000);
        MEM32(0xB100) = slx4_ps_code;
        prepare(0xB000, 0xB100, 0, 0, 0); rhi_shader_ps_entry(); slx4_refs[2] = MEM32(0xB000);
        ++slx4_creates;
    } else if (va == 0x3333) {
        for (unsigned i = 0; i < 3; ++i) rhi_shader_ref(rhi_shader_lookup(slx4_refs[i]), -1);
        ++slx4_releases;
    } else assert(va == 0x2222 || va == 0x4444);
    g_esp = sp + 4; g_ecx = ecx;
}
#define FK_NONE 0
#define FK_CMP 1
#define FK_TEST 2
#define FK_ADD 3
#define FK_NARROW(kind, shift) (kind)
#define CMP_B(a,b) ((uint32_t)(a) < (uint32_t)(b))
#define CMP_EQ(a,b) ((uint32_t)(a) == (uint32_t)(b))
#define TEST_Z(a,b) (!((a) & (b)))
#define TEST_NZ(a,b) (!!((a) & (b)))
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while (0)
#define POP32_VAL(sp) ({ uint32_t value=MEM32(sp); (sp)+=4; value; })
#define RECOMP_REGS_LOCALS uint32_t esp=g_esp,eax=g_eax,ecx=g_ecx,edx=g_edx,esi=g_esi;
#define RECOMP_REGS_OUT() do { g_esp=esp;g_eax=eax;g_ecx=ecx;g_edx=edx;g_esi=esi; } while (0)
#define RECOMP_ENTER(va) ((void)(va))
#define RECOMP_FLAGS_IN() ((void)0)
#define RECOMP_FLAGS_OUT() ((void)0)
#define sub_00C11FB0 slx4_thread_check
#define sub_00B55380 slx4_assertion
#define RECOMP_CALL(fn) do { PUSH32(esp, 0); RECOMP_REGS_OUT(); fn(); esp=g_esp; eax=g_eax; ecx=g_ecx; edx=g_edx; } while (0)
#define RECOMP_ICALL(va) do { uint32_t target=(va); PUSH32(esp, 0); RECOMP_REGS_OUT(); slx4_resource_call(target); esp=g_esp; eax=g_eax; ecx=g_ecx; edx=g_edx; } while (0)
'''
    support += init + release
    support += r'''
#undef RECOMP_CALL
#undef RECOMP_ICALL
#undef RECOMP_REGS_LOCALS
#undef RECOMP_REGS_OUT
#undef RECOMP_ENTER
#undef RECOMP_FLAGS_IN
#undef RECOMP_FLAGS_OUT
#undef PUSH32
#undef POP32_VAL
#undef CMP_B
#undef CMP_EQ
#undef TEST_Z
#undef TEST_NZ
#undef FK_NONE
#undef FK_CMP
#undef FK_TEST
#undef FK_ADD
#undef FK_NARROW
#undef sub_00C11FB0
#undef sub_00B55380
static void slx4_run(uint32_t vs_code, uint32_t ps_code)
{
    assert(mode == 1 && rhi_shader_token_on());
    unsigned objects = d3d_objects, original = originals;
    device.com.guest = 0; MEM32(0x30C) = 0;
    assert(rhi_context_register(0x300, &device));
    slx4_vs_code = vs_code; slx4_ps_code = ps_code;
    const uint32_t resource = 0xC000, vtable = 0xC100;
    MEM32(resource) = vtable;
    MEM32(vtable + 4) = 0x1111; MEM32(vtable + 12) = 0x2222;
    MEM32(vtable + 16) = 0x3333; MEM32(vtable + 8) = 0x4444;
    MEM32(0x1DEFFF4) = 0; MEM32(0x1DF1340) = 0;
    /* Before publication, InitResource registers but cannot create its payload. */
    prepare(0,0,0,0,0); g_ecx = resource; sub_00E656A0();
    assert(g_esp == 0x8004 && MEM32(resource + 16) == 1 && slx4_creates == 0);
    prepare(0,0,0,0,0); g_ecx = resource; sub_00E65720();
    assert(slx4_releases == 0 && !MEM32(0x1DEFFF4));
    rhi_boot_notify();
    assert(slx4_walks == 2);
    MEM8(0xA000) = 0; MEM8(0xA001) = 0; MEM8(0xA002) = 3;
    MEM8(0xA003) = 0; MEM8(0xA004) = 0; MEM32(0xA100) = 1;
    /* A resource arriving AFTER both boot walks must create all three children. */
    prepare(0,0,0,0,0); g_ecx = resource; sub_00E656A0();
    assert(g_esp == 0x8004 && slx4_creates == 1 && MEM32(resource + 16) == 1);
    for (unsigned i = 0; i < 3; ++i) assert(rhi_shader_payload(slx4_refs[i]));
    prepare(0xB000,slx4_refs[0],0,slx4_refs[1],slx4_refs[2]); rhi_shader_bss_entry();
    uint32_t bss_ref = MEM32(0xB000);
    RhiShaderResource *bss = rhi_shader_lookup(bss_ref);
    assert(bss && bss->child_payload[0] && bss->children[0]->payload.decl->count == 1);
    assert(bss->children[0]->payload.decl->elements[0].type == 2);
    prepare(bss_ref,0,0,0,0); rhi_shader_bind_entry();
    assert(g_esp == 0x8008 && device.st.decl == bss->child_payload[0]);
    assert(device.st.vs == bss->child_payload[1] && device.st.ps == bss->child_payload[2]);
    /* The real release branch is active too. BSS/state ownership keeps payloads live. */
    prepare(0,0,0,0,0); g_ecx = resource; sub_00E65720();
    assert(slx4_releases == 1 && !MEM32(resource + 16) && !MEM32(0x1DEFFF4));
    assert(bss->child_payload[0] == device.st.decl);
    rhi_shader_ref(bss, -1); clear_state(); rhi_shader_forget_device(&device); drain();
    for (unsigned i = 0; i < 3; ++i) assert(!rhi_shader_payload(slx4_refs[i]));
    assert(d3d_objects == objects && originals == original);
    rhi_context_unregister(0x300); device.com.guest = 0x200; MEM32(0x30C) = 0x200;
    puts("PASS SLX4 real late InitResource -> native declaration/VS/PS -> BSS bind -> real ReleaseResource; zero D3D objects/lifted creators");
}
'''
    fixture = fixture.replace('int main(int argc, char **argv)',
                              'static void slx4_run(uint32_t vs_code, uint32_t ps_code);\nint main(int argc, char **argv)', 1)
    return fixture + support


if __name__ == '__main__':
    env = dict(os.environ, SLX4_BOOT_RESOURCE='1', SL4_SKIP_ABSENT='1',
               SL4_CASES='slx4_run(vs_code, ps_code);')
    subprocess.run([sys.executable, '-B', str(ROOT / 'tests/test_rhi_shader.py')],
                   cwd=ROOT, env=env, check=True)
