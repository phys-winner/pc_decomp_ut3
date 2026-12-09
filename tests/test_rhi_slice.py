"""SLX7 native boot backbuffer publication and token attachment regressions."""
from pathlib import Path
import os, subprocess, tempfile
ROOT=Path(__file__).resolve().parents[1]
HOST=ROOT/'android/host'
# Real resource-token table/texture/surface creation, with only GPU storage mocked.
text=(ROOT/'tests/test_rhi_boot_texture.py').read_text()
ns={'__file__':str(ROOT/'tests/test_rhi_boot_texture.py')}
exec(text[:text.index('\nwith tempfile.TemporaryDirectory')],ns)
source,function,live=ns['source'],ns['function'],ns['live']
# Preserve helpers defined after the original main by replacing only its body.
source=source.replace(function(source,'int main(int argc,char **argv)'), '')
source=source.replace('case 0x015941B0:', 'case 0x0158BBD0:return rhi_target_destroy;\n    case 0x015941B0:')
source=source.replace('typedef struct { void *textures[20], *streams[16], *indices, *decl, *vs, *ps; } d3d_state;',
    'typedef struct { void *textures[20], *streams[16], *indices, *decl, *vs, *ps; uint32_t viewport[4],scissor[4];float viewport_z[2]; } d3d_state;')
source=source.replace('struct d3d_device { void_com_object com; d3d_state st; d3d_stateblock *recording; };',
    'struct d3d_device { void_com_object com; d3d_state st; d3d_stateblock *recording; d3d_surface *rt[4],*ds,*backbuffer;int fbo_dirty; };')
source += r'''
#define DIRTY(...) ((void)0)
enum { RHI_FB_RT, RHI_RENDER_TARGET };
static unsigned rhi_fallback_kind;
static uint64_t rhi_calls[2],rhi_native_calls[2],rhi_mismatches[2];
static int rhi_native_lossy_skip_enabled(void) { return 1; }
static const char *rhi_trace_device_reason(uint32_t rhi) { (void)rhi;return "unbound"; }
#define RHI_TRACE_FALLBACK(reason) rhi_slice_note(__func__,reason,g_ecx,g_esp,ARG(0),ARG(1))
static void rhi_check(int w,const char *s,unsigned i,uint32_t h,uint32_t v) { (void)w;(void)s;(void)i;assert(h==v); }
static void rhi_check_viewport(int w,const d3d_device *d,const uint32_t *vp) { (void)w;(void)d;(void)vp; }
void sub_015970E0(void) { ++slx5_lift; }
static void api_set_viewport(d3d_device *d,const uint32_t *vp) { memcpy(d->st.viewport,vp,16);memcpy(d->st.viewport_z,vp+4,8); }
'''
source += (HOST/'rhi_slice.inc').read_text().replace('#ifdef RHI_SLICE_IMPLEMENTATION','#if 1')
source += '\n' + function((HOST/'d3d9_device.c').read_text(),'static int bind_surface(')
source += '\n' + function((HOST/'d3d9_device.c').read_text(),'static void set_default_viewport(')
source += '\n' + function((HOST/'rhi_native.inc').read_text(),'static void rhi_set_render_target(')
source += r'''
int main(void)
{
    rhi_mode=texture_mode=1;rhi_boot_file=rhi_boot_token=1;
    g_d3d_device=&device;device.com.guest=0;
    rhi_context_register(0x9000,&device);
    rhi_context_binding=(RhiContextBinding){0x9000,0,&device};
    MEM32(0x1BA894C)=0x0158BBD0;MEM32(0x900c)=0;rhi_boot_target_formats();MEM32(0x1D1A0CC)=75;
    d3d_surface *bb=d3d_surface_new(&device,2344,1080,22,1,0,0);
    device.backbuffer=bb;
    uint32_t bb_token=bb->com.guest;
    assert(rhi_token_lookup(bb_token)==bb && !MEM32(0x9010));
    rhi_boot_backbuffer(0x9000,bb);
    uint32_t old=MEM32(0x9010);
    assert(old && MEM32(old+8)==bb_token && MEM32(old+4)==1);
    assert(rhi_surface_find(old)->surface==bb);
    rhi_boot_backbuffer(0x9000,bb);assert(MEM32(0x9010)==old && MEM32(old+4)==1);
    MEM32(0x9020)=0x9100;MEM32(0x9110)=2344;MEM32(0x9114)=1080;MEM32(0x17343d8)=0x3f800000;
    prepare(2,0u,0u);rhi_set_render_target();assert(device.rt[0]==bb && !device.ds);
    assert(device.st.viewport[2]==2344 && device.st.viewport[3]==1080);
    prepare(2,old+12,0u);rhi_set_render_target();assert(device.rt[0]==bb);
    slx5_caller(588,272);uint32_t texture=MEM32(0x90000);
    for(unsigned flags=0;flags<=1;++flags) {
        prepare(7,0x90004u,588u,272u,19u,texture,flags,0u);rhi_target_create2d();
        uint32_t color=MEM32(0x90004);
        prepare(7,0x90008u,588u,272u,11u,0u,1u,0u);rhi_target_create2d();
        uint32_t depth=MEM32(0x90008);
        prepare(2,color,depth);rhi_set_render_target();
        assert(device.rt[0]==rhi_surface_find(color)->surface && device.ds==rhi_surface_find(depth)->surface);
        assert(device.st.viewport[2]==588 && device.st.viewport[3]==272);
        prepare(2,0u,0u);rhi_set_render_target();assert(device.rt[0]==bb && !device.ds);
    }
    /* Keep an external W12 ref over a reset; old wrapper must stay immutable. */
    ++MEM32(old+4);
    d3d_surface *next=d3d_surface_new(&device,1280,720,22,1,0,0);device.backbuffer=next;
    rhi_boot_backbuffer(0x9000,next);
    assert(MEM32(0x9010)!=old && MEM32(old+4)==1 && MEM32(old+8)==bb_token);
    assert(rhi_surface_find(old)->surface==bb);
    rhi_boot_backbuffer(0x9000,NULL);assert(!MEM32(0x9010));
    assert(!slx5_com && !slx5_lift);
    puts("SLX7 real tokens: backbuffer, scene alias/dedicated resolve and depth bind; resize keeps held generation; no COM/lift");
    return 0;
}
'''
if os.environ.get('SLX7_NEGATIVE'):
    targets=(HOST/'rhi_targets.inc').read_text()
    targets=targets.replace(function(targets,'void rhi_boot_backbuffer('),
        'void rhi_boot_backbuffer(uint32_t rhi,d3d_surface *s) { (void)rhi;(void)s; }\n')
    source=source.replace('#include "rhi_targets.inc"',targets)
