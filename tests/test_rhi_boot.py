"""RH19 preparation: real adapter bodies, generated caller ABI, pure candidates.
Does not certify native-only boot: the compatibility device is still required.
Actual mocked reset/WSI recreation coverage remains in test_rhi_viewport.py.
"""
from pathlib import Path
import os, re, subprocess, tempfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / 'android/host'

def find_live():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')

LIVE = find_live()


def function(text, signature):
    a = text.index(signature)
    b = text.index('{', a) + 1
    depth = 1
    while depth:
        depth += (text[b] == '{') - (text[b] == '}')
        b += 1
    return text[a:b] + '\n'


device = (HOST / 'd3d9_device.c').read_text()
generated = (LIVE / 'generated/ut3/functions_0692.c').read_text()
for va in ('0158D870', '0158BC90', '0158CD20'):
    body = function(generated, 'void sub_' + va + '(void)')
    assert re.search(r'esp \+= 4;.*return;.*: ret  \*/', body)
    assert '0x' + va + 'u, __wrap_sub_' + va in (HOST / 'features.c').read_text()
    assert 'pop ebx' in body and 'pop ebp' in body and 'pop esi' in body and 'pop edi' in body
install = function((HOST / 'features.c').read_text(), 'void rhi_boot_install(void)\n')
assert 'rhi_boot_native_enabled()' in install and '0x0158B6B0u, __wrap_sub_0158B6B0' in install
assert '0x0158C950u, __wrap_sub_0158C950' in install
assert '0x01596A70u, __wrap_sub_01596A70' in install
assert install.index('rhi_boot_native_enabled()') < install.index('0x01596A70u')

# Execute the complete literal GetDeviceCaps caller block, including all
# pushes and its actual vtable offset. Do not copy the host method's decoder.
a = generated.index('L_0158DA7F:')
b = generated.index('RECOMP_ICALL(eax);', a)
caller = generated[a:b]
assert 'MEM32(ecx + 0x38)' in caller and caller.count('PUSH32(') == 4
assert 'ret ' in function(generated, 'void sub_0158D870(void)')

helpers = '\n'.join(function(device, signature) for signature in (
    'static int hex_digit(', 'static void fill_caps(', 'static int mode_format_ok(',
    'static uint32_t configured_dimension(', 'static uint32_t adapter_refresh_rate(',
    'static int adapter_display_size(', 'static unsigned append_display_mode(',
    'unsigned void_d3d_add_android_modes(', 'static unsigned gles_display_modes(',
    'static int format_supported('))
data = device[device.index('static const char pc_caps_hex[]'):device.index('#include "rhi_boot.inc"')]
data += device[device.index('static const uint32_t modes[][2]'):device.index('COM_METHOD(d3d9, QueryInterface')]
methods = '\n'.join(function(device, 'RHI_BOOT_ADAPTER(' + name + ',') for name in (
    'GetAdapterCount', 'GetAdapterIdentifier', 'GetAdapterModeCount', 'EnumAdapterModes', 'GetAdapterDisplayMode',
    'CheckDeviceType', 'CheckDeviceFormat', 'GetDeviceCaps'))
fmt = (HOST / 'd3d9_format.c').read_text()
format_data = fmt[fmt.index('#define R GL_RED'):fmt.index('/* android/texconv/texconv.h')]

