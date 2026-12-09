#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdatomic.h>
#include "rhi_commands.h"
typedef void (*void_fn)(void);
static uint8_t memory[0x2000000];
#define GPTR(a) (memory+(uint32_t)(a))
#define MEM32(a) (*(uint32_t *)GPTR(a))
#define PUSH32(s,v) do {(s)-=4;MEM32(s)=(v);}while(0)
static uint32_t pop(uint32_t *s){uint32_t v=MEM32(*s);*s+=4;return v;}
#define POP32_VAL(s) pop(&(s))
#define RECOMP_RETADDR 0xffu
#define ARG(i) MEM32(g_esp+4+4*(i))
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
enum{FK_NONE,FK_CMP,FK_TEST,FK_ADD,FK_EFLAGS};
#define CMP_B(a,b) ((uint32_t)(a)<(uint32_t)(b))
#define CMP_NE(a,b) ((a)!=(b))
#define CMP_BE(a,b) ((uint32_t)(a)<=(uint32_t)(b))
#define TEST_NZ(a,b) (!!((a)&(b)))
#define TEST_Z(a,b) (!((a)&(b)))
static uint32_t recomp_flags_pack(uint32_t v,uint32_t c,uint32_t o,uint32_t a){return c|(o<<11)|(a<<4)|(v&0x80000000u?128:0)|(!v?64:0);}
#define RECOMP_REGS_LOCALS
#define RECOMP_REGS_OUT() ((void)0)
#define RECOMP_ENTER(va) ((void)0)
#define RECOMP_FLAGS_IN() ((void)0)
#define RECOMP_FLAGS_OUT() ((void)0)
#define RECOMP_BACKEDGE() ((void)0)
#define RECOMP_CALL(fn) do {PUSH32(esp,RECOMP_RETADDR);fn();}while(0)
#define RECOMP_ICALL(va) do {uint32_t target=(va);PUSH32(esp,RECOMP_RETADDR);icall(target);}while(0)
#define D3DLOCK_DISCARD 0x2000u
static int rhi_mode=1,rhi_trace_enabled=1,updates=1,fault,foreign,cold;
static unsigned bad_resolves;
static unsigned locked,unlocked,legacy_planes;
static int void_vm_readable(uint32_t p,uint32_t n){return p&&p<sizeof memory&&n<=sizeof memory-p;}
static void void_fatal(const char *s){fprintf(stderr,"%s\n",s);abort();}
typedef struct {unsigned bits,block_bytes,depth;} d3d_format;
typedef struct d3d_surface {uint32_t width,height,pitch,lock_mem,lock_flags;int locked,lock_whole;} d3d_surface;
typedef struct d3d_texture {uint32_t rtype,width,height,levels;int faces;const d3d_format *fmt;d3d_surface **surfaces;void *native;int cache_active;} d3d_texture;
typedef struct {unsigned unused;} d3d_device;
static d3d_device device;
static d3d_format format={8,0,0};
static d3d_texture textures[4];static d3d_surface surfaces[4],*views[4];
enum{RHI=0x1000,VT=0x2000,SELF=0x3000,REF=0x5000,DESC=0x6000,SRC=0x8000,DEST=0x10000,STACK=0x100000};
static unsigned index_of_ref(uint32_t ref){assert(ref>=REF&&ref<REF+64);return (ref-REF)/16;}
d3d_texture *rhi_texture_resolve(uint32_t ref){if(cold)++bad_resolves;assert(ref>=REF&&ref<REF+64);return &textures[index_of_ref(ref)];}
RhiTexture *rhi_texture_find(uint32_t ref){return !cold&&ref>=REF&&ref<REF+64?(RhiTexture *)&textures[index_of_ref(ref)]:NULL;}
static d3d_device *rhi_device(uint32_t rhi){return rhi==RHI&&!foreign?&device:NULL;}
static uint32_t d3d_format_pitch(const d3d_format *f,uint32_t w){(void)f;return (w+7)&~7u;}
static struct{uint32_t width,height,pitch;uint8_t data[256];} queue[8];
static unsigned queued;
uint32_t rhi_texture_lock(d3d_texture *t,uint32_t face,uint32_t level,uint32_t out,uint32_t rect,uint32_t flags){
 assert(!face&&!level&&!rect);unsigned i=(unsigned)(t-textures);d3d_surface *s=&surfaces[i];
 assert(!s->locked);s->locked=s->lock_whole=1;s->lock_flags=flags;s->lock_mem=DEST+i*256;
 s->pitch=d3d_format_pitch(t->fmt,t->width);s->width=t->width;s->height=t->height;
 memset(GPTR(s->lock_mem),0xa5,s->pitch*s->height);MEM32(out)=s->pitch;MEM32(out+4)=s->lock_mem;++locked;return 0;
}
extern int rhi_ui_upload_observing;
uint32_t rhi_texture_unlock(d3d_texture *t,uint32_t face,uint32_t level){
 assert(!face&&!level);d3d_surface *s=t->surfaces[0];assert(s->locked&&queued<8);
 queue[queued].width=s->width;queue[queued].height=s->height;queue[queued].pitch=s->pitch;
 memcpy(queue[queued++].data,GPTR(s->lock_mem),s->pitch*s->height);
 if(rhi_ui_upload_observing && fault!=11){
  RhiTextureUpload a={t,0,0,0,0,s->width,s->height,s->pitch};
  if(fault==10)queue[queued-1].data[0]^=1;
  rhi_ui_observe_upload(&a,queue[queued-1].data,(uint32_t)sizeof a+s->pitch*s->height);
 }
 s->locked=0;s->lock_mem=0;++unlocked;return 0;
}
static void rhi_texture_ref(int delta,void_fn original){
 (void)original;uint32_t ref=ARG(0);assert(delta==-1);--MEM32(ref-8);eax=ref;esp+=8;
}
static void sub_0158D570(void){}
static void icall(uint32_t);
static void sub_00B55380(void){assert(!"guest assertion");}
static void sub_012890DE(void){memcpy(GPTR(ARG(0)),GPTR(ARG(1)),ARG(2));eax=ARG(0);esp+=4;}
void sub_00E0B360(void);void __wrap_sub_00E0B360(void);
int rhi_token_active(void) { return 0; }
void *rhi_token_lookup(uint32_t guest) { (void)guest; return NULL; }
static void_fn (*ui_dispatch_hook)(uint32_t);
void_fn void_dispatch_find(uint32_t va) { return ui_dispatch_hook ? ui_dispatch_hook(va) : NULL; }
/* NATIVE */
static void legacy_plane(void){++legacy_planes;sub_00E0B360();}
static void legacy_unlock(void){
 d3d_texture *t=rhi_texture_resolve(ARG(0));eax=rhi_texture_unlock(t,ARG(1),ARG(2));esp+=16;
}
static void icall(uint32_t va){
 switch(va){
 case 0x48:{uint32_t ref=ARG(0),out=ARG(3);assert(ARG(1)==0&&ARG(2)==1&&ARG(4)==0);
  uint32_t tmp=esp-8;rhi_texture_lock(rhi_texture_resolve(ref),0,0,tmp,0,0x800u|(MEM32(ref)&2?D3DLOCK_DISCARD:0));
  MEM32(out)=MEM32(tmp);eax=MEM32(tmp+4);esp+=24;break;}
 case 0x4c:{
  d3d_surface *s=&surfaces[index_of_ref(ARG(0))];
  if(fault==1)memory[s->lock_mem]^=1;
  if(fault==2)++s->pitch;
  if(fault==3)s->lock_flags^=D3DLOCK_DISCARD;
  if(fault==4)++s->width;
  if(fault==9)rhi_ui_qa.want.hash^=1;
  if(rhi_mode==2&&fault!=5)rhi_ui_unlock();else legacy_unlock();
  if(fault==6)++rhi_ui_qa.observed;
  break;}
 case 0x188:++MEM32(ARG(0)-8);esp+=8;break;
 case 0x1d4:{uint32_t ref=ARG(0);--MEM32(ref-8);eax=ref;esp+=8;if(fault==7)++MEM32(ref-8);if(fault==8)++eax;break;}
 case 0x777:eax=updates;esp+=12;break;
 default:fprintf(stderr,"unknown %x\n",va);abort();
 }
}
/* LIFTED */
static void setup(unsigned alpha){
 memset(memory,0,sizeof memory);memset(surfaces,0,sizeof surfaces);queued=locked=unlocked=legacy_planes=0;
 MEM32(0x1DEB3E8)=RHI;MEM32(RHI)=VT;MEM32(VT+0x48)=0x48;MEM32(VT+0x4c)=0x4c;
 MEM32(VT+0x188)=0x188;MEM32(VT+0x1d4)=0x1d4;MEM32(0x1729AD8)=0x777;
 for(unsigned i=0;i<4;++i){
  unsigned w=(i==1||i==2)?4:7,h=(i==1||i==2)?3:5;
  views[i]=surfaces+i;textures[i]=(d3d_texture){3,w,h,1,1,&format,views+i,NULL,0};
  MEM32(REF+i*16-8)=1;MEM32(REF+i*16)=i&1?2:0;
  MEM32(SELF+0xec+i*4)=i==3&&!alpha?0:REF+i*16;
  MEM32(SELF+0x14+i*12)=SRC+i*256;
  MEM32(SELF+0x18+i*12)=0xdeadbeef; /* descriptor pitch is not the producer's EBX ABI */
  for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)memory[SRC+i*256+y*w+x]=(uint8_t)(i*50+y*9+x);
 }
 MEM32(SELF+0x78)=7;MEM32(SELF+0x7c)=5;MEM32(SELF+0x80)=4;MEM32(SELF+0x84)=3;MEM32(SELF+0x88)=0;
 esp=STACK;MEM32(esp)=RECOMP_RETADDR;MEM32(esp+4)=SELF;MEM32(esp+8)=0x7000;
 ebx=0xb0;esi=0xc0;edi=0xd0;ebp=0xe0;ecx=0x1234;
}
static void frame(unsigned alpha){
 setup(alpha);rhi_ui_movie_tick(1);sub_00E0B480();rhi_ui_movie_tick(0);
 assert(esp==STACK+4&&ebx==0xb0&&esi==0xc0&&edi==0xd0&&ebp==0xe0);
 unsigned n=updates?(alpha?4:3):0;assert(queued==n&&locked==n&&unlocked==n);
 for(unsigned i=0;i<4;++i)assert(MEM32(REF+i*16-8)==1);
 /* The real uploader owns bytes before Bink is allowed to reuse planes. */
 memset(GPTR(SRC),0,1024);
 for(unsigned i=0;i<n;++i){
  for(unsigned y=0;y<queue[i].height;++y)for(unsigned x=0;x<queue[i].pitch;++x)
   assert(queue[i].data[y*queue[i].pitch+x]==(x<queue[i].width?(uint8_t)(i*50+y*9+x):0xa5));
 }

}
static void m16_regressions(void){
 const char *test=getenv("M16_CASE");assert(test);rhi_ui_configure(legacy_plane,legacy_unlock);
 if(!strcmp(test,"cold")){
  setup(1);MEM32(REF-8)=2;cold=1;RhiUIPlaneRecord record;uint32_t source;
  assert(!rhi_ui_describe(REF,SELF+0x14,7,5,&record,&source)&&!bad_resolves);
  cold=0;rhi_mode=2;setup(0);rhi_ui_qa.armed=1;rhi_ui_qa.ref=REF;
  MEM32(esp+4)=1;rhi_ui_original_unlock=sub_0158D570;rhi_ui_unlock();
  assert(!rhi_ui_qa.equal);
 }else if(!strcmp(test,"copy")){
  rhi_mode=2;updates=1;setup(0);sub_00E0B480();
  assert(atomic_load(&rhi_ui_counts[RHI_UI_MISMATCH])==3);
 }else if(!strcmp(test,"enqueue")){
  rhi_mode=2;updates=1;for(fault=10;fault<=11;++fault){
   setup(0);uint64_t before=atomic_load(&rhi_ui_counts[RHI_UI_MISMATCH]);sub_00E0B480();
   assert(atomic_load(&rhi_ui_counts[RHI_UI_MISMATCH])==before+3);
  }
 }else if(!strcmp(test,"counters")){
  rhi_trace_enabled=0;rhi_mode=1;setup(0);frame(0);
  assert(!rhi_ui_qa.tick_depth&&!rhi_ui_qa.tick_uploads);
  rhi_ui_movie_tick(1);assert(!rhi_ui_qa.tick_depth);
 }else assert(0);
 puts("M16 movie regression PASS");
}
int main(void){
 if(getenv("M16_CASE")){m16_regressions();return 0;}
 rhi_ui_configure(legacy_plane,legacy_unlock);
 for(int mode=0;mode<=2;++mode){rhi_mode=mode;updates=1;fault=0;frame(0);frame(1);updates=0;frame(1);}
 uint64_t n[RHI_UI_COUNTERS];rhi_ui_counters(n);assert(n[RHI_UI_COMPARE]==7&&!n[RHI_UI_MISMATCH]);
 for(fault=1;fault<=9;++fault){
  rhi_mode=2;updates=1;setup(0);rhi_ui_movie_tick(1);sub_00E0B480();rhi_ui_movie_tick(0);
 }
 rhi_ui_counters(n);assert(n[RHI_UI_MISMATCH]==27);
 fault=0;setup(1);
 RhiUIPlaneRecord candidate;uint32_t source;
 assert(!rhi_ui_describe(REF,SELF+0x14,0,5,&candidate,&source));
 assert(!rhi_ui_describe(REF,SELF+0x14,7,0,&candidate,&source));
 MEM32(REF-8)=2;
 assert(!rhi_ui_describe(REF,SELF+0x14,7,4,&candidate,&source));
 MEM32(SELF+0x14)=UINT32_MAX-8;
 assert(!rhi_ui_describe(REF,SELF+0x14,7,5,&candidate,&source));
 fault=0;foreign=1;rhi_mode=1;frame(1);rhi_ui_counters(n);assert(n[RHI_UI_FALLBACK]==4);foreign=0;
 rhi_trace_enabled=0;rhi_mode=2;fault=1;setup(0);sub_00E0B480();rhi_ui_counters(n);assert(n[RHI_UI_MISMATCH]==30);
 assert(!n[RHI_UI_DIRECT]&&!n[RHI_UI_SKIPPED]&&!n[RHI_UI_EXPECTED]);
 puts("RH17 generated callers, copied planes and QA mutations PASS");
 return 0;
}
