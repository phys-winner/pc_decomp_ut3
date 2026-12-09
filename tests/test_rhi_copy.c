#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <math.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include "rhi_commands.h"
typedef uint64_t RhiHandle;
typedef unsigned RhiRefKind;
#define FOURCC(a,b,c,d) ((uint32_t)(a)|((uint32_t)(b)<<8)|((uint32_t)(c)<<16)|((uint32_t)(d)<<24))
#define D3DRTYPE_TEXTURE 3u
#define D3DRTYPE_CUBETEXTURE 5u
#define D3DPOOL_DEFAULT 0u
#define D3DUSAGE_RENDERTARGET 1u
/* TYPES */
typedef struct { uint32_t guest; int refs; } void_com_object;
typedef struct d3d_device d3d_device;
typedef struct d3d_texture d3d_texture;
typedef struct d3d_surface d3d_surface;
/* HOST_TYPES */
typedef struct d3d_device { struct { void *textures[20]; uint32_t rs[256],ss[20][14],viewport[4]; d3d_decl *decl; d3d_shader *vs,*ps; } st; d3d_surface *rt[4],*backbuffer; } d3d_device;
static d3d_device device,*g_d3d_device=&device;
#ifndef RHI_COPY_M15
static int rhi_copy_draw_enabled;
#define RHI_COPY_FALLBACK RHI_COPY_SHADERS
static void rhi_copy_read_observe(d3d_surface *s,uint32_t m,uint32_t p) {(void)s;(void)m;(void)p;}
#endif
static int rhi_trace_enabled=1,d3d_vk_active,rhi_mode=1;
#define RDEV (&device)
static unsigned query_active,query_draws,draw_fallbacks;
void glGetQueryiv(GLenum target,GLenum what,GLint *out) {assert(target==GL_ANY_SAMPLES_PASSED_CONSERVATIVE && what==GL_CURRENT_QUERY);*out=query_active;}
int rhi_vk_copy_keep_draw(d3d_device *d) {(void)d;return query_active;}
int rhi_vk_draw_up_record(d3d_device *d,const RhiUPRecord *r,uint32_t n) {(void)d;(void)r;(void)n;return 1;}
static int rhi_gles_draw_up_record(d3d_device *d,const RhiUPRecord *r,uint32_t n) {(void)d;const uint8_t *v;const void *i;assert(rhi_up_decode(r,n,&v,&i));++draw_fallbacks;if(query_active)++query_draws;return 1;}

