"""RH16. Literal guest callers and lifted results are the ABI authority."""
from pathlib import Path
import os, re, subprocess, tempfile
ROOT=Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
HOST=Path(os.environ.get('M16_HOST',ROOT/'android/host'))

def function(s,sig):
 a=s.index(sig);b=s.index('{',a)+1;depth=1
 while depth: depth+=(s[b]=='{')-(s[b]=='}');b+=1
 return s[a:b]+'\n'

source=(ROOT/'tests/test_rhi_viewport.c').read_text()
lifted=(_SL5/'generated/ut3/functions_0693.c').read_text()
more=(_SL5/'generated/ut3/functions_0694.c').read_text()
names=('015961E0','01595D20','015960A0','015962D0','01596460','01595FD0','01595D80','015972D0')
bodies='\n'.join(function(lifted if 'void sub_'+n+'(' in lifted else more,'void sub_'+n+'(') for n in names)
source=source.replace('/* LIFTED */',bodies)
# 0x170 SetVertexShader, 0x1A0 SetIndices, 0x1AC SetPixelShader. No SetVertexDeclaration
# (0x15C) or SetFVF (0x164). Stream frequencies stay.
end=function(lifted,'void sub_01596460(')
assert '0x1A0' in end and '0x1AC' in end and '0x1B0' not in end and '0x15C' not in end and '0x164' not in end
assert 'sub_01590E40' in end and 'sub_01590E20' in end
assert 'ret 0xc' in end

def caller(file,label,slot,hook,setup,saved=False):
 s=(_SL5/('generated/ut3/'+file)).read_text();a=s.index(label+':');b=s.index('RECOMP_ICALL(',a)
 chunk=s[a:b]
 assert re.search(r'MEM32\(\w+ \+ 0x'+slot+r'\)',chunk)
 # These basic blocks have no intervening branch or call. Execute all literal
 # loads and pushes, including the saved ESI above hidden return arguments.
 assert 'goto ' not in chunk and 'RECOMP_CALL' not in chunk
 return 'static void caller_'+hook+'(void) {\n esp=0x100000;ecx=RHI;'+setup+'\n'+chunk+\
  '\nPUSH32(esp,RECOMP_RETADDR);rhi_viewport_'+hook+'();'+\
  ('esi=POP32_VAL(esp);' if saved else '')+'assert(esp==0x100000);}\n'

callers=caller('functions_0000.c','L_00403627','A8','create',
 'ebp=0x13000;MEM32(ebp+8)=0x12000;MEM32(ebp+12)=0x10010;MEM32(ebp+16)=640;MEM32(ebp+20)=360;MEM32(ebp+24)=0;',True)
callers+=caller('functions_0337.c','L_00CFEE82','AC','resize','eax=VIEW+8;ebx=800;ebp=450;edi=0;')
callers+=caller('functions_0116.c','L_006D7E13','94','begin','esi=VIEW+8;')
callers+=caller('functions_0292.c','L_00C13A9D','98','end','esi=VIEW+8;')
callers+=caller('functions_0116.c','L_006D7E69','98','end','edi=VIEW+8;').replace('caller_end(', 'caller_end_no_present(')
callers+=caller('functions_0000.c','L_00403547','9C','backbuffer',
 'ebp=0x13000;MEM32(ebp+8)=0x12004;MEM32(ebp+12)=VIEW+8;',True)
