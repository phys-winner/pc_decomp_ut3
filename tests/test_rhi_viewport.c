/* RH16: production hooks and queue; original bodies and callers are injected
 * verbatim from generated/ut3, independently of rhi_viewport.inc. */
#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <stdatomic.h>
#include <math.h>
#include "rhi_commands.h"
int rhi_boot_native_enabled(void) { return 0; }
typedef void (*void_fn)(void);
typedef uint64_t RhiHandle;
typedef unsigned RhiRefKind;
static uint8_t memory[0x2000000];
#define GPTR(a) (memory+(uint32_t)(a))
#define MEM32(a) (*(uint32_t *)GPTR(a))
#define MEM8(a) (*(uint8_t *)GPTR(a))
#define PUSH32(s,v) do {(s)-=4;MEM32(s)=(v);}while(0)
static uint32_t pop(uint32_t *s) {uint32_t v=MEM32(*s);*s+=4;return v;}
#define POP32_VAL(s) pop(&(s))
#define RECOMP_RETADDR 0xffu
#define ARG(i) MEM32(g_esp+4+4*(i))
#define D3D_OK 0
#define FS_BASE 0
#define eax g_eax
#define ecx g_ecx
#define edx g_edx
#define esp g_esp
#define ebp g_ebp
#define esi g_esi
#define edi g_edi
#define ebx g_ebx
static uint32_t eax,ecx,edx,esp,ebp,esi,edi,ebx;
enum {FK_NONE,FK_CMP,FK_TEST,FK_ADD,FK_EFLAGS};
#define FK_NARROW(k,n) k
#define CMP_B(a,b) ((uint32_t)(a)<(uint32_t)(b))
#define CMP_EQ(a,b) ((a)==(b))
#define CMP_NE(a,b) ((a)!=(b))
#define CMP_GE(a,b) ((int32_t)(a)>=(int32_t)(b))
#define CMP_LE(a,b) ((int32_t)(a)<=(int32_t)(b))
#define CMP_L(a,b) ((int32_t)(a)<(int32_t)(b))
#define TEST_Z(a,b) (!((a)&(b)))
#define TEST_NZ(a,b) (!!((a)&(b)))
static uint32_t recomp_carry(unsigned k,uint32_t a,uint32_t b,uint32_t cf) {(void)k;(void)a;(void)b;return cf;}
static uint32_t recomp_flags_adc(uint32_t a,uint32_t b,uint32_t c) {return ((uint64_t)a+b+c)>>32;}
static uint32_t recomp_flags_pack(uint32_t v,uint32_t c,uint32_t o,uint32_t a) {return c|(o<<11)|(a<<4)|(v&0x80000000u?128:0)|(!v?64:0);}
#define RECOMP_REGS_LOCALS
#define RECOMP_REGS_OUT() ((void)0)
#define RECOMP_ENTER(va) ((void)0)
#define RECOMP_FLAGS_IN() ((void)0)
#define RECOMP_FLAGS_OUT() ((void)0)
#define RECOMP_BACKEDGE() ((void)0)
#define RECOMP_CALL(fn) do {PUSH32(esp,RECOMP_RETADDR);fn();}while(0)
#define RECOMP_ICALL(va) do {uint32_t target=(va);PUSH32(esp,RECOMP_RETADDR);legacy_icall(target);}while(0)
enum {RHI=0x1000,VIEW=0x2000,BB=0x2100,DEV=0x3000,RHIVT=0x4000,DEVVT=0x5000,ALLOC=0x6000,ALLOCVT=0x7000};
typedef struct {uint32_t guest;} void_com_object;
typedef struct d3d_surface {void_com_object com;uint32_t width,height;void *container;} d3d_surface;
typedef struct {void *textures[20],*streams[16],*indices,*decl,*vs,*ps;uint32_t stream_offset[16],stream_stride[16],viewport[4],scissor[4],ss[20][14],stream_freq[16],fvf;} d3d_state;
typedef struct d3d_device {void_com_object com;d3d_state st;d3d_surface *rt[4],*ds,*backbuffer,*auto_depth;uint32_t pp[14],frame;int in_scene,recording,fbo_dirty;} d3d_device;
static d3d_device device,*g_d3d_device=&device;
static d3d_surface color={{0x8000},640,360,NULL};
typedef struct {void *backend;} RhiQuery;
typedef struct {uint32_t type;} d3d_query;
static d3d_query frame_event={8};
static int rhi_mode=1,rhi_trace_enabled=1,void_d3d_scene_open,d3d_vk_active;
static struct {uint32_t guest;d3d_device *legacy;} rhi_context_binding={RHI,&device};
static uint64_t serial;
static unsigned legacy_calls,fault,adpf,notified,queued,completed,wait_limit,query_waits,query_issues,bootstraps;
static void (*recomp_yield_hook)(void);
void d3d_gl_frame_pace(void);
static void void_log(const char *f,...) {(void)f;}
static void void_fatal(const char *f,...) {fprintf(stderr,"%s\n",f);abort();}
static void rhi_return(uint32_t s,uint32_t n,uint32_t result) {eax=result;esp=s+4+n;}
static RhiHandle rhi_refs_create(RhiRefKind k,uint32_t g,uint32_t r,void *v,uint32_t b) {(void)k;(void)g;(void)r;(void)v;(void)b;return ++serial;}
static RhiHandle rhi_refs_retire(uint32_t g,RhiRefKind k) {(void)g;(void)k;return serial;}
static void rhi_refs_reclaim(RhiHandle h) {(void)h;}
static d3d_device *rhi_device(uint32_t r) {return r==RHI?&device:NULL;}
typedef struct RhiContext RhiContext;
static RhiContext *rhi_context_lookup(uint32_t rhi) {return rhi==RHI?(RhiContext *)1:NULL;}
static void *rhi_context_accept(uint32_t rhi,uint32_t device_guest,uint32_t com_guest,void *legacy,int mode)
{(void)mode;if(rhi!=RHI||legacy!=&device||device_guest!=com_guest||device.recording)return NULL;return legacy;}
typedef struct {uint64_t handle;} RhiSurface;
static RhiSurface surface_identity={1};
static uint32_t window_serial;
uint32_t rhi_present_window_serial(void) {return window_serial;}
static RhiHandle rhi_refs_borrow(uint32_t guest,RhiRefKind kind) {(void)guest;(void)kind;return serial;}
static RhiSurface *rhi_surface_adopt(uint32_t ref,int native) {(void)native;assert(ref==BB+12);return &surface_identity;}
static void *host_or_null(uint32_t g) {assert(g==0x9000);return &frame_event;}
static int bind_surface(d3d_surface **slot,d3d_surface *s) {int changed=*slot!=s;*slot=s;return changed;}
static void set_default_viewport(d3d_device *d,d3d_surface *s) {d->st.viewport[0]=d->st.viewport[1]=0;d->st.viewport[2]=s->width;d->st.viewport[3]=s->height;memcpy(d->st.scissor,d->st.viewport,16);}
static void api_set_sampler_state(d3d_device *d,unsigned s,unsigned t,uint32_t v) {d->st.ss[s][t]=v;}
static void api_set_texture(d3d_device *d,unsigned s,uint32_t v) {assert(!v);d->st.textures[s]=NULL;}
static void api_set_render_target(d3d_device *d,unsigned i,uint32_t s) {assert(!i&&s==color.com.guest);d->rt[0]=&color;set_default_viewport(d,&color);}
static void api_set_depth_surface(d3d_device *d,uint32_t s) {assert(!s);d->ds=NULL;}
static void api_set_stream_source(d3d_device *d,unsigned i,uint32_t b,uint32_t o,uint32_t s) {assert(!b);d->st.streams[i]=NULL;d->st.stream_offset[i]=o;d->st.stream_stride[i]=s;}
static void api_set_vertex_declaration(d3d_device *d,uint32_t v) {assert(!v);d->st.decl=NULL;d->st.fvf=0;}
static void api_set_vertex_shader(d3d_device *d,uint32_t v) {assert(!v);d->st.vs=NULL;}
static void api_set_pixel_shader(d3d_device *d,uint32_t v) {assert(!v);d->st.ps=NULL;}
static uint32_t api_set_indices(d3d_device *d,uint32_t v) {assert(!v);d->st.indices=NULL;return 0;}
static void api_set_viewport(d3d_device *d,const uint32_t *v) {memcpy(d->st.viewport,v,16);}
static void d3d_rhi_present(void) {}
static void void_postfx_present(uint32_t g) {assert(g==DEV);}
static void ut3_adpf_work_end(void) {++adpf;}
static void rhi_buffer_collect(void) {}
static int rhi_query_available(RhiQuery *q) {(void)q;return 0;}
static uint32_t rhi_query_wait_data(uint32_t r,RhiQuery *q,uint32_t out,uint32_t n,uint32_t wait) {assert(r==RHI&&q->backend==&frame_event&&n==4&&wait);MEM32(out)=1;++query_waits;return 1;}
static uint32_t rhi_query_issue(RhiQuery *q,uint32_t flags) {assert(q->backend==&frame_event&&flags==1);++query_issues;return 0;}
/* Guest helpers used by the unmodified lifted bodies. */
static void legacy_icall(uint32_t);
static void sub_004050E0(void) {MEM32(ecx)=0;MEM32(ecx+4)=0;eax=ecx;esp+=8;}
static void sub_00405190(void) {esp+=4;}
static void sub_00B55380(void) {assert(!"guest assertion");}
static void sub_00E47600(void) {esp+=4;}
static void sub_00C11FE0(void) {eax=1;esp+=4;}
static void sub_004055A0(void) {assert(0);}
static void sub_0158BC90(void) {++bootstraps;esp+=4;}
static void sub_01596150(void) {uint32_t g=ecx;MEM32(g)=0x1bac798;MEM32(g+4)=0;for(unsigned i=0;i<5;++i)MEM32(g+8+4*i)=ARG(i);eax=g;esp+=24;}
static void sub_01595F30(void) {assert(MEM32(ecx+4)==0);++bootstraps;esp+=4;}
static void sub_00CFD650(void) {assert(ARG(0)==1);esp+=4;}
static void sub_0158E340(void) {assert(ARG(0)==0);esp+=4;}
static void sub_01590E40(void) {++query_waits;esp+=4;}
static void sub_01590E20(void) {++query_issues;esp+=4;}
static uint32_t void_call_guest(uint32_t va,int n,const uint32_t *args,int pops) {
 uint32_t save=esp;for(int i=n;i>0;--i)PUSH32(esp,args[i-1]);PUSH32(esp,RECOMP_RETADDR);
 switch(va) {case 0x004050E0:sub_004050E0();break;case 0x00405190:sub_00405190();break;
 case 0x00E47600:sub_00E47600();break;case 0x00CFD650:sub_00CFD650();break;
 default:assert(va==0xbeef);MEM32(ARG(0))=100;esp+=8;break;}
 assert(esp==save-(pops?0:4*n));esp=save;return eax;
}
static uint32_t void_call_guest_this(uint32_t va,uint32_t self,int n,const uint32_t *args) {ecx=self;return void_call_guest(va,n,args,1);}
/* LIFTED */
#include "rhi_viewport.inc"