source = r'''
#include "d3d9_internal.h"
#include "rhi_commands.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
static unsigned char memory[0x2000000];
#undef GPTR
#undef MEM8
#undef MEM32
#define GPTR(a) (memory + (uint32_t)(a))
#define MEM8(a) (*(uint8_t *)GPTR(a))
#define MEM32(a) (*(uint32_t *)GPTR(a))
uint32_t g_eax,g_ebx,g_ecx,g_edx,g_esp,g_ebp,g_esi,g_edi;
static int rhi_mode;
int rhi_trace_enabled;
d3d_gl_limits_t d3d_gl_limits;
static int physical=1, pw=2340, ph=1080;
static int display_size(int *w,int *h) {*w=pw;*h=ph;return physical;}
static int (*test_display_hook)(int *,int *)=display_size;
#define void_android_display_size test_display_hook
void void_input_screen_size(int *w,int *h) {*w=1280;*h=720;}
void void_log(const char *fmt,...) {(void)fmt;}
void void_fatal(const char *fmt,...) {(void)fmt;abort();}
uint32_t void_utf8_to_ga(const char *s,uint32_t out,uint32_t size)
{return (uint32_t)snprintf((char *)GPTR(out),size,"%s",s);}
static void rhi_trace_com(const char *name,void_fn entry,uint32_t guest)
{(void)name;(void)entry;(void)guest;}
static unsigned installed;
static uint32_t installed_va[32];
void void_dispatch_add(uint32_t va,void_fn entry)
{
    (void)entry; assert(va);
    if (installed < 32) installed_va[installed] = va;
    ++installed;
}
static int dispatch_has(uint32_t va)
{
    for (unsigned i = 0; i < installed && i < 32; ++i)
        if (installed_va[i] == va) return 1;
    return 0;
}
#undef VLOG
#define VLOG(...) ((void)0)
/* DATA */
/* FORMATS */
#include "rhi_boot.inc"
/* INSTALL */
/* HELPERS */
/* METHODS */
int broken_original;
unsigned orig_ctor, orig_update, orig_cleanup, orig_resolution, orig_available;
void sub_01590FE0(void) {++orig_ctor;g_esp+=4;}
void sub_0158D870(void) {++orig_ctor;g_eax=g_ecx;g_esp+=4;if(broken_original)++g_ebx;}
void sub_0158BC90(void) {++orig_update;g_esp+=4;}
void sub_0158CD20(void) {++orig_cleanup;g_esp+=4;}
void sub_0158B6B0(void) {++orig_resolution;g_esp+=12;}
void sub_0158C950(void) {++orig_available;g_esp+=12;}
unsigned orig_depth;
void sub_01596A70(void) {++orig_depth;g_esp+=16;}
unsigned depth_publish_n;
unsigned depth_publish_state[8];
void rhi_boot_depth_publish(d3d_device *d, const void *addr, uint32_t n, unsigned state)
{
    (void)d; (void)addr; (void)n;
    if (depth_publish_n < 8) depth_publish_state[depth_publish_n] = state;
    ++depth_publish_n;
}
static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
static uint32_t resolution_blob = 0x70000;
void sub_01279C50(void)
{
    uint32_t count = MEM32(g_esp + 4);
    uint32_t num = MEM32(g_ecx + 4);
    uint32_t max = MEM32(g_ecx + 8);
    uint32_t need = num + count;
    if (need > max) {
        MEM32(g_ecx) = resolution_blob;
        resolution_blob += need * 12u;
        MEM32(g_ecx + 8) = need;
    }
    MEM32(g_ecx + 4) = need;
    g_eax = num;
    g_esp += 8;
}
const char *void_data_dir(void)
{
    const char *e = getenv("UT3_TEST_DATA");
    return e && *e ? e : "/tmp/ut3-rhi-boot-absent";
}
d3d_device *g_d3d_device;
RhiContextBinding rhi_context_binding;
static unsigned reg_n, unreg_n, assoc_n, open_n, reset_n, frame_n, close_n, list_n, note_n;
static int reg_live, boot_fail, started_gles, started_vk, walk_saw_bind, walk_missed_bind;
static uint32_t reg_rhi;
static void *reg_legacy;
static d3d_device boot_dev;
static d3d_surface boot_backing;
RhiContext *rhi_context_register(uint32_t rhi, void *legacy)
{
    assert(rhi);
    if (reg_live && reg_rhi == rhi) abort();
    reg_live = 1; reg_rhi = rhi; reg_legacy = legacy; ++reg_n;
    return (RhiContext *)(uintptr_t)1;
}
void rhi_context_unregister(uint32_t rhi)
{
    if (reg_live && reg_rhi == rhi) reg_live = 0;
    ++unreg_n; (void)rhi;
}
void rhi_context_associate(uint32_t rhi, uint32_t com_guest, int mode)
{
    assert(mode != 1); ++assoc_n; (void)rhi; (void)com_guest;
}
void sub_00E65540(void) { g_eax = 0x90000; ++list_n; }
uint32_t void_call_guest_this(uint32_t va, uint32_t this_ptr, int nargs, const uint32_t *args)
{
    assert(!nargs && !args && this_ptr == 0x92000 && (va == 0x1111 || va == 0x2222));
    assert(MEM32(0x1DF1340) == 1);
    assert(MEM32(rhi_context_binding.guest + 0x10) == 0x94000);
    /* The walk must already see the mode-1 context. [RHI+0xC] is still 0. */
    if (reg_live && g_d3d_device && rhi_context_binding.guest &&
        rhi_context_binding.legacy == g_d3d_device && !MEM32(rhi_context_binding.guest + 0xC))
        walk_saw_bind = 1;
    else
        walk_missed_bind = 1;
    ++note_n; return 0;
}
uint32_t d3d_boot_open(uint32_t w, uint32_t h)
{
    ++open_n;
    const char *r = getenv("UT3_RENDERER");
    if (r && !strcmp(r, "vulkan")) ++started_vk; else ++started_gles;
    if (boot_fail) return D3DERR_NOTAVAILABLE;
    memset(&boot_dev, 0, sizeof boot_dev);
    boot_dev.pp[0] = w; boot_dev.pp[1] = h; boot_dev.com.guest = 0;
    boot_dev.backbuffer = &boot_backing;
    g_d3d_device = &boot_dev;
    return D3D_OK;
}
uint32_t d3d_boot_reset(uint32_t w, uint32_t h)
{
    if (!g_d3d_device) return D3DERR_INVALIDCALL;
    ++reset_n; g_d3d_device->pp[0] = w; g_d3d_device->pp[1] = h; return D3D_OK;
}
void rhi_boot_backbuffer(uint32_t rhi, d3d_surface *surface)
{ assert(rhi_boot_native_enabled()); MEM32(rhi + 0x10) = surface ? 0x94000 : 0; }
void d3d_boot_frame(void) { assert(g_d3d_device); ++frame_n; }
void d3d_boot_close(void) { if (!g_d3d_device) return; g_d3d_device = NULL; ++close_n; }
static uint32_t invoke(void_fn fn,unsigned n,const uint32_t *args)
{
    g_esp=0x10000;MEM32(g_esp)=0x12345678;
    for(unsigned i=0;i<n;++i)MEM32(g_esp+4+4*i)=args[i];
    fn();assert(g_esp==0x10004+4*n);return g_eax;
}
static void generated_caps_caller(void)
{
    g_esp=0x10000;g_esi=0x2000;g_edi=0;
    MEM32(g_esi+8)=0x3000;MEM32(0x3000)=0x4000;MEM32(0x4038)=14;
#define eax g_eax
#define ecx g_ecx
#define edx g_edx
#define esp g_esp
#define esi g_esi
#define edi g_edi
#define PUSH32(s,v) do {(s)-=4;MEM32(s)=(v);}while(0)
goto L_0158DA7F;
/* CALLER */
    assert(eax==14);PUSH32(esp,0xABCDEF);d3d9_GetDeviceCaps();
    assert(g_esp==0x10000 && !g_eax);
#undef eax
#undef ecx
#undef edx
#undef esp
#undef esi
#undef edi
}
static uint64_t failures(void){RhiBootCounters c;rhi_boot_counters(&c);return c.mismatches;}
int main(void)
{
    rhi_mode=0;rhi_boot_install();assert(!installed);
    assert(!dispatch_has(0x0158B6B0u) && !dispatch_has(0x0158C950u));
    rhi_mode=2;rhi_boot_install();assert(installed==3);
    assert(!dispatch_has(0x0158B6B0u) && !dispatch_has(0x0158C950u));
    for(unsigned backend=0;backend<2;++backend) {
        setenv("UT3_RENDERER",backend?"vulkan":"gles",1);
        d3d_gl_limits=(d3d_gl_limits_t){backend?4096:2048,backend?1024:256,backend?4:2,0};
        uint32_t ident[]={0x3000,0,0,0x20000};
        assert(!invoke(d3d9_GetAdapterIdentifier,4,ident));
        assert(MEM32(0x20000+1064)==0x10DE && MEM32(0x20000+1068)==0x2882);
        generated_caps_caller();
        assert(MEM32(0x10028+88)==d3d_gl_limits.max_texture);
        assert(MEM32(0x10028+96)==d3d_gl_limits.max_3d_texture);
        assert(MEM32(0x10028+260)==d3d_gl_limits.max_draw_buffers);
        uint32_t sizes[25][2];unsigned n=rhi_boot_modes(sizes);
        const uint32_t count_args[]={0x3000,0,22};
        assert(invoke(d3d9_GetAdapterModeCount,3,count_args)==n);
        for(unsigned i=0;i<n;++i) {
            uint32_t args[]={0x3000,0,22,i,0x20000};
            assert(!invoke(d3d9_EnumAdapterModes,5,args));
            assert(MEM32(0x20000)==sizes[i][0]&&MEM32(0x20004)==sizes[i][1]);
        }
        const uint32_t usages[]={0,1,2,0x200,0x400,0x80000,0x100000,0x20000,0x40000,0x10000,0x20001};
        for(unsigned f=0;f<sizeof formats/sizeof formats[0];++f)
            for(unsigned type=1;type<=7;++type)
                for(unsigned u=0;u<sizeof usages/sizeof usages[0];++u) {
                    uint32_t args[]={0x3000,0,1,22,usages[u],type,formats[f].d3d};
                    invoke(d3d9_CheckDeviceFormat,7,args);
                }
        uint32_t bad[]={0x3000,0,1,22,0,3,0xFFFFFFFF};
        assert(invoke(d3d9_CheckDeviceFormat,7,bad)==D3DERR_NOTAVAILABLE);
        uint32_t bad_mode[]={0x3000,0,22,n,0x20000};
        MEM32(0x20000)=0xAABBCCDD;
        assert(invoke(d3d9_EnumAdapterModes,5,bad_mode)==D3DERR_INVALIDCALL);
        assert(MEM32(0x20000)==0xAABBCCDD);
        assert(!failures());
    }
    physical=0;uint32_t disp[]={0x3000,0,0x20000};
    assert(!invoke(d3d9_GetAdapterDisplayMode,3,disp));
    assert(MEM32(0x20000)==1280&&MEM32(0x20004)==720);
    setenv("UT3_RENDER_WIDTH","1056",1);setenv("UT3_RENDER_HEIGHT","480",1);
    setenv("UT3_FPS_LIMIT","90",1);
    assert(!invoke(d3d9_GetAdapterDisplayMode,3,disp));
    assert(MEM32(0x20000)==1056&&MEM32(0x20004)==480&&MEM32(0x20008)==90);
    setenv("UT3_RENDER_WIDTH","-1",1);setenv("UT3_FPS_LIMIT","garbage",1);
    assert(!invoke(d3d9_GetAdapterDisplayMode,3,disp));
    assert(MEM32(0x20000)==1280&&MEM32(0x20008)==60);
    assert(!failures());

    /* Corrupt independent legacy observations: bytes, HRESULT, count and mode. */
    uint32_t capargs[]={0x3000,0,1,0x20000};invoke(d3d9_GetDeviceCaps,4,capargs);
    MEM32(0x20000+88)^=1;g_esp=0x10000;
    for(unsigned i=0;i<4;++i)MEM32(g_esp+4+4*i)=capargs[i];
    rhi_boot_adapter_observe(14,0);assert(failures()==1);
    uint32_t formatargs[]={0x3000,0,1,22,0,3,21};
    for(unsigned i=0;i<7;++i)MEM32(g_esp+4+4*i)=formatargs[i];
    rhi_boot_adapter_observe(10,D3DERR_NOTAVAILABLE);assert(failures()==2);
    rhi_boot_adapter_observe(4,2);assert(failures()==3);
    uint32_t modeargs[]={0x3000,0,22,0,0x20000};
    invoke(d3d9_EnumAdapterModes,5,modeargs);MEM32(0x20000)^=1;g_esp=0x10000;
    for(unsigned i=0;i<5;++i)MEM32(g_esp+4+4*i)=modeargs[i];
    rhi_boot_adapter_observe(7,0);assert(failures()==4);
    /* Sequence accounting must detect missing/reordered steps with trace off. */
    rhi_boot_phase=1;rhi_boot_step(RHI_BOOT_DEVICE);assert(failures()==5);
    rhi_boot_phase=1;rhi_boot_step(RHI_BOOT_READY);rhi_boot_step(RHI_BOOT_DEVICE);
    rhi_boot_step(RHI_BOOT_COMPLETE);assert(failures()==5);
    rhi_boot_counts=(RhiBootCounters){0};rhi_boot_phase=0;rhi_trace_enabled=1;
    for(unsigned pass=0;pass<2;++pass) {
        rhi_boot_resource("IDirect3D9");rhi_boot_step(RHI_BOOT_READY);
        rhi_boot_resource("IDirect3DDevice9");rhi_boot_step(RHI_BOOT_DEVICE);
        rhi_boot_resource("IDirect3DSurface9");rhi_boot_resource("IDirect3DSwapChain9");
        rhi_boot_step(RHI_BOOT_COMPLETE);
        rhi_boot_resource("IDirect3DTexture9"); /* steady resources excluded */
        rhi_boot_step(RHI_BOOT_RESET);rhi_boot_step(RHI_BOOT_RESET);
        rhi_boot_step(RHI_BOOT_DESTROY);
    }
    RhiBootCounters c;rhi_boot_counters(&c);
    assert(c.adapters==2&&c.devices==2&&c.com_boot==8&&c.backend_ready==2);
    assert(c.resets==4&&c.teardowns==2&&c.expected_legacy==2&&!c.mismatches);
    rhi_trace_enabled=0;g_esp=0x10000;g_ecx=0x2000;
    __wrap_sub_0158D870();assert(g_esp==0x10004&&g_eax==0x2000&&!failures());
    g_esp=0x10000;broken_original=1;__wrap_sub_0158D870();assert(failures()==1);
    g_esp=0x10000;__wrap_sub_0158BC90();assert(g_esp==0x10004);
    g_esp=0x10000;__wrap_sub_0158CD20();assert(g_esp==0x10004);
    /* mode is 2 here, so GetSupportedResolution stays on the lifted body. */
    MEM32(0x6100)=0x11111111; MEM32(0x6104)=0x22222222;
    g_esp=0x10000; MEM32(0x10004)=0x6100; MEM32(0x10008)=0x6104;
    g_ebx=1; g_ebp=2; g_esi=3; g_edi=4; g_eax=0;
    __wrap_sub_0158B6B0();
    assert(orig_resolution==1 && g_esp==0x1000C && g_eax==0);
    assert(MEM32(0x6100)==0x11111111 && MEM32(0x6104)==0x22222222);
    assert(g_ebx==1 && g_ebp==2 && g_esi==3 && g_edi==4);
    /* mode 2: GetAvailableResolutions stays on the lift. */
    MEM32(0x6200)=0x33333333; MEM32(0x6204)=4; MEM32(0x6208)=4;
    g_esp=0x10000; MEM32(0x10004)=0x6200; MEM32(0x10008)=1;
    g_eax=0; g_ebx=1; g_ebp=2; g_esi=3; g_edi=4;
    __wrap_sub_0158C950();
    assert(orig_available==1 && g_esp==0x1000C && g_eax==0);
    assert(MEM32(0x6200)==0x33333333 && MEM32(0x6204)==4);
    assert(g_ebx==1 && g_ebp==2 && g_esi==3 && g_edi==4);
    /* Mode 0 and mode 2 keep SetDepthBoundsTest on the lift, switches or not. */
    rhi_mode = 0;
    MEM32(0) = 0xA5A5A5A5u;
    g_esp = 0x10000; g_ecx = 0x5000; g_eax = 0x42;
    MEM32(g_esp + 4) = 1; MEM32(g_esp + 8) = 0; MEM32(g_esp + 12) = 0;
    __wrap_sub_01596A70();
    assert(orig_depth == 1 && g_esp == 0x10010 && g_eax == 0x42 && MEM32(0) == 0xA5A5A5A5u);
    rhi_mode = 2;
    g_esp = 0x10000; g_eax = 7;
    __wrap_sub_01596A70();
    assert(orig_depth == 2 && g_esp == 0x10010 && g_eax == 7);
    assert(!dispatch_has(0x01596A70u));
    uint32_t ident[]={0x3000,0,0,0x20000};
    assert(!invoke(d3d9_GetAdapterIdentifier,4,ident));
    MEM32(0x20000+1064)^=1;g_esp=0x10000;
    for(unsigned i=0;i<4;++i)MEM32(g_esp+4+4*i)=ident[i];
    rhi_boot_adapter_observe(5,0);assert(failures()==2);
    extern void external_constructor_call(void);
    g_esp=0x10000;external_constructor_call();
    assert(g_esp==0x10004&&failures()==2+RH19_LINK_WRAPPED);
    puts("RH19 preparation: literal caps caller, adapter modes/formats, two backend limit profiles, HRESULTs, boundary forwarding, telemetry and seven mismatch mutations PASS");
    if (!getenv("UT3_RHI_BOOT_PHASE")) {
        assert(orig_ctor >= 1 && orig_update >= 1 && orig_cleanup >= 1);
        puts("rhi-boot absent: CreateDevice path still forwarded");
        puts("Native-only bootstrap/reset/teardown remains blocked; no GPU or game startup result is claimed");
        return 0;
    }
    assert(orig_ctor >= 1);
    /* rhi-boot=1 with rhi-token absent must call the lifted bodies. Viewports
     * are valid so a build that ignores the token still gets through the ctor. */
    if (!strcmp(getenv("UT3_RHI_BOOT_PHASE"), "token-off")) {
        rhi_mode = 1;
        broken_original = 0;
        unsigned c0 = orig_ctor, u0 = orig_update, k0 = orig_cleanup, o0 = open_n;
        const uint32_t rhi = 0x5000, vp = 0x5A00, arr = 0x5800;
        memset(GPTR(rhi), 0, 0xA4);
        MEM32(arr) = vp; MEM32(vp + 0x10) = 640; MEM32(vp + 0x14) = 480;
        MEM32(rhi + 0x14) = arr; MEM32(rhi + 0x18) = 1;
        g_esp = 0x10000; g_ecx = rhi; g_ebx = 9; g_ebp = 8; g_esi = 7; g_edi = 6;
        __wrap_sub_0158D870();
        assert(orig_ctor == c0 + 1 && open_n == o0);
        assert(g_esp == 0x10004 && g_eax == rhi && g_ebx == 9 && g_ebp == 8 && g_esi == 7 && g_edi == 6);
        g_esp = 0x10000; g_ecx = rhi; __wrap_sub_0158BC90();
        assert(orig_update == u0 + 1 && open_n == o0 && g_esp == 0x10004);
        g_esp = 0x10000; g_ecx = rhi; __wrap_sub_0158CD20();
        assert(orig_cleanup == k0 + 1 && open_n == o0 && g_esp == 0x10004);
        unsigned res = orig_resolution;
        MEM32(0x6100)=0x11111111; MEM32(0x6104)=0x22222222;
        g_esp = 0x10000; MEM32(0x10004)=0x6100; MEM32(0x10008)=0x6104;
        __wrap_sub_0158B6B0();
        assert(orig_resolution == res + 1 && g_esp == 0x1000C && MEM32(0x6100)==0x11111111);
        unsigned reg = installed, avail = orig_available;
        rhi_boot_install();
        assert(installed == reg + 3);
        assert(!dispatch_has(0x0158B6B0u) && !dispatch_has(0x0158C950u));
        MEM32(0x6200)=0x10; MEM32(0x6204)=1; MEM32(0x6208)=2;
        g_esp = 0x10000; MEM32(g_esp + 4)=0x6200; MEM32(g_esp + 8)=0; g_eax = 5;
        __wrap_sub_0158C950();
        assert(orig_available == avail + 1 && g_eax == 5 && MEM32(0x6200)==0x10 && g_esp==0x1000C);
        unsigned depth = orig_depth;
        g_esp = 0x10000; g_ecx = rhi; MEM32(g_esp + 4) = 1; MEM32(g_esp + 8) = 0; MEM32(g_esp + 12) = 0;
        __wrap_sub_01596A70();
        assert(orig_depth == depth + 1 && g_esp == 0x10010);
        assert(!dispatch_has(0x01596A70u));
        puts("rhi-boot=1 rhi-token absent: ctor, update and cleanup forwarded");
        return 0;
    }
    if (!strcmp(getenv("UT3_RHI_BOOT_PHASE"), "boot-off")) {
        rhi_mode = 1;
        unsigned reg = installed, avail = orig_available;
        rhi_boot_install();
        assert(installed == reg + 3);
        assert(!dispatch_has(0x0158B6B0u) && !dispatch_has(0x0158C950u));
        MEM32(0x6200)=0x10; MEM32(0x6204)=1; MEM32(0x6208)=2;
        g_esp = 0x10000; MEM32(g_esp + 4)=0x6200; MEM32(g_esp + 8)=1; g_eax = 5;
        __wrap_sub_0158C950();
        assert(orig_available == avail + 1 && g_eax == 5 && MEM32(0x6200)==0x10 && g_esp==0x1000C);
        unsigned depth = orig_depth;
        g_esp = 0x10000; g_ecx = 0x5000; MEM32(g_esp + 4) = 1; MEM32(g_esp + 8) = 0; MEM32(g_esp + 12) = 0;
        __wrap_sub_01596A70();
        assert(orig_depth == depth + 1 && g_esp == 0x10010);
        assert(!dispatch_has(0x01596A70u));
        puts("rhi-token=1 rhi-boot absent: 0158B6B0 and 0158C950 stay on the lift");
        return 0;
    }
    /* Valid viewports, so v1 reaches notify. The ctor must not open, and
     * 0x1DF1340 must be 1 after the update walk, and 0 after cleanup. */
    if (!strcmp(getenv("UT3_RHI_BOOT_PHASE"), "flag")) {
        rhi_mode = 1;
        const uint32_t rhi = 0x4000, vp = 0x4A00, arr = 0x4800;
        memset(GPTR(rhi), 0, 0xA4);
        MEM32(arr) = vp; MEM32(vp + 0x10) = 640; MEM32(vp + 0x14) = 480;
        MEM32(rhi + 0x14) = arr; MEM32(rhi + 0x18) = 1;
        unsigned o0 = open_n;
        g_esp = 0x10000; g_ecx = rhi; g_ebx = 9; g_ebp = 8; g_esi = 7; g_edi = 6;
        __wrap_sub_0158D870();
        assert(MEM32(0x1DF1340) == 0 && open_n == o0);
        assert(g_esp == 0x10004 && g_eax == rhi && g_ebx == 9);
        MEM32(arr) = vp; MEM32(vp + 0x10) = 640; MEM32(vp + 0x14) = 480;
        MEM32(rhi + 0x14) = arr; MEM32(rhi + 0x18) = 1;
        g_esp = 0x10000; g_ecx = rhi; __wrap_sub_0158BC90();
        assert(open_n == o0 + 1 && MEM32(0x1DF1340) == 1 && g_d3d_device);
        assert(MEM32(0x1D1A15C) == 21 && MEM32(0x1D1A1C8) == 31 && MEM32(0x1D1A1EC) == 21);
        g_esp = 0x10000; g_ecx = rhi; __wrap_sub_0158CD20();
        assert(MEM32(0x1DF1340) == 0 && !g_d3d_device);
        puts("GIsRHIInitialized is 1 after boot and 0 after cleanup");
        return 0;
    }
    unsigned base_ctor = orig_ctor, base_update = orig_update, base_cleanup = orig_cleanup;
    unsigned reg = installed;
    rhi_mode = 1;
    rhi_boot_install();
    assert(dispatch_has(0x0158B6B0u) && dispatch_has(0x0158C950u) && dispatch_has(0x01596A70u));
    assert(installed == reg + 7);
    /* Gate on, [RHI+0xC]==0: clip planes and the bias global, no lift. */
    {
        unsigned depth = orig_depth;
        memset(&boot_dev, 0, sizeof boot_dev);
        g_d3d_device = &boot_dev;
        const uint32_t rhi = 0x6600, nearv = 0x6700, farv = 0x6740;
        memset(GPTR(rhi), 0, 0xA4);
        MEM32(0) = 0xA5A5A5A5u;
        MEM32(0x017343D8u) = fbits(1.f);
        MEM32(0x0174C05Cu) = fbits(-1.f);
        MEM32(0x01872330u) = fbits(0.25f);
        MEM32(0x01DF1368u) = 0x11111111u;
        memset(GPTR(nearv), 0, 16); memset(GPTR(farv), 0, 16);
        MEM32(nearv + 8) = fbits(-2.f); MEM32(nearv + 12) = fbits(1.f);
        MEM32(farv + 8) = fbits(0.5f); MEM32(farv + 12) = fbits(2.f);
        g_esp = 0x10000; g_ecx = rhi; g_eax = 0x55; g_ebx = 1; g_ebp = 2; g_esi = 3; g_edi = 4;
        MEM32(g_esp + 4) = 1; MEM32(g_esp + 8) = nearv; MEM32(g_esp + 12) = farv;
        depth_publish_n = 0;
        __wrap_sub_01596A70();
        assert(orig_depth == depth && g_esp == 0x10010 && g_eax == 0x55);
        assert(g_ebx == 1 && g_ebp == 2 && g_esi == 3 && g_edi == 4);
        assert(MEM32(0) == 0xA5A5A5A5u && MEM32(rhi + 0xC) == 0);
        assert(MEM32(0x01DF1368u) == fbits(0.25f));
        assert(boot_dev.st.rs[0x98] == 3);
        assert(boot_dev.st.clip_planes[0][0] == 0.f && boot_dev.st.clip_planes[0][1] == 0.f);
        assert(boot_dev.st.clip_planes[0][2] == 1.f && boot_dev.st.clip_planes[0][3] == 0.f);
        assert(boot_dev.st.clip_planes[1][0] == 0.f && boot_dev.st.clip_planes[1][1] == 0.f);
        assert(boot_dev.st.clip_planes[1][2] == -1.f && boot_dev.st.clip_planes[1][3] == 0.25f);
        assert(depth_publish_n == 3 && depth_publish_state[0] == 0x98u);
        assert(depth_publish_state[1] == 256u && depth_publish_state[2] == 256u);
        g_esp = 0x10000; MEM32(g_esp + 4) = 0; MEM32(g_esp + 8) = 0; MEM32(g_esp + 12) = 0;
        __wrap_sub_01596A70();
        assert(orig_depth == depth && boot_dev.st.rs[0x98] == 0 && MEM32(0x01DF1368u) == 0);
        assert(MEM32(0) == 0xA5A5A5A5u && g_esp == 0x10010);
        MEM32(rhi + 0x38) = 1; MEM32(0x01DF1368u) = 0x11111111u;
        MEM32(nearv + 8) = fbits(2.f); MEM32(farv + 8) = fbits(-4.f); MEM32(farv + 12) = fbits(2.f);
        g_esp = 0x10000; MEM32(g_esp + 4) = 1; MEM32(g_esp + 8) = nearv; MEM32(g_esp + 12) = farv;
        __wrap_sub_01596A70();
        assert(orig_depth == depth && MEM32(0x01DF1368u) == 0x11111111u);
        assert(boot_dev.st.rs[0xB4] == 0x4244564Eu && boot_dev.st.rs[0xB6] == 0 && boot_dev.st.rs[0xB7] == 0);
        MEM32(nearv + 8) = fbits(0.25f); MEM32(nearv + 12) = fbits(1.f);
        MEM32(farv + 8) = fbits(0.75f); MEM32(farv + 12) = fbits(1.f);
        g_esp = 0x10000; MEM32(g_esp + 4) = 1; MEM32(g_esp + 8) = nearv; MEM32(g_esp + 12) = farv;
        __wrap_sub_01596A70();
        assert(orig_depth == depth && boot_dev.st.rs[0xB6] == fbits(0.25f) && boot_dev.st.rs[0xB7] == fbits(0.75f));
        assert(MEM32(0x01DF1368u) == 0x11111111u && MEM32(0) == 0xA5A5A5A5u);
        g_d3d_device = NULL;
    }
    for (unsigned backend = 0; backend < 2; ++backend) {
        setenv("UT3_RENDERER", backend ? "vulkan" : "gles", 1);
        d3d_gl_limits = (d3d_gl_limits_t){backend ? 4096 : 2048, backend ? 1024 : 256, backend ? 4 : 2, 0};
        unsigned o0 = open_n, r0 = reset_n, f0 = frame_n, c0 = close_n, l0 = list_n, n0 = note_n;
        int g0 = started_gles, v0 = started_vk;
        rhi_mode = 1;
        if (backend == 0) {
            setenv("UT3_RENDER_WIDTH", "1920", 1);
            setenv("UT3_RENDER_HEIGHT", "1080", 1);
            unsigned res = orig_resolution;
            MEM32(0x6100) = 1; MEM32(0x6104) = 2;
            g_esp = 0x10000; MEM32(g_esp + 4) = 0x6100; MEM32(g_esp + 8) = 0x6104;
            g_ebx = 9; g_ebp = 8; g_esi = 7; g_edi = 6;
            __wrap_sub_0158B6B0();
            assert(orig_resolution == res && MEM32(0x6100) == 1920 && MEM32(0x6104) == 1080);
            assert(g_eax == 1 && g_esp == 0x1000C && g_ebx == 9 && g_ebp == 8 && g_esi == 7 && g_edi == 6);
            unsigned avail = orig_available;
            memset(GPTR(0x6300), 0, 12);
            g_esp = 0x10000; MEM32(g_esp + 4) = 0x6300; MEM32(g_esp + 8) = 1;
            g_ebx = 9; g_ebp = 8; g_esi = 7; g_edi = 6;
            __wrap_sub_0158C950();
            assert(orig_available == avail && g_eax == 1 && g_esp == 0x1000C);
            assert(MEM32(0x6304) == 1 && MEM32(0x6308) >= 1);
            uint32_t mode = MEM32(0x6300);
            assert(mode && MEM32(mode) == 1920 && MEM32(mode + 4) == 1080 && MEM32(mode + 8) == 60);
            assert(g_ebx == 9 && g_ebp == 8 && g_esi == 7 && g_edi == 6);
            memset(GPTR(0x6400), 0, 12);
            g_esp = 0x10000; MEM32(g_esp + 4) = 0x6400; MEM32(g_esp + 8) = 0;
            __wrap_sub_0158C950();
            assert(MEM32(0x6404) == 1 && MEM32(MEM32(0x6400)) == 1920 && MEM32(MEM32(0x6400) + 8) == 60);
            int keep_physical = physical, keep_w = pw, keep_h = ph;
            physical = 1; pw = 0; ph = 0;
            unsetenv("UT3_RENDER_WIDTH"); unsetenv("UT3_RENDER_HEIGHT");
            MEM32(0x6100) = 7; MEM32(0x6104) = 8;
            g_esp = 0x10000; MEM32(g_esp + 4) = 0x6100; MEM32(g_esp + 8) = 0x6104;
            __wrap_sub_0158B6B0();
            assert(MEM32(0x6100) == 1280 && MEM32(0x6104) == 720 && g_eax == 1 && g_esp == 0x1000C);
            physical = keep_physical; pw = keep_w; ph = keep_h;
            setenv("UT3_RENDER_WIDTH", "-1", 1);
            setenv("UT3_RENDER_HEIGHT", "480", 1);
        }
        for (unsigned slot = 0; slot < 4; ++slot) MEM32(0x1763918 + slot * 4) = 0x5151;
        MEM32(0x1DBDD0C) = 0;
        MEM32(0x90000) = 0x91000; MEM32(0x91000) = 0x92000; MEM32(0x91004) = 0;
        MEM32(0x92000) = 0x93000; MEM32(0x93004) = 0x1111; MEM32(0x9300C) = 0x2222;
        const uint32_t rhi = 0x4000, vp = 0x4A00, arr = 0x4800;
        /* Same as sub_0158DD20: GMalloc 0xA4, not zeroed, then the ctor.
         * +0x14/+0x18 are still garbage here. */
        memset(GPTR(rhi), 0xA5, 0xA4);
        g_esp = 0x10000; g_ecx = rhi; g_ebx = 9; g_ebp = 8; g_esi = 7; g_edi = 6;
        boot_fail = 1;
        __wrap_sub_0158D870();
        assert(g_esp == 0x10004 && g_eax == rhi && g_ebx == 9 && g_ebp == 8 && g_esi == 7 && g_edi == 6);
        assert(open_n == o0 && !g_d3d_device && list_n == l0);
        assert(MEM32(rhi) == 0x01BA8970u && MEM32(rhi + 0x14) == 0 && MEM32(rhi + 0x18) == 0);
        assert(MEM32(0x1DF1340) == 0);
        assert(orig_ctor == base_ctor && orig_update == base_update && orig_cleanup == base_cleanup);
        /* functions_0693.c fills the viewport array immediately before update. */
        MEM32(arr) = vp; MEM32(vp + 0x10) = 640; MEM32(vp + 0x14) = 480;
        MEM32(rhi + 0x14) = arr; MEM32(rhi + 0x18) = 1;
        g_esp = 0x10000; g_ecx = rhi; __wrap_sub_0158BC90();
        assert(open_n == o0 + 1 && !g_d3d_device && rhi_boot_status() == D3DERR_NOTAVAILABLE);
        assert(started_gles + started_vk == g0 + v0 + 1);
        assert((backend ? started_vk : started_gles) == (backend ? v0 : g0) + 1);
        assert((backend ? started_gles : started_vk) == (backend ? g0 : v0));
        assert(list_n == l0 && MEM32(0x1DF1340) == 0);
        g_esp = 0x10000; g_ecx = rhi; __wrap_sub_0158CD20();
        assert(close_n == c0 && MEM32(0x1DF1340) == 0);
        boot_fail = 0;
        memset(GPTR(rhi), 0xA5, 0xA4);
        g_esp = 0x10000; g_ecx = rhi; g_ebx = 9; g_ebp = 8; g_esi = 7; g_edi = 6;
        __wrap_sub_0158D870();
        assert(g_eax == rhi && g_esp == 0x10004 && open_n == o0 + 1 && !g_d3d_device);
        assert(MEM32(rhi) == 0x01BA8970u && MEM32(rhi + 0x3C) == 0x01BA8950u && MEM32(rhi + 0x6C) == 8);
        assert(MEM32(rhi + 0x14) == 0 && MEM32(rhi + 0x18) == 0 && MEM32(0x1DF1340) == 0);
        uint8_t caps[304]; rhi_boot_caps(caps);
        uint32_t ps, bits; memcpy(&ps, caps + 0xCC, 4); memcpy(&bits, caps + 0xEC, 4);
        uint32_t plat = (ps & 0xFF00u) < 0x300u ? 3u : MEM32(0x1DECB50);
        assert(MEM32(0x1DF1380) == (bits & 1u) && MEM32(0x1DF1384) == (bits & 1u));
        assert(MEM32(0x1DF1388) == ((bits >> 1) & 1u) && MEM32(0x1DF1394) == ((bits >> 2) & 1u));
        assert(MEM32(0x1DF1398) == ((bits >> 8) & 1u) && MEM32(0x1DECB50) == plat);
        assert(MEM32(0x1DECB54) == 0x5151 && MEM32(0x1D19F64) == 0x74 && MEM32(0x1D1A210) == 0x34324644u);
        uint32_t capargs[] = {0x3000, 0, 1, 0x20000};
        assert(!invoke(d3d9_GetDeviceCaps, 4, capargs));
        assert(!memcmp(GPTR(0x20000), caps, sizeof caps));
        assert(MEM32(0x20000 + 88) == d3d_gl_limits.max_texture);
        assert(MEM32(0x20000 + 96) == d3d_gl_limits.max_3d_texture);
        assert(MEM32(0x20000 + 260) == d3d_gl_limits.max_draw_buffers);
        MEM32(arr) = vp; MEM32(vp + 0x10) = 640; MEM32(vp + 0x14) = 480;
        MEM32(rhi + 0x14) = arr; MEM32(rhi + 0x18) = 1;
        g_esp = 0x10000; g_ecx = rhi; __wrap_sub_0158BC90();
        assert(open_n == o0 + 2 && g_d3d_device && !g_d3d_device->com.guest);
        assert(g_d3d_device->pp[0] == 640 && g_d3d_device->pp[1] == 480);
        assert(MEM32(rhi + 0xC) == 0 && rhi_context_binding.guest == rhi && rhi_context_binding.legacy == g_d3d_device);
        assert(walk_saw_bind && !walk_missed_bind);
        assert(list_n == l0 + 2 && note_n == n0 + 2 && MEM32(0x1DF1340) == 1 && g_esp == 0x10004);
        g_esp = 0x10000; g_ecx = rhi; __wrap_sub_0158BC90();
        assert(frame_n == f0 + 1 && reset_n == r0 && g_esp == 0x10004 && MEM32(0x1DF1340) == 1);
        MEM32(vp + 0x10) = 800; MEM32(vp + 0x14) = 600;
        g_esp = 0x10000; g_ecx = rhi; __wrap_sub_0158BC90();
        assert(reset_n == r0 + 1 && g_d3d_device->pp[0] == 800 && g_d3d_device->pp[1] == 600);
        assert(MEM32(0x1DF1340) == 1);
        MEM32(rhi + 0x24) = 1;
        g_esp = 0x10000; g_ecx = rhi; __wrap_sub_0158BC90();
        assert(reset_n == r0 + 2 && !MEM32(rhi + 0x24) && frame_n == f0 + 1);
        assert(list_n == l0 + 6 && note_n == n0 + 6 && MEM32(0x1DF1340) == 1);
        assert(walk_saw_bind && !walk_missed_bind && !MEM32(rhi + 0xC));
        assert(orig_ctor == base_ctor && orig_update == base_update && orig_cleanup == base_cleanup);
        g_esp = 0x10000; g_ecx = rhi; __wrap_sub_0158CD20();
        assert(MEM32(0x1DF1340) == 0);
        g_esp = 0x10000; g_ecx = rhi; __wrap_sub_0158CD20();
        assert(close_n == c0 + 1 && !g_d3d_device && g_esp == 0x10004 && MEM32(0x1DF1340) == 0);
        assert(!reg_live);
    }
    puts("rhi-boot=1 rhi-token=1: garbage ctor, GLES and Vulkan caps, two recreates, loss clear, teardown, zero CreateDevice");
}
'''
source = source.replace('/* DATA */', data).replace('/* FORMATS */', format_data)
source = source.replace('/* INSTALL */', function((HOST / 'features.c').read_text(), 'void rhi_boot_install(void)\n'))
source = source.replace('/* HELPERS */', helpers).replace('/* METHODS */', methods).replace('/* CALLER */', caller)
originals = '\n'.join(function(source, 'void sub_' + va + '(void)') for va in ('0158D870', '0158BC90', '0158CD20'))
for va in ('0158D870', '0158BC90', '0158CD20'):
    source = source.replace(function(source, 'void sub_' + va + '(void)'), '')