with tempfile.TemporaryDirectory(prefix='ut3-slx7-') as tmp:
    src,exe=Path(tmp)/'test.c',Path(tmp)/'test';src.write_text(source)
    cmd=[os.environ.get('CC','cc'),'-std=gnu11','-O1','-Wall','-Wextra','-Werror',
         '-Wno-unused-function','-Wno-unused-variable','-Wno-missing-field-initializers',
         '-ffunction-sections','-Wl,--gc-sections','-pthread','-I'+str(HOST),
         '-I'+str(live/'android/texconv'),'-I'+str(live/'reference/dxvk/include/vulkan/include'),
         str(src),str(HOST/'rhi_context.c'),'-lm','-o',str(exe)]
    if os.environ.get('SLX7_SANITIZE'):
        cmd[1:1]=['-fsanitize=address,undefined','-fno-omit-frame-pointer','-fno-pie','-no-pie']
    subprocess.run(cmd,check=True)
    result=subprocess.run([str(exe)],capture_output=True,text=True,timeout=30)
    if os.environ.get('SLX7_NEGATIVE'):
        assert result.returncode and 'old && MEM32(old+8)' in result.stderr, result.stdout+result.stderr
        print('SLX7 missing-publication mutant: expected assertion failure')
    else:
        assert result.returncode==0, result.stdout+result.stderr
        print(result.stdout.strip())
    # Separate actual diagnostic storage/gate and GLES issue path.
    diag=(ROOT/'tests/test_rhi_slice_diag.c').read_text()
    gles=(HOST/'rhi_gles_draw.inc').read_text()
    a=gles.index('enum { RHI_GL_ARRAYS'); b=gles.index('} RhiGlesCall;',a)+len('} RhiGlesCall;')
    issue=gles[a:b]+'\n'+function(gles,'static inline __attribute__((always_inline)) void rhi_gles_issue(')
    src.write_text(diag.replace('/* ISSUE */',issue))
    subprocess.run(cmd,check=True)
    subprocess.run([str(exe)],check=True,timeout=30)