/* Real ordered queue/limiter producers and counters, deterministic clock. */
typedef struct {uint64_t frame_waits;} d3d_rt_stats_t;
typedef struct {uint32_t frame;uint64_t game_cpu_ns,query_sleep_ns;d3d_rt_stats_t stats;} present_args;
static _Thread_local const RhiPresentRecord *rhi_present_candidate;
static void rhi_present_observe_legacy(d3d_device *,const present_args *,uint32_t);
static d3d_rt_stats_t rt_stats;
static int rhi_present_active=1;
static uint64_t frame_deadline_ns,frame_period_ns,now_ns;
static float frame_limit=60;
static int window_mode=1;
static _Atomic int surface_live=1,pace_restart;
static unsigned sleeps;
static int void_android_render_ready(void) {return atomic_load(&surface_live);}
static uint64_t void_perf_now_ns(void) {return now_ns;}
static void void_blocking_begin(void) {}
static void void_blocking_end(void) {}
static int fake_sleep(clockid_t c,int flags,const struct timespec *d,struct timespec *r) {(void)c;(void)r;assert(flags==TIMER_ABSTIME);now_ns=(uint64_t)d->tv_sec*1000000000ull+d->tv_nsec;++sleeps;return 0;}
#define clock_nanosleep fake_sleep
/* PACE */
#undef clock_nanosleep
static uint64_t present_game_cpu_ns,present_query_sleep_ns;
static d3d_rt_stats_t present_game_stats;
static unsigned char queue_data[4096];
static void (*queue_run)(void *);
static void d3d_rt_mirror_frame(uint32_t f) {(void)f;}
static void d3d_rt_frame_done(void) {++completed;}
static uint64_t d3d_query_sleep_ns(void) {return 0;}
static void d3d_rt_stats(d3d_rt_stats_t *s) {*s=rt_stats;}
static void d3d_rt_sync_state(d3d_device *d) {assert(d==&device);}
static void d3d_rt_frame_queued(void) {++queued;}
static void d3d_rt_call(void (*fn)(void *),const void *data,uint32_t n) {assert(n<sizeof queue_data);memcpy(queue_data,data,n);queue_run=fn;}
static void d3d_rt_flush(void) {}
static void d3d_rt_frame_wait(int n) {wait_limit=(unsigned)n;++rt_stats.frame_waits;}
static int gl_present_kernel(d3d_device *d,const RhiPresentRecord *a) {assert(d==&device&&a->backbuffer==&color);if(!atomic_load(&surface_live))return 0;++notified;return 1;}
int rhi_vk_present_record(const RhiPresentRecord *a) {return gl_present_kernel(&device,a);}
static void run_present(void *data) {(void)data;++completed;}
static void d3d_query_log(uint32_t n) {(void)n;}
/* LEGACY_PRESENT */
#define RDEV (&device)
#define RHI_VIEWPORT_BACKEND
#include "rhi_viewport.inc"
#undef RHI_VIEWPORT_BACKEND
static void (*rhi_present_route)(d3d_device *)=d3d_gl_present_legacy;
static unsigned registrations;
static void void_dispatch_add(uint32_t va,void_fn fn) {assert(va&&fn);++registrations;}
/* INSTALL */
static void drain(void) {assert(queue_run);queue_run(queue_data);queue_run=NULL;}
static void legacy_icall(uint32_t va) {
 uint32_t s=esp; ++legacy_calls;
 if(va==0x10000+0x174) {++MEM32(ARG(0)-4);esp+=8;return;}
 if(va==0x10000+0x190) {++MEM32(ARG(0)-8);esp+=8;return;}
 if(va==0x20004) {assert(ARG(0)==28&&ARG(1)==8);eax=VIEW;esp+=12;return;}
 if(va==0x2000c) {assert(ARG(0)==VIEW);esp+=8;return;}
 if(va==0x10000+0xfc) {
  device.rt[0]=&color;device.ds=NULL;
  for(unsigned i=0;i<16;++i)device.st.textures[i]=NULL;
  set_default_viewport(&device,&color);device.st.viewport[2]=MEM32(VIEW+16);device.st.viewport[3]=MEM32(VIEW+20);
  esp+=12;return;
 }
 if(!(va>=0x30000&&va<0x30200)){fprintf(stderr,"unexpected legacy target %x\n",va);abort();}
 switch(va-0x30000) {
 case 0xa4: device.in_scene=void_d3d_scene_open=1;esp+=8;break;
 case 0xa8: device.in_scene=void_d3d_scene_open=0;esp+=8;break;
 case 0x114:device.st.ss[ARG(1)][ARG(2)]=ARG(3);esp+=20;break;
 case 0x94:device.rt[0]=&color;set_default_viewport(&device,&color);esp+=16;break;
 case 0x9c:device.ds=NULL;esp+=12;break;
 case 0x104:device.st.textures[ARG(1)]=NULL;esp+=16;break;
 case 0x170:device.st.vs=NULL;esp+=12;break; /* SetVertexShader */
 case 0x190:device.st.streams[ARG(1)]=NULL;device.st.stream_offset[ARG(1)]=ARG(3);device.st.stream_stride[ARG(1)]=ARG(4);esp+=24;break;
 case 0x1a0:device.st.indices=NULL;esp+=12;break; /* SetIndices */
 case 0x1ac:device.st.ps=NULL;esp+=12;break; /* SetPixelShader */
 case 0x44:d3d_gl_present_checked(&device);++device.frame;esp+=24;
  if(fault==1)device.pp[13]^=1;
  if(fault==2)device.st.textures[0]=(void *)1;
  if(fault==3)device.in_scene=1;
  if(fault==4)MEM32(VIEW+16)^=1;
  break;
 case 0x10:eax=1024u<<20;esp+=8;return;
 default:fprintf(stderr,"bad COM slot %x\n",va-0x30000);abort();
 }
 eax=0;
 assert(esp>s);
}
/* CALLERS */
static void init(void) {
 memset(memory,0,sizeof memory);memset(&device,0,sizeof device);
 MEM32(RHI)=RHIVT;MEM32(RHI+12)=DEV;MEM32(RHI+16)=BB;
 MEM32(0x1deb3e8)=RHI;
 MEM32(DEV)=DEVVT;MEM32(BB+4)=1;MEM32(BB+8)=color.com.guest;
 MEM32(0x1dac458)=ALLOC;MEM32(ALLOC)=ALLOCVT;
 for(unsigned i=0;i<0x200;i+=4){MEM32(RHIVT+i)=0x10000+i;MEM32(DEVVT+i)=0x30000+i;}
 MEM32(ALLOCVT+4)=0x20004;MEM32(ALLOCVT+12)=0x2000c;
 MEM32(0x17343d8)=0x3f800000;MEM32(0x1729120)=0xbeef;
 device.com.guest=DEV;device.backbuffer=&color;device.pp[13]=0x80000000u;device.pp[6]=1;
 esp=0x100000;MEM32(esp)=RECOMP_RETADDR;ecx=RHI;
}
static void seed(void) {
 for(unsigned i=0;i<16;++i){device.st.textures[i]=(void *)1;device.st.streams[i]=(void *)1;device.st.stream_offset[i]=3;device.st.stream_stride[i]=16;device.st.stream_freq[i]=9;}
 device.st.indices=(void *)7;device.st.decl=device.st.vs=device.st.ps=(void *)1;
 device.st.fvf=7;
}
static void m16_regressions(void) {
 init();caller_create();RhiViewport *v=rhi_viewport_find(VIEW);
 const char *test=getenv("M16_CASE");assert(test);
 if(!strcmp(test,"generation")) {
  uint64_t gen=v->generation;d3d_surface replacement=color;device.backbuffer=&replacement;
  MEM32(BB+8)=0x8100;++surface_identity.handle;
  rhi_viewport_adopt(VIEW,RHI);assert(v->generation>gen);
  gen=v->generation;++surface_identity.handle;rhi_viewport_adopt(VIEW,RHI);assert(v->generation>gen);
  gen=v->generation;++window_serial;RhiPresentRecord direct;
  assert(rhi_viewport_describe_present(&device,&direct)&&direct.generation>gen);
  gen=v->generation;caller_resize();assert(v->generation>gen);
  gen=v->generation;MEM32(RHI+0x24)=1;ecx=RHI;esp=0x100000;rhi_viewport_tick();assert(v->generation>gen);
  device.backbuffer=&color;
 } else if(!strcmp(test,"logical")) {
  rhi_mode=2;color.width=1280;color.height=720;
  rhi_present_route=rhi_present_legacy_compare;caller_begin();caller_end();
  assert(!rhi_present_counts[RHI_PRESENT_MISMATCH]);
 } else if(!strcmp(test,"identity")) {
  rhi_mode=2;caller_begin();caller_end();
  RhiPresentRecord a=rhi_viewport_record(v,&device);present_args timing={.frame=device.frame};
  for(int field=0;field<2;++field){
   RhiPresentRecord bad=a;if(field)++bad.generation;else ++bad.viewport;
   uint64_t before=rhi_present_counts[RHI_PRESENT_MISMATCH];
   rhi_present_compare_begin(&bad);rhi_present_observe_legacy(&device,&timing,1);
   assert(rhi_present_compare_end()&&rhi_present_counts[RHI_PRESENT_MISMATCH]>before);
  }
 } else assert(0);
 puts("M16 viewport regression PASS");
}
int main(void) {
 if(getenv("M16_CASE")){m16_regressions();return 0;}
 rhi_viewport_install(0);assert(!registrations&&!rhi_present_active&&rhi_present_route==d3d_gl_present_legacy);
 rhi_viewport_install(1);assert(registrations==8&&rhi_present_active&&rhi_present_route==rhi_present_direct);
 registrations=0;rhi_viewport_install(2);assert(registrations==8&&rhi_present_route==rhi_present_legacy_compare);
 init(); caller_create();assert(MEM32(0x12000)==VIEW+8&&MEM32(VIEW+4)==1);
 RhiViewport *v=rhi_viewport_find(VIEW);assert(v&&v->width==640&&v->height==360);
 uint64_t generation=v->generation,identity=v->identity;
 caller_resize();assert(v->width==800&&v->height==450&&v->generation>generation);color.width=800;color.height=450;
 caller_backbuffer();assert(MEM32(0x12004)==BB+12&&MEM32(BB+4)==2);
 seed();caller_begin();assert(device.in_scene&&MEM32(RHI+32)==VIEW&&MEM32(VIEW+4)==2);
 assert(device.st.viewport[2]==800&&device.st.viewport[3]==450);
 MEM32(RHI+0x54)=0x9000;caller_end();assert(!rhi_viewport_scene_open()&&rhi_viewport_unbound(&device));
 assert(!device.st.indices&&device.st.decl==(void *)1&&device.st.fvf==7&&device.st.stream_freq[0]==9&&MEM32(VIEW+4)==1);
 assert(queued==1&&wait_limit==1&&device.frame==1&&adpf==1&&query_waits&&query_issues);
 memset(&device.st,0,sizeof device.st);drain();assert(completed==1&&notified==1);
 assert(rhi_present_counts[RHI_PRESENT_PRESENTS]==1&&rhi_present_counts[RHI_PRESENT_AHEAD]==1);
 caller_begin();caller_end_no_present();assert(queued==1&&device.frame==1&&!queue_run);
 MEM32(0x1deb44c)=2;caller_begin();caller_end();assert(MEM32(0x1deb44c)==1&&queued==1);
 caller_begin();caller_end();assert(!MEM32(0x1deb44c)&&MEM32(0x1df2394)==1&&queued==1);
 MEM32(0x1d18f60)=1;MEM32(0x1d18f64)=10;caller_begin();caller_end_no_present();
 assert(!MEM32(0x1d18f60)&&MEM32(0x1d18f68)==90&&queued==1);
 rhi_present_counts[RHI_PRESENT_SKIPPED]=0;
 rhi_present_direct(&device);drain();assert(notified==2); /* loading present */
 atomic_store(&surface_live,0);rhi_present_direct(&device);drain();assert(notified==2&&rhi_present_counts[RHI_PRESENT_SKIPPED]==1);
 now_ns=1000000000;d3d_gl_frame_pace();assert(!frame_deadline_ns);
 atomic_store(&surface_live,1);atomic_store(&pace_restart,1);d3d_gl_frame_pace();assert(sleeps==0);
 d3d_gl_frame_pace();assert(sleeps==1&&now_ns>1000000000);
 frame_limit=120;d3d_gl_frame_pace();assert(frame_period_ns==8333333);
 now_ns+=1000000000;d3d_gl_frame_pace();assert(frame_deadline_ns==now_ns+frame_period_ns);
 frame_limit=0;d3d_gl_frame_pace();assert(!frame_deadline_ns);frame_limit=60;
 rhi_present_direct(&device);drain();assert(notified==3); /* resumed surface */
 MEM32(RHI+0x54)=0;rhi_mode=2;
 unsigned originals=legacy_calls;caller_begin();caller_end();assert(legacy_calls>originals);
 assert(!rhi_present_counts[RHI_PRESENT_MISMATCH]);
 uint64_t comparisons=rhi_present_counts[RHI_PRESENT_COMPARE];rhi_present_route(&device);
 assert(rhi_present_counts[RHI_PRESENT_COMPARE]==comparisons+2&&!rhi_present_counts[RHI_PRESENT_MISMATCH]);
 for(fault=1;fault<=4;++fault) {
  caller_begin();uint64_t before=rhi_present_counts[RHI_PRESENT_MISMATCH];caller_end();
  assert(rhi_present_counts[RHI_PRESENT_MISMATCH]>before);device.in_scene=void_d3d_scene_open=0;
 }
 fault=0;
 RhiPresentRecord a=rhi_viewport_record(v,&device),b=a;
 rhi_present_compare_begin(&a);assert(!rhi_present_compare_end());
 present_args timing={.frame=device.frame};uint64_t mismatches=rhi_present_counts[RHI_PRESENT_MISMATCH];
 rhi_present_compare_begin(&a);rhi_present_observe_legacy(&device,&timing,2);
 assert(rhi_present_compare_end()&&rhi_present_counts[RHI_PRESENT_MISMATCH]==mismatches+1);
 for(unsigned i=0;i<sizeof a;++i) {b=a;((uint8_t *)&b)[i]^=1; /* skip padding */
  if(i<16||(i>=offsetof(RhiPresentRecord,width)&&i<offsetof(RhiPresentRecord,unbound)+4)){uint64_t n=rhi_present_counts[RHI_PRESENT_MISMATCH];rhi_present_compare(rhi_present_equal(&a,&b));assert(rhi_present_counts[RHI_PRESENT_MISMATCH]==n+1);}}
 uint64_t n=rhi_present_counts[RHI_PRESENT_PRESENTS];rhi_trace_enabled=0;rhi_present_event(RHI_PRESENT_PRESENTS,1);assert(rhi_present_counts[RHI_PRESENT_PRESENTS]==n);
 rhi_viewport_install(0);mismatches=rhi_present_counts[RHI_PRESENT_COMPARE];rhi_present_route(&device);
 assert(rhi_present_counts[RHI_PRESENT_COMPARE]==mismatches);
 rhi_mode=1;MEM32(VIEW+4)=0;esp=0x100000;MEM32(esp+4)=0;ecx=VIEW;rhi_viewport_destroy();assert(!rhi_viewport_find(VIEW));
 MEM32(VIEW+8)=RHI;MEM32(VIEW+16)=123;MEM32(VIEW+20)=456;v=rhi_viewport_adopt(VIEW,RHI);assert(v->identity!=identity);
 MEM32(VIEW+4)=0;esp=0x100000;MEM32(esp+4)=0;ecx=VIEW;rhi_viewport_destroy();
 puts("RH16: generated callers/originals, lifecycle, retain/unbind, typed delayed queue, loading/loss/resume, limiter, mode2 mutations PASS");
}