with tempfile.TemporaryDirectory(prefix='ut3-rh19-') as tmp:
    p = Path(tmp)
    (p / 'test.c').write_text(source)
    (p / 'original.c').write_text('#include <stdint.h>\nextern uint32_t g_eax,g_ecx,g_esp,g_ebx;\nextern int broken_original;\nextern unsigned orig_ctor,orig_update,orig_cleanup;\n' + originals)
    (p / 'caller.c').write_text('extern void sub_0158D870(void);\nvoid external_constructor_call(void){sub_0158D870();}\n')
    (p / 'recomp_types.h').write_text('#include <stdint.h>\n#include <stddef.h>\n#include <stdlib.h>\n#include <string.h>\n#define VOID_HIDDEN\ntypedef union { uint64_t q[2]; } xmm_t;\ntypedef struct recomp_ehframe_t recomp_ehframe_t;\n')
    flags = ['cc', '-std=gnu11', '-O2', '-g', '-Wall', '-Wextra', '-Werror',
             '-Wno-unused-function', '-Wno-unused-variable', '-Wno-missing-field-initializers',
             '-I' + tmp, '-I' + str(HOST), '-I' + str(LIVE / 'android/host'),
             '-I' + str(LIVE / 'android/runtime'), '-I' + str(LIVE / 'generated')]
    if os.environ.get('RH19_SANITIZE'):
        flags += ['-fsanitize=address,undefined', '-fno-omit-frame-pointer']
    for wrapped in (0, 1):
        link = ['-Wl,--wrap=sub_' + va for va in ('0158D870', '0158BC90', '0158CD20')] if wrapped else []
        binary = p / ('test-' + str(wrapped))
        subprocess.run([*flags, '-DRH19_LINK_WRAPPED=' + str(wrapped), str(p / 'test.c'),
                        str(p / 'original.c'), str(p / 'caller.c'), *link, '-lm', '-o', str(binary)], check=True)
        wanted = set(os.environ.get('UT3_BOOT_CASES', 'absent,native,token-off,flag,boot-off').split(','))
        if 'absent' in wanted:
            subprocess.run([str(binary)], check=True, timeout=60)
        if 'native' in wanted or 'flag' in wanted:
            phase = os.environ.copy()
            data = p / ('userdata-' + str(wrapped))
            data.mkdir()
            (data / 'rhi-boot').write_bytes(b'1')
            (data / 'rhi-token').write_bytes(b'1')
            phase['UT3_TEST_DATA'] = str(data)
            if 'native' in wanted:
                phase['UT3_RHI_BOOT_PHASE'] = '1'
                subprocess.run([str(binary)], check=True, timeout=60, env=phase)
            if 'flag' in wanted:
                phase = dict(phase)
                phase['UT3_RHI_BOOT_PHASE'] = 'flag'
                subprocess.run([str(binary)], check=True, timeout=60, env=phase)
        if 'token-off' in wanted:
            off = os.environ.copy()
            off_dir = p / ('userdata-token-off-' + str(wrapped))
            off_dir.mkdir()
            (off_dir / 'rhi-boot').write_bytes(b'1')
            off['UT3_TEST_DATA'] = str(off_dir)
            off['UT3_RHI_BOOT_PHASE'] = 'token-off'
            subprocess.run([str(binary)], check=True, timeout=60, env=off)
        if 'boot-off' in wanted:
            boot_off = os.environ.copy()
            boot_dir = p / ('userdata-boot-off-' + str(wrapped))
            boot_dir.mkdir()
            (boot_dir / 'rhi-token').write_bytes(b'1')
            boot_off['UT3_TEST_DATA'] = str(boot_dir)
            boot_off['UT3_RHI_BOOT_PHASE'] = 'boot-off'
            subprocess.run([str(binary)], check=True, timeout=60, env=boot_off)