static struct { int astc_ldr; } d3d_gl_limits;
static int d3d_vk_native_texture(const d3d_native_format *n) { (void)n;return 0; }
/* FORMATS */
static uint8_t memory[0x2000000];
#define GPTR(a) (memory+(uint32_t)(a))
#define MEM32(a) (*(uint32_t *)GPTR(a))
#define PUSH32(sp,v) do {(sp)-=4;MEM32(sp)=(v);}while(0)
#define ARG(i) MEM32(g_esp+4+4*(i))
#define RECOMP_RETADDR 0xffu
static uint32_t g_esp,g_eax,g_ecx;
static uint32_t heap=0x10000;
static unsigned allocs,legacy,blits,reads,syncs,sync_state;
static uint32_t alloc(uint32_t size) { uint32_t p=heap;heap+=(size+31)&~31u;assert(heap<0x1b00000);return p; }
static void void_log(const char *fmt,...) {(void)fmt;}
static void void_fatal(const char *fmt,...) {fprintf(stderr,"%s\n",fmt);abort();}
static void rhi_return(uint32_t sp,uint32_t bytes,uint32_t out) {g_esp=sp+4+bytes;g_eax=out;}
static d3d_device *rhi_device(uint32_t rhi) {(void)rhi;return &device;}
static int d3d_trace_active(void) {return 0;}
static struct { void (*fn)(void *); void *args; } queue[64];
static unsigned qcount;
static int executing;
static void *d3d_rt_begin(void (*fn)(void *),uint32_t n) {assert(qcount<64);queue[qcount].fn=fn;return queue[qcount].args=malloc(n);}
static void d3d_rt_commit(void) {++qcount;}
static void d3d_rt_sync_state(d3d_device *d) {(void)d;++sync_state;}
static int d3d_rt_executing(void) {return executing;}
static void d3d_rt_call(void (*fn)(void *),const void *data,uint32_t n) {
 assert(qcount<64);queue[qcount].fn=fn;queue[qcount].args=malloc(n);memcpy(queue[qcount++].args,data,n);
}
static void drain(void) {executing=1;for(unsigned i=0;i<qcount;++i){queue[i].fn(queue[i].args);free(queue[i].args);}qcount=0;executing=0;}
static void d3d_rt_sync(void (*fn)(void *),void *data) {++syncs;drain();executing=1;fn(data);executing=0;}
static RhiCopyRecord submitted;
static void gl_blit(d3d_surface *s,const uint32_t *sr,d3d_surface *d,const uint32_t *dr,uint32_t filter) {
 ++blits;submitted.src=s;submitted.dst=d;memcpy(submitted.sr,sr,16);memcpy(submitted.dr,dr,16);submitted.filter=filter;
}
int rhi_vk_copy_record(const RhiCopyRecord *a) {(void)a;assert(0);return 0;}
static int gl_read_rgba(d3d_surface *s,const uint32_t *r,float *out) {
 (void)s;++reads;unsigned w=r[2]-r[0],h=r[3]-r[1];
 for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x){float *p=out+4*(y*w+x);p[0]=(float)(r[0]+x)/255;p[1]=(float)(r[1]+y)/255;p[2]=33.0f/255;p[3]=1;}
 return 1;
}
static int void_vm_readable(uint32_t a,uint32_t n) {return a && (uint64_t)a+n<=sizeof memory;}
#include "rhi_up.inc"
/* PRODUCTION_PACK */
#include "rhi_copy.inc"
typedef struct { RhiHandle handle; d3d_surface *surface; } RhiSurface;
static RhiSurface view;
static uint32_t surface_ref;
static RhiSurface *rhi_surface_find(uint32_t ref) {return ref==surface_ref?&view:NULL;}
static RhiHandle rhi_refs_borrow(uint32_t ref,RhiRefKind kind) {(void)kind;return UINT64_C(0x100000000)|ref;}
/* NATIVE_SURFACE_VIEW */
static d3d_texture source_texture,dest_texture;
static d3d_surface source_surface,dest_surface;
d3d_texture *rhi_texture_resolve(uint32_t ref) {
 if(ref==source_texture.com.guest)return &source_texture;
 if(ref==dest_texture.com.guest)return &dest_texture;
 return NULL;
}
static void allocator(void) {
 ++allocs;assert(g_ecx==0x1000 && ARG(2)==8);g_eax=alloc(ARG(1));g_esp+=16;
}
static void (*void_dispatch_find(uint32_t entry))(void) {assert(entry==0x1234);return allocator;}
void sub_004055A0(void) {MEM32(0x1dac458)=0x1000;MEM32(0x1000)=0x1100;MEM32(0x1108)=0x1234;}
static void rhi_copy_observe_draw(d3d_device *d,const RhiDrawRecord *,uint32_t,uint32_t,uint32_t,int);
static int rhi_copy_intercept_draw(d3d_device *d,const RhiDrawRecord *,uint32_t,uint32_t,uint32_t,int);
static int mutate;
static d3d_shader vs,ps;
/* SHADER_FIXTURES */
static void draw_fixture(uint32_t params) {
 device.rt[0]=&dest_surface;device.st.textures[0]=&source_texture;device.st.rs[168]=15;device.st.rs[22]=1;device.st.rs[8]=3;device.st.viewport[2]=dest_surface.width;device.st.viewport[3]=dest_surface.height;
 device.st.ss[0][1]=device.st.ss[0][2]=device.st.ss[0][3]=3;
 device.st.ss[0][5]=device.st.ss[0][6]=1;
 static d3d_decl decl={.count=3,.elements={{.type=3,.usage=0},{.offset=16,.type=1,.usage=5},{.offset=24,.type=4,.usage=10}}};device.st.decl=&decl;
 device.st.vs=&vs;device.st.ps=&ps;
 uint32_t r[4]={0,0,8,8};
 if((int32_t)MEM32(params+4)>=0 && (int32_t)MEM32(params+8)>=0 && (int32_t)MEM32(params+12)>=0 && (int32_t)MEM32(params+16)>=0)
  for(unsigned i=0;i<4;++i)r[i]=MEM32(params+4+4*i);
 for(unsigned i=0;i<4;++i) {
  float x=(float)r[i&1?2:0],y=(float)r[i&2?3:1];
  float v[6]={(x-.5f)*2/8-1,1-(y-.5f)*2/8,0,1,x/8,y/8};
  if(mutate==6)v[1]=1-(((float)r[i&2?1:3]-.5f)*2/8);
  if(mutate==7)v[0]+=.25f;
  if(mutate==8 && !(i&1))v[0]=-.5f;
  memcpy(GPTR(0xa000+28*i),v,sizeof v);MEM32(0xa000+28*i+24)=mutate==9?0xff00ffff:UINT32_MAX;
 }
 if(mutate==1)device.rt[0]=&source_surface;
 if(mutate==2)device.st.textures[0]=&dest_texture;
 if(mutate==3)device.st.rs[194]=1;
 if(mutate==5) {float bad=.25f;memcpy(GPTR(0xa000+16),&bad,4);}
 if(mutate==10)device.st.ps=NULL;
 if(mutate==11)device.st.ss[0][9]=1;
 if(mutate==12)device.st.ss[0][5]=2;
}
void sub_015954C0(void) {
 ++legacy;uint32_t sp=g_esp,b=ARG(0)-12,child=MEM32(b+20);
 if(child && !(child==MEM32(b+12) && !MEM32(b+16))) {
  draw_fixture(ARG(2));RhiDrawRecord draw={.primitive=5,.primitives=2};
  if(rhi_mode==2)rhi_copy_observe_draw(&device,&draw,0xa000,28,0,0);
  else if(!rhi_copy_intercept_draw(&device,&draw,0xa000,28,0,0)){++draw_fallbacks;if(query_active)++query_draws;}
 }
 rhi_return(sp,12,child);
}
void sub_01594D40(void) {
 ++legacy;uint32_t sp=g_esp,array=ARG(5),x0=ARG(1),y0=ARG(2),x1=ARG(3)+1,y1=ARG(4)+1,bytes=(x1-x0)*(y1-y0)*4;
 d3d_texture *t=MEM32(0x4010)?&dest_texture:MEM32(0x400c)?&dest_texture:NULL;
 unsigned face=MEM32(0x4010)&&ARG(6)<=5?ARG(6):0;
 d3d_surface *s=t?t->surfaces[face*t->levels]:&source_surface;
 if(!s)s=&source_surface;
 uint32_t mem=0xb000,pitch=s->width*4+8;
 float rgba[8*8*4];uint32_t rect[4]={0,0,s->width,s->height};
 gl_read_rgba(s,rect,rgba);
 for(unsigned y=0;y<s->height;++y)d3d_format_encode(21,rgba+4*y*s->width,s->width,GPTR(mem+y*pitch));
 d3d_surface wrong_face=*s;wrong_face.face=5;
 uint32_t saved_format=s->format;if(mutate==18)s->format=113;
 if(mutate!=20)rhi_copy_read_observe(mutate==13?&source_surface:mutate==17?&wrong_face:s,mem,mutate==14?1:pitch);
 s->format=saved_format;
 if(array) {
  if(!MEM32(array))MEM32(array)=alloc(bytes);
  MEM32(array+4)=bytes+(mutate==4);MEM32(array+8)=bytes+(mutate==15?16:0);
  for(unsigned y=y0;y<y1;++y)memcpy(GPTR(MEM32(array)+(y-y0)*(x1-x0)*4),GPTR(mem+y*pitch+(x0+(mutate==19))*4),(x1-x0)*4);
  if(mutate==16)GPTR(MEM32(array))[0]^=1;
 }
 rhi_return(sp,28,0);
}
int rhi_token_active(void) { return 0; }
#define RHI_COPY_PRODUCER
#include "rhi_copy.inc"
#undef RHI_COPY_PRODUCER
static void prepare(void) {
 memset(&device,0,sizeof device);memset(memory,0,sizeof memory);memset(rhi_copy_counts,0,sizeof rhi_copy_counts);
 source_texture=(d3d_texture){.com={0x2000,1},.width=8,.height=8,.format=21,.levels=1,.faces=1,.rtype=3,.usage=1,.fmt=d3d_format_find(21)};
 dest_texture=(d3d_texture){.com={0x3000,1},.width=8,.height=8,.format=21,.levels=1,.faces=1,.rtype=3,.usage=1,.fmt=d3d_format_find(21)};
 source_surface=(d3d_surface){.width=8,.height=8,.format=21,.fmt=d3d_format_find(21),.container=&source_texture};
 dest_surface=(d3d_surface){.width=8,.height=8,.format=21,.fmt=d3d_format_find(21),.container=&dest_texture};
 static d3d_surface *surfaces[18];memset(surfaces,0,sizeof surfaces);surfaces[0]=&dest_surface;dest_texture.surfaces=surfaces;
 surface_ref=0x400c;view=(RhiSurface){1,&source_surface};
 MEM32(0x400c)=0x5000;MEM32(0x4014)=0x6000;MEM32(0x5008)=dest_texture.com.guest;MEM32(0x6008)=source_texture.com.guest;
 MEM32(0x700c)=MEM32(0x7010)=8;
 g_esp=0x8000;g_ecx=0x77;rhi_mode=1;mutate=0;rhi_copy_draw_enabled=1;
 query_active=query_draws=draw_fallbacks=0;
 vs=(d3d_shader){.bytecode=(uint8_t *)fixture_vs,.size=sizeof fixture_vs};
 ps=(d3d_shader){.pixel=1,.bytecode=(uint8_t *)fixture_ps,.size=sizeof fixture_ps};
}
static void call_resolve(unsigned face) {
 uint32_t esp=0x8000,esi=surface_ref,edx=0x7000;
 MEM32(edx)=face;
 if(!MEM32(edx+4) && !MEM32(edx+8) && !MEM32(edx+12) && !MEM32(edx+16)) {
 /* CALLER_PARAMS */
 }
 /* CALLER_RESOLVE */
 PUSH32(esp,RECOMP_RETADDR);g_esp=esp;rhi_copy_to();assert(g_esp==0x8000);
}
static void call_read(void) {
 /* The literal caller 00CFE603..00CFE611; its local loads are intentional. */
 uint32_t esp=0x8000,edi=0,ebx=0x9000,ebp=5,eax=4,esi=surface_ref;
 MEM32(esp+0x14)=2;MEM32(esp+0x18)=1;
 /* CALLER_READ */
 PUSH32(esp,RECOMP_RETADDR);g_esp=esp;rhi_copy_read();assert(g_esp==0x8000);
}
static void regression(unsigned finding) {
 unsigned old;
 switch(finding) {
 case 1:
  for(unsigned m=6;m<=10;++m){prepare();mutate=m;call_resolve(0);assert(!qcount && draw_fallbacks==1);}
  prepare();call_resolve(0);assert(qcount==1);drain();break;
 case 2:
  prepare();MEM32(0x700c)=MEM32(0x7010)=0;call_resolve(0);assert(qcount==1);drain();assert(submitted.sr[2]==8 && submitted.sr[0]==0);
  for(unsigned i=0;i<4;++i){prepare();MEM32(0x7004)=1;MEM32(0x7008)=2;MEM32(0x700c)=5;MEM32(0x7010)=6;MEM32(0x7004+i*4)=UINT32_MAX;call_resolve(0);assert(qcount==1);drain();assert(submitted.sr[0]==0 && submitted.sr[2]==8);}
  break;
 case 3:
  for(unsigned m=0;m<8;++m){prepare();if(m==0)source_texture.levels=2;if(m==1)source_texture.lod=1;if(m==2)source_texture.faces=6;if(m==3)source_surface.multisample=4;if(m==4)mutate=11;if(m==5)mutate=12;if(m==6)source_texture.mips_dirty=1;if(m==7)source_texture.rtype=4;call_resolve(0);assert(!qcount && draw_fallbacks==1);}
  break;
 case 4:
  prepare();source_surface.format=113;old=legacy;call_read();assert(legacy==old+1);break;
 case 5:
  prepare();query_active=1;call_resolve(0);drain();assert(query_draws==1 && draw_fallbacks==1);break;
 case 6:
  for(unsigned m=0;m<=20;++m){prepare();mutate=m;rhi_mode=2;if(m<13 && m!=4)call_resolve(0);else call_read();unsigned mismatch=(m==1 || m==2 || m==4 || m>=13);assert(rhi_copy_counts[RHI_COPY_MISMATCH]==mismatch);if(m==3 || (m>=5 && m<=12))assert(rhi_copy_counts[RHI_COPY_FALLBACK]);}
  prepare();rhi_mode=2;call_read();assert(!rhi_copy_counts[RHI_COPY_MISMATCH] && rhi_copy_counts[RHI_COPY_COMPARE]==1);break;
 case 7:
  prepare();MEM32(0x400c)=MEM32(0x4010)=0;source_surface.multisample=4;old=syncs;call_read();assert(syncs==old);break;
 case 8:
  /* Vulkan part verifies the pass decision and exact barrier counts. */
  break;
 }
 printf("VR15 F%u: PASS\n",finding);
}
int main(int argc,char **argv) {
 if(argc==2){regression((unsigned)atoi(argv[1]));return 0;}
 for(unsigned f=1;f<=8;++f)regression(f);
 prepare();call_resolve(0);assert(qcount==1);memset(GPTR(0x7000),0xdd,20);drain();assert(submitted.sr[2]==8 && submitted.dst==&dest_surface);
 prepare();MEM32(0x4014)=MEM32(0x400c);unsigned before=legacy;call_resolve(0);assert(legacy==before && !qcount);
 prepare();call_read();assert(MEM32(0x9004)==64 && MEM32(0x9008)==64 && allocs==1);uint8_t *p=GPTR(MEM32(0x9000));assert(p[0]==33 && p[1]==2 && p[2]==1 && p[3]==255 && p[17]==3);call_read();assert(allocs==1);
 prepare();MEM32(0x7004)=1;MEM32(0x7008)=2;MEM32(0x700c)=5;MEM32(0x7010)=6;call_resolve(0);drain();assert(submitted.sr[0]==1 && submitted.dr[3]==6);
 prepare();rhi_copy_draw_enabled=0;call_resolve(0);assert(!qcount && draw_fallbacks==1);
 prepare();RhiCopyRecord a={.src=&source_surface,.dst=&dest_surface,.sr={1,2,5,6},.dr={0,0,2,2},.filter=2};assert(rhi_copy_submit(&a));a.sr[0]=7;drain();assert(submitted.sr[0]==1);
 prepare();uint32_t r[4]={1,2,4,4};uint8_t rows[40];memset(rows,0xaa,sizeof rows);assert(rhi_copy_read_rows(&source_surface,r,rows,20,21));assert(rows[1]==2 && rows[2]==1 && rows[21]==3 && rows[12]==0xaa);assert(!rhi_copy_read_rows(&source_surface,r,rows,11,21));
 prepare();a=(RhiCopyRecord){.src=&source_surface,.dst=&source_surface,.sr={0,0,8,8},.dr={0,0,8,8}};before=qcount;assert(rhi_copy_submit(&a) && qcount==before);a.dr[0]=1;assert(!rhi_copy_submit(&a));
 prepare();source_surface.level=1;dest_surface.face=4;dest_surface.level=2;a=(RhiCopyRecord){.src=&source_surface,.dst=&dest_surface,.sr={0,0,4,4},.dr={0,0,4,4},.source_level=1,.destination_face=4,.destination_level=2};assert(rhi_copy_submit(&a));drain();
 prepare();source_surface.format=dest_surface.format=113;source_surface.fmt=dest_surface.fmt=d3d_format_find(113);a=(RhiCopyRecord){.src=&source_surface,.dst=&dest_surface,.sr={0,0,8,8},.dr={0,0,8,8}};assert(rhi_copy_submit(&a));drain();
 source_surface.format=dest_surface.format=75;source_surface.fmt=dest_surface.fmt=d3d_format_find(75);assert(rhi_copy_submit(&a));drain();a.dr[2]=4;assert(!rhi_copy_submit(&a));
 RhiCopyRecord b=a;assert(rhi_copy_equal(&a,&b));b.source_format=113;assert(!rhi_copy_equal(&a,&b));b=a;b.sr[1]++;assert(!rhi_copy_equal(&a,&b));b=a;b.dr[1]++;assert(!rhi_copy_equal(&a,&b));b=a;b.path++;assert(!rhi_copy_equal(&a,&b));
 RhiDrawRecord invalid={.primitive=5,.primitives=2};assert(!rhi_copy_validate_up(&device,&a,&invalid,0,28,0,0));assert(!rhi_copy_validate_up(&device,&a,&invalid,0xfffffff0u,28,0,0));
 for(unsigned mode=0;mode<=2;++mode){prepare();rhi_mode=mode;call_resolve(0);drain();assert(g_esp==0x8000);if(!mode)for(unsigned i=0;i<RHI_COPY_COUNTERS;++i)assert(!rhi_copy_counts[i]);}
 puts("RH15/M15 ABI, queue ownership, readback, guards and compare: PASS");return 0;
}
