#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <pthread.h>
#include <GLES3/gl32.h>
static int active;
static unsigned log_count, driver_commands;
static char last_log[1024];
int rhi_boot_native_enabled(void) { return active; }
static void void_log(const char *fmt, ...)
{
    va_list ap;va_start(ap,fmt);vsnprintf(last_log,sizeof last_log,fmt,ap);va_end(ap);++log_count;
}
#define RHI_SLICE_IMPLEMENTATION
#include "rhi_slice.inc"
/* Actual issue routine, with the GL driver boundary recorded. */
#define glDrawArrays(...) (++driver_commands)
#define glDrawArraysInstanced(...) (++driver_commands)
#define glDrawElementsBaseVertex(...) (++driver_commands)
#define glDrawRangeElementsBaseVertex(...) (++driver_commands)
#define glDrawElementsInstancedBaseVertex(...) (++driver_commands)
/* ISSUE */
int main(void)
{
    rhi_slice_note("SetRenderTarget","missing-color-or-depth-only",1,2,3,4);
    rhi_slice_gpu_draw();rhi_slice_log();assert(!log_count && !rhi_slice_gpu_draws());
    active=1;
    for(unsigned i=0;i<5;++i) rhi_slice_note("SetRenderTarget","missing-color-or-depth-only",1,2,3,4);
    assert(log_count==1 && strstr(last_log,"SetRenderTarget reason=missing-color-or-depth-only args=1,2,3,4"));
    rhi_slice_note("DrawIndexedPrimitive","missing-vertex-stream",5,6,7,8);
    assert(log_count==2);
    for(unsigned i=0;i<5;++i) { RhiGlesCall c={.kind=i,.count=3};rhi_gles_issue(&c); }
    assert(driver_commands==5 && rhi_slice_gpu_draws()==5);
    rhi_slice_log();assert(log_count==3 && strstr(last_log,"gpu_draw_commands=5"));
    const char *rt=strstr(last_log,"SetRenderTarget/missing-color-or-depth-only=5");
    const char *draw=strstr(last_log,"DrawIndexedPrimitive/missing-vertex-stream=1");
    assert(rt && draw && rt<draw);
    rhi_slice_log();assert(log_count==4 && !strstr(last_log,"missing-color") && strstr(last_log,"gpu_draw_commands=0"));
    active=0;rhi_slice_gpu_draw();rhi_slice_log();assert(log_count==4 && rhi_slice_gpu_draws()==5);
    puts("SLX7 diagnostics: inactive gate inert, once per reason with args, ranked interval deltas, actual GLES issue count");
    return 0;
}