boot_open = function(device, 'uint32_t d3d_boot_open(')
boot_close = function(device, 'void d3d_boot_close(')
for banned in ('Direct3DCreate9', 'void_com_wrap', 'd3d_swapchain_create', 'CreateDevice', 'd3d_vk_try'):
    assert banned not in boot_open, banned
assert not re.search(r'(?<![\w])gl_init\(', boot_open)
assert boot_open.count('d3d_gl_init(') == 1
assert boot_close.index('d3d_rt_flush(') < boot_close.index('void_com_release(')
assert boot_close.index('void_com_release(') < boot_close.index('d3d_gl_device_destroy(')
assert boot_close.index('d3d_gl_device_destroy(') < boot_close.index('rhi_context_forget(')
assert 'device_destroy(' not in boot_close.replace('d3d_gl_device_destroy(', '')
bb = function(device, 'static void make_backbuffer(')
surf = function((HOST / 'd3d9_resource.c').read_text(), 'd3d_surface *d3d_surface_new(')
assert 'make_backbuffer(' in boot_open and 'd3d_surface_new(' in bb
# make_backbuffer -> d3d_surface_new -> rhi_publish. The token-off arm is
# void_com_wrap. d3d_boot_open runs only from the native update hook.
# rhi_boot_native_on requires rhi-token byte '1', read once next to rhi-boot,
# plus rhi-boot byte '1' and rhi_mode==1. With the token absent the hooks
# forward to __real, so this publish is not reached.
resource = (HOST / 'd3d9_resource.c').read_text()
assert 'rhi_publish' in surf
assert 'void_com_wrap' in function(resource, 'static uint32_t rhi_publish(')
boot_inc = (HOST / 'rhi_boot.inc').read_text()
native_on = function(boot_inc, 'static int rhi_boot_native_on(')
capture = function(boot_inc, 'void rhi_boot_capture(')
assert 'rhi_boot_token' in native_on and 'rhi_boot_file' in native_on and 'rhi_mode == 1' in native_on
resolution = function(boot_inc, 'void __wrap_sub_0158B6B0(void)')
assert 'rhi_boot_native_on()' in resolution and 'sub_0158B6B0()' in resolution and 'g_esp = sp + 12' in resolution
assert 'rhi_boot_resolution(size)' in resolution
fallback = function(boot_inc, 'static void rhi_boot_resolution(')
assert '1280' in fallback and '720' in fallback and 'rhi_boot_display(size)' in fallback
available = function(boot_inc, 'void __wrap_sub_0158C950(void)')
assert 'rhi_boot_native_on()' in available and 'sub_0158C950()' in available and 'sub_01279C50' in available
assert 'g_esp = sp + 12' in available and 'index * 12u' in available
native_targets = (LIVE / 'tools/build_android.py').read_text(encoding='utf-8')
native_block = native_targets.split('UE3_NATIVE_TARGETS = [', 1)[1].split(']', 1)[0]
assert 'sub_0158B6B0' not in native_block and 'sub_0158C950' not in native_block
assert capture.count('rhi-token') == 1 and capture.count('rhi-boot') == 1
assert 'MEM32(0x1DF1340) = 0' in boot_inc and 'MEM32(0x1DF1340) = 1' in boot_inc
ctor = function(boot_inc, 'static void rhi_boot_native_ctor(')
assert 'rhi_boot_viewport_size' not in ctor and 'd3d_boot_open' not in ctor
update = function(boot_inc, 'static void rhi_boot_native_update(')
assert 'd3d_boot_open' in update and 'rhi_boot_viewport_size' in update
assert update.count('rhi_boot_notify_bound(self)') == 2 and 'rhi_boot_notify()' not in update
bound = function(boot_inc, 'static void rhi_boot_notify_bound(')
assert bound.index('rhi_boot_bind(') < bound.index('rhi_boot_notify()')
depth_wrap = function(boot_inc, 'void __wrap_sub_01596A70(void)')
assert 'rhi_boot_native_on()' in depth_wrap and 'sub_01596A70()' in depth_wrap
assert '0xC' not in depth_wrap and '0x0C' not in depth_wrap
assert '0x01DF1368u' in depth_wrap and 'g_esp = sp + 16u' in depth_wrap
assert 'MEM32(self + 0x38)' in depth_wrap
publish = function(device, 'void rhi_boot_depth_publish(')
assert 'rhi_states_invalidate' in publish and 'd3d_rt_dirty' in publish
assert 'sub_01596A70' not in native_block