source=source.replace('/* CALLERS */',callers)
gl=(HOST/'d3d9_gl.c').read_text()
source=source.replace('/* PACE */',function(gl,'void d3d_gl_frame_pace('))
source=source.replace('/* LEGACY_PRESENT */',function(gl,'static void d3d_gl_present_legacy(d3d_device *dev)\n')+function(gl,'static void d3d_gl_present_checked(d3d_device *dev)\n'))
source=source.replace('/* INSTALL */',function(gl,'void rhi_viewport_install('))
# Check routing against production startup, not a local fake mode selector.
install=function(gl,'void rhi_viewport_install(')
assert 'if (!mode) return;' in install
for va in names: assert '0x'+va+'u' in install
assert 'mode == 1 ? rhi_present_direct : mode == 2 ? rhi_present_legacy_compare : d3d_gl_present_legacy' in install
assert 'if (!record || presented) void_android_frame_presented();' in gl
assert 'if (eglSwapBuffers(egl_display, egl_surface))' in gl
assert 'EGL_CONTEXT_LOST' in gl and 'ut3_renderer_failed(' in gl
assert 'rhi_present_candidate' not in function(gl,'static void d3d_gl_present_legacy(d3d_device *dev)\n')
assert 'else d3d_gl_present_legacy(dev);' in function(gl,'void d3d_gl_present(d3d_device *dev)\n')
assert '.unbound = rhi_mode == 2 ? rhi_viewport_unbound(d) : 0' in (HOST/'rhi_viewport.inc').read_text()
assert 'loading_scene_open()' in (HOST/'loading.c').read_text()
with tempfile.TemporaryDirectory(prefix='ut3-rh16-') as tmp:
 p=Path(tmp);(p/'test.c').write_text(source)
 flags=['-std=gnu11','-O1','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-Wno-unused-but-set-variable','-Wno-unused-label','-Wno-missing-field-initializers','-ffunction-sections','-Wl,--gc-sections','-I'+str(HOST)]
 if os.environ.get('RH16_SANITIZE'):flags+=['-fsanitize=address,undefined','-fno-omit-frame-pointer']
 subprocess.run(['cc',*flags,str(p/'test.c'),'-lm','-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)

# Actual native Vulkan entry plus actual WSI/submit kernel, driver mocked.
context=(HOST/'rhi_vk_context.inc').read_text()
fixture=(ROOT/'tests/test_rhi_vk_present.c').read_text()
fixture=fixture[:fixture.index('int main(')]
fixture=fixture.replace('/* PRODUCTION_STATE */',context[context.index('enum { VK_FRAME_COUNT'):context.index('static VkDeviceSize vk_align')])
fixture=fixture.replace('/* PRODUCTION_SUBMIT */',context[context.index('static void vk_submit('):context.index('static void *vk_stage(')])
fixture=fixture.replace('/* PRODUCTION_DROP */',context[context.index('static void vk_drop_swapchain('):context.index('static void vk_context_destroy(')])
fixture=fixture.replace('/* PRODUCTION_OPERATIONS */','')
fixture=fixture.replace('typedef struct { uint32_t width, height, format; vk_image *image; } d3d_surface;',
 'typedef struct d3d_surface { uint32_t width,height,format; vk_image *image; void *container; } d3d_surface;\n#include "rhi_commands.h"')
fixture=fixture.replace('static VkResult acquire_result = VK_SUCCESS;', 'static VkResult acquire_result = VK_SUCCESS, present_result = VK_SUCCESS;')
fixture=fixture.replace('++presents; return VK_SUCCESS;', '++presents; return present_result;')
fixture=fixture.replace('static uint64_t void_perf_now_ns(void) { static uint64_t time; return time += 1000; }',
 'static uint64_t fake_now; static uint64_t void_perf_now_ns(void) {return fake_now+=1000;}')
present_source=(HOST/'rhi_vk_present.inc').read_text()
fixture+='''
typedef struct {uint64_t render_busy_ns,frame_wait_ns,frame_waits,sync_ns,syncs,ring_wait_ns,ring_waits;} d3d_rt_stats_t;
static void d3d_rt_stats(d3d_rt_stats_t *s){*s=(d3d_rt_stats_t){0};}
'''+present_source[present_source.index('/* RH16 diagnostic declarations:'):present_source.index('/* RH16 diagnostic declarations end.')]+'''
static unsigned cache_saves;
static uint64_t vk_fence_wait_ns;
static void vk_save_pipeline_cache(void){++cache_saves;}
int rhi_trace_enabled;
static int window_ready=1;
static unsigned notifications, flushes, renderer_notifications;
static int ready_fn(void) {return window_ready;}
static int (*void_android_render_ready)(void)=ready_fn;
void void_android_frame_presented(void) {++notifications;}
static void renderer_fn(void) {++renderer_notifications;}
static void (*ut3_renderer_presented)(void)=renderer_fn;
static void d3d_vk_query_flush(void) {++flushes;}
static void void_perf_frame_end(uint32_t f) {(void)f;}
static void vk_follow_window(void) {}
'''+function(present_source,'static void rhi_vk_present_diagnostics(uint32_t frame)\n')+function(present_source,'int rhi_vk_present_record(')
fixture+='''
int main(void) {
 for(unsigned i=0;i<VK_FRAME_COUNT;++i){vk.frames[i].commands=HANDLE(VkCommandBuffer);vk.frames[i].complete=HANDLE(VkFence);vk.frames[i].acquired=HANDLE(VkSemaphore);}
 caps=(VkSurfaceCapabilitiesKHR){.minImageCount=2,.maxImageCount=4,.currentExtent={128,128},.supportedTransforms=VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,.supportedCompositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,.supportedUsageFlags=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
 vk.surface=HANDLE(VkSurfaceKHR);vk.props.vendorID=0x13b5;vk.props.apiVersion=VK_API_VERSION_1_0;
 assert(vk_make_swapchain(0));assert(last_swapchain.presentMode==VK_PRESENT_MODE_FIFO_KHR);
 vk_image color=image(VK_FORMAT_R8G8B8A8_UNORM,VK_IMAGE_ASPECT_COLOR_BIT);
 d3d_surface surface={.width=128,.height=128,.image=&color};
 RhiPresentRecord a={.backbuffer=&surface,.width=128,.height=128,.frames_ahead=1,.discard_color=1,.frame=1};
 assert(rhi_vk_present_record(&a)&&notifications==1&&renderer_notifications==1&&presents==1);
 assert(vk_direct_candidate==&color);
 window_ready=0;assert(!rhi_vk_present_record(&a)&&notifications==1&&flushes==1);
 window_ready=1;acquire_result=VK_ERROR_OUT_OF_DATE_KHR;
 assert(!rhi_vk_present_record(&a)&&vk.rebuild_swapchain&&notifications==1);
 acquire_result=VK_SUCCESS;vk_drop_swapchain();assert(vk_make_swapchain(1));
 assert(last_swapchain.presentMode==VK_PRESENT_MODE_FIFO_KHR);
 ++a.frame;fake_now+=6000000000ull;
 assert(rhi_vk_present_record(&a)&&notifications==2&&cache_saves==1);
 present_result=VK_SUBOPTIMAL_KHR;assert(rhi_vk_present_record(&a)&&notifications==3);
 present_result=VK_ERROR_SURFACE_LOST_KHR;assert(!rhi_vk_present_record(&a)&&notifications==3&&vk.rebuild_swapchain);
 vk_drop_swapchain();caps.currentExtent.width=256;assert(vk_make_swapchain(1));assert(vk.extent.width==256);
 present_result=VK_ERROR_DEVICE_LOST;
 if(!setjmp(loss_escape)){(void)rhi_vk_present_record(&a);assert(!"device loss hidden");}
 assert(loss_calls==1&&notifications==3);
 vk_drop_swapchain();free(color.attachments);vk_targets_destroy();
 puts("RH16: actual typed Vulkan WSI, FIFO/vsync, acquire/loss/rebuild/resize/resume, single successful notifications and terminal device loss PASS");
}
'''
with tempfile.TemporaryDirectory(prefix='ut3-rh16-vk-') as tmp:
 p=Path(tmp);(p/'test.c').write_text(fixture)
 subprocess.run(['cc',*flags,'-I'+str(_SL5/'reference/dxvk/include/vulkan/include'),str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)

# Execute the production EGL swap and notification fragments with a fake EGL.
fixture='''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <setjmp.h>
#include "rhi_commands.h"
typedef int EGLint;
#define EGL_CONTEXT_LOST 0x300e
static int egl_display,egl_surface,swap_ok=1,error,notifications,renderer,failures;
static jmp_buf loss;
static int eglSwapBuffers(int d,int s){(void)d;(void)s;return swap_ok;}
static int eglGetError(void){return error;}
static void renderer_presented(void){++renderer;}
static void renderer_failed(const char *s,int lost){(void)s;assert(lost);++failures;longjmp(loss,1);}
static void (*ut3_renderer_presented)(void)=renderer_presented;
static void (*ut3_renderer_failed)(const char *,int)=renderer_failed;
static void void_android_frame_presented(void){++notifications;}
'''+function(gl,'static int gl_swap_window(')
notify=re.search(r'if \(!record \|\| presented\) void_android_frame_presented\(\);',gl)[0]
fixture+='static void present(const RhiPresentRecord *record){int presented=gl_swap_window();'+notify+'}\n'
fixture+='''
int main(void){
 RhiPresentRecord a={0};present(&a);assert(notifications==1&&renderer==1);
 swap_ok=0;error=0x300d;present(&a);assert(notifications==1&&renderer==1&&!failures);
 swap_ok=1;present(&a);assert(notifications==2&&renderer==2);
 swap_ok=0;error=EGL_CONTEXT_LOST;if(!setjmp(loss)){present(&a);assert(0);}assert(failures==1&&notifications==2);
 error=0x300d;present(NULL);assert(notifications==3); /* exact legacy callback */
 puts("RH16: production EGL success/lost-window/resume, terminal context loss, legacy callback parity PASS");
}
'''
with tempfile.TemporaryDirectory(prefix='ut3-rh16-egl-') as tmp:
 p=Path(tmp);(p/'test.c').write_text(fixture)
 subprocess.run(['cc',*flags,str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
