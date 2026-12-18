#include "d3d9_internal.h"
#include "d3d9_thread.inc"
#include "rhi_commands.h"
#undef void_postfx_draw
#include <assert.h>
#include <stdarg.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t memory[65536];
#undef GPTR
#undef MEM32
#define GPTR(a) (memory+(uint32_t)(a))
#define MEM32(a) (*(uint32_t *)GPTR(a))
static uint32_t heap=8192;
uint32_t void_galloc(uint32_t n) {uint32_t p=heap;heap+=(n+15)&~15u;assert(heap<sizeof memory);return p;}
void void_gfree(uint32_t p) {(void)p;}
int void_vm_readable(uint32_t p,uint32_t n) {return p && p<sizeof memory && n<=sizeof memory-p;}
static d3d_device device;
static d3d_surface backbuffer,depth;
static d3d_texture scene;
static d3d_decl scene_decl;
static d3d_shader kernels[RHI_POSTFX_SHADERS],original_shader,original_vs;
static d3d_texture legacy_textures[3];static d3d_surface legacy_surfaces[3];
static int choices,allocations,frees,invalidations,lookups,fail_at=-1;
static uint64_t counts[RHI_POSTFX_COUNTERS];
int d3d_vk_active,rhi_trace_enabled;
void rhi_constants_count_set(size_t a,size_t b) {(void)a;(void)b;}
void rhi_constants_count_changed(size_t n) {(void)n;}
void rhi_postfx_event(unsigned i,uint64_t n) {counts[i]+=n;}
void rhi_postfx_counters(uint64_t out[RHI_POSTFX_COUNTERS]) {memcpy(out,counts,sizeof counts);}
static char trace_line[4096];
void void_log(const char *fmt,...)
{va_list ap;va_start(ap,fmt);size_t n=strlen(trace_line);vsnprintf(trace_line+n,sizeof trace_line-n,fmt,ap);va_end(ap);}
d3d_shader *rhi_postfx_shader(unsigned i) {assert(i<RHI_POSTFX_SHADERS && i!=3);return &kernels[i];}
void *void_com_host(uint32_t guest)
{
    ++lookups;
    for(unsigned i=0;i<3;++i){if(guest==0x2000+16*i)return &legacy_textures[i];
        if(guest==0x1000+16*i)return &legacy_surfaces[i];}
    for(unsigned i=0;i<RHI_POSTFX_SHADERS;++i)if(guest==0x3000+16*i)return &kernels[i];
    switch(guest){case 0x200:return &device;case 0x300:return &backbuffer;case 0x400:return &scene;
        case 0x500:return &scene_decl;case 0x600:return &depth;}
    return NULL;
}
_Noreturn void void_fatal(const char *fmt,...) {fprintf(stderr,"%s\n",fmt);abort();}
static struct {d3d_rt_fn fn;uint8_t data[1024];} queue[32];static unsigned queued;
void d3d_rt_call(d3d_rt_fn fn,const void *data,uint32_t bytes)
{assert(queued<32 && bytes<=1024);queue[queued].fn=fn;if(bytes)memcpy(queue[queued].data,data,bytes);++queued;}
static void drain(void) {for(unsigned i=0;i<queued;++i)queue[i].fn(queue[i].data);queued=0;}
d3d_texture *d3d_texture_new(d3d_device *d,uint32_t type,uint32_t w,uint32_t h,uint32_t depth_,uint32_t levels,uint32_t usage,uint32_t format,uint32_t pool)
{
    assert(type==3 && depth_==1 && levels==1 && usage==1 && format==21 && !pool);
    d3d_texture *t=calloc(1,sizeof(d3d_texture_rt));
    *t=(d3d_texture){.dev=d,.rtype=type,.width=w,.height=h,.levels=levels,.usage=usage,.format=format};
    t->surfaces=calloc(1,sizeof *t->surfaces);++allocations;return t;
}
void d3d_gl_forget_surface(d3d_surface *s) {(void)s;++frees;}
void d3d_gl_forget_texture(GLuint t) {(void)t;}
void d3d_vk_surface_free(d3d_surface *s) {(void)s;}
void d3d_vk_texture_free(d3d_texture *t) {(void)t;}
void GL_APIENTRY glDeleteTextures(GLsizei n,const GLuint *t) {(void)n;(void)t;}
static void rhi_gles_retire_state(void) {++invalidations;}
#include "rhi_up.inc"
/* PACK */
static struct Issue {uint32_t w,h,shader,read,write,mask,alpha,filter;int depth;} issues[16];static unsigned issued;
static float sunk[2];
static int sink(d3d_device *d,const RhiUPRecord *up,uint32_t bytes)
{
    const uint8_t *v;const void *ib;assert(rhi_up_decode(up,bytes,&v,&ib));
    if(!issued && up->draw.num_vertices==4)memcpy(sunk,v+3*up->stride,8);
    unsigned shader=3;
    for(unsigned i=0;i<RHI_POSTFX_SHADERS;++i)if(d->st.ps==&kernels[i])shader=i;
    assert(issued<16);
    issues[issued++]=(struct Issue){d->st.viewport[2],d->st.viewport[3],shader,d->st.ss[0][11],d->st.rs[194],d->st.rs[168],d->st.rs[15],d->st.ss[0][5],d->ds!=NULL};
    return (int)issued!=fail_at;
}
static int rhi_gles_draw_up_record(d3d_device *d,const RhiUPRecord *up,uint32_t bytes) {return sink(d,up,bytes);}
int rhi_vk_draw_up_record(d3d_device *d,const RhiUPRecord *up,uint32_t bytes) {return sink(d,up,bytes);}
#define RDEV (&device)
#include "rhi_postfx.inc"
/* Legacy D3D driver model. GetDesc uses the documented 32-byte D3DSURFACE_DESC;
 * native recognition is not consulted to fabricate any returned value. */
static struct {uint32_t device,scratch,texture[3],surface[3],shader[RHI_POSTFX_SHADERS],width,height,input_w,input_h;int busy,reported,frame_done;} postfx;
static d3d_state saved_state;static d3d_surface *saved_target,*saved_depth;
enum {POSTFX_FSR1=1,POSTFX_FXAA=2,POSTFX_SGSR1=4};
static int postfx_enabled(void) {return choices;}
static void fxrelease(uint32_t *p) {*p=0;}
static int fxresources(uint32_t dev,uint32_t w,uint32_t h,uint32_t iw,uint32_t ih)
{
    postfx.device=dev;postfx.width=w;postfx.height=h;postfx.input_w=iw;postfx.input_h=ih;
    postfx.scratch=4096;
    for(unsigned i=0;i<3;++i){postfx.texture[i]=0x2000+16*i;postfx.surface[i]=0x1000+16*i;}
    for(unsigned i=0;i<RHI_POSTFX_SHADERS;++i)postfx.shader[i]=0x3000+16*i;
    for(unsigned i=0;i<3;++i){legacy_textures[i].width=i==2?w:iw;legacy_textures[i].height=i==2?h:ih;
        legacy_surfaces[i].width=legacy_textures[i].width;legacy_surfaces[i].height=legacy_textures[i].height;}
    return 1;
}
static int fault;
static uint32_t fxcall(uint32_t object,unsigned slot,unsigned count,const uint32_t *a)
{
    (void)count;
    if(object==0x200){
        switch(slot){
        case 58:MEM32(a[1])=device.st.rs[a[0]];break;
        case 68:MEM32(a[2])=device.st.ss[a[0]][a[1]];break;
        case 38:MEM32(a[1])=device.rt[0]==&backbuffer?0x300:0;break;
        case 18:MEM32(a[3])=0x300;break;
        case 48:memcpy(GPTR(a[0]),device.st.viewport,16);memcpy(GPTR(a[0]+16),device.st.viewport_z,8);break;
        case 64:MEM32(a[1])=device.st.textures[0]==&scene?0x400:0;break;
        case 88:MEM32(a[0])=0x500;break;
        case 59:saved_state=device.st;saved_target=device.rt[0];saved_depth=device.ds;MEM32(a[1])=0x700;break;
        case 40:MEM32(a[0])=device.ds?0x600:0;break;
        case 39:device.ds=a[0]?&depth:NULL;break;
        case 37:device.rt[0]=a[1]==0x300?&backbuffer:&legacy_surfaces[(a[1]-0x1000)/16];break;
        case 47:memcpy(device.st.viewport,GPTR(a[0]),16);memcpy(device.st.viewport_z,GPTR(a[0]+16),8);break;
        case 92:device.st.vs=NULL;break;
        case 89:device.st.fvf=a[0];break;
        case 57:device.st.rs[a[0]]=a[1];break;
        case 69:device.st.ss[a[0]][a[1]]=a[2];break;
        case 65:device.st.textures[a[0]]=a[1]==0x400?&scene:&legacy_textures[(a[1]-0x2000)/16];break;
        case 107:device.st.ps=&kernels[(a[0]-0x3000)/16];break;
        case 109:memcpy(device.st.ps_f[a[0]],GPTR(a[1]),a[2]*16);break;
        case 83:case 84:{
            unsigned shader=3;for(unsigned i=0;i<RHI_POSTFX_SHADERS;++i)if(device.st.ps==&kernels[i])shader=i;
            const int indexed=slot==84;uint32_t count=indexed?a[2]:(a[0]==4?6:4),stride=a[indexed?7:3];
            uint32_t vb=count*stride,ib=indexed?(a[0]==4?6:4)*(a[5]==102?4:2):0;
            if(fault!=9)rhi_postfx_observe_enqueue(&device,a[0],a[indexed?3:1],count,stride,vb,ib,indexed&&a[5]==102,
                GPTR(a[indexed?6:2]),indexed?GPTR(a[4]):NULL);
            issues[issued++]=(struct Issue){device.st.viewport[2],device.st.viewport[3],shader,device.st.ss[0][11],device.st.rs[194],device.st.rs[168],device.st.rs[15],device.st.ss[0][5],device.ds!=NULL};break;}
        case 100:device.st.streams[0]=NULL;device.st.stream_offset[0]=device.st.stream_stride[0]=0;break;
        case 104:device.st.indices=NULL;break;
        default:assert(!"unexpected device slot");
        }
    }else if(object==0x300 || (object==0x400 && slot==17)){
        uint32_t dst=a[object==0x300?0:1];uint32_t desc[]={21,1,1,0,0,0,object==0x300?backbuffer.width:scene.width,object==0x300?backbuffer.height:scene.height};
        memcpy(GPTR(dst),desc,sizeof desc);
    }else if(object==0x400 && slot==10)return 3;
    else if(object==0x500 && slot==4){
        memcpy(GPTR(a[0]),scene_decl.elements,scene_decl.count*8);
        memset(GPTR(a[0]+scene_decl.count*8),0,8);GPTR(a[0]+scene_decl.count*8)[4]=17;
        MEM32(a[1])=scene_decl.count+1;
    }else if(object==0x700 && slot==5){device.st=saved_state;device.rt[0]=saved_target;device.ds=saved_depth;}
    else assert(!"unexpected object/slot");
    return 0;
}
#define FX(o,s,...) fxcall(o,s,sizeof((uint32_t[]){__VA_ARGS__})/4,(uint32_t[]){__VA_ARGS__})
/* LEGACY */
static struct {RhiUPRecord up;float vertices[24];} record;
static RhiConstants constants;
/* Shipped D3D9 SM3 shader bytes from RefShaderCache-PC-D3D-SM3.upk:
 * VS at 0x2c6a4c3. Inputs POSITION v0 and TEXCOORD0 v1; writes oPos.xyzw
 * from v0 and oT0.xy from v1 (the latter has mask 0x3, not 0xf). */
static const uint8_t identity_vs[]={
    0x00,0x03,0xfe,0xff,0xfe,0xff,0x16,0x00,0x43,0x54,0x41,0x42,0x1c,0x00,0x00,0x00,
    0x23,0x00,0x00,0x00,0x00,0x03,0xfe,0xff,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x01,0x00,0x20,0x1c,0x00,0x00,0x00,0x76,0x73,0x5f,0x33,0x5f,0x30,0x00,0x4d,
    0x69,0x63,0x72,0x6f,0x73,0x6f,0x66,0x74,0x20,0x28,0x52,0x29,0x20,0x48,0x4c,0x53,
    0x4c,0x20,0x53,0x68,0x61,0x64,0x65,0x72,0x20,0x43,0x6f,0x6d,0x70,0x69,0x6c,0x65,
    0x72,0x20,0x39,0x2e,0x31,0x39,0x2e,0x39,0x34,0x39,0x2e,0x31,0x31,0x30,0x34,0x00,
    0x1f,0x00,0x00,0x02,0x00,0x00,0x00,0x80,0x00,0x00,0x0f,0x90,0x1f,0x00,0x00,0x02,
    0x05,0x00,0x00,0x80,0x01,0x00,0x0f,0x90,0x1f,0x00,0x00,0x02,0x05,0x00,0x00,0x80,
    0x00,0x00,0x03,0xe0,0x1f,0x00,0x00,0x02,0x00,0x00,0x00,0x80,0x01,0x00,0x0f,0xe0,
    0x01,0x00,0x00,0x02,0x00,0x00,0x03,0xe0,0x01,0x00,0xe4,0x90,0x01,0x00,0x00,0x02,
    0x01,0x00,0x0f,0xe0,0x00,0x00,0xe4,0x90,0xff,0xff,0x00,0x00
};
static uint32_t unknown_vs[]={0xfffe0300,0x0200001f,0x80000000,0x900f0000,
    0x0200001f,0x80000005,0x900f0001,0x0200001f,0x80000000,0xe00f0000,
    0x0200001f,0x80000005,0xe00f0001,0x02000001,0xe00f0000,0x90e40000,
    0x02000001,0xe0030001,0x90e40002,0x0000ffff};
/* Paired screen/post-process PS from RefShaderCache-PC-D3D-SM3.upk at
 * 0x2c6a69f (556 bytes); CTAB binds SceneColorTexture to s0. */
static uint8_t scene_ps[]={
    0x00,0x03,0xff,0xff,0xfe,0xff,0x4a,0x00,0x43,0x54,0x41,0x42,0x1c,0x00,0x00,0x00,
    0xf3,0x00,0x00,0x00,0x00,0x03,0xff,0xff,0x04,0x00,0x00,0x00,0x1c,0x00,0x00,0x00,
    0x00,0x01,0x00,0x20,0xec,0x00,0x00,0x00,0x6c,0x00,0x00,0x00,0x02,0x00,0x00,0x00,
    0x01,0x00,0x00,0x00,0x78,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x88,0x00,0x00,0x00,
    0x02,0x00,0x03,0x00,0x01,0x00,0x00,0x00,0x98,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0xa8,0x00,0x00,0x00,0x02,0x00,0x02,0x00,0x01,0x00,0x00,0x00,0xb8,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0xc8,0x00,0x00,0x00,0x03,0x00,0x00,0x00,0x01,0x00,0x00,0x00,
    0xdc,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x43,0x6f,0x6c,0x6f,0x72,0x53,0x63,0x61,
    0x6c,0x65,0x00,0xab,0x01,0x00,0x03,0x00,0x01,0x00,0x03,0x00,0x01,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x49,0x6e,0x76,0x65,0x72,0x73,0x65,0x47,0x61,0x6d,0x6d,0x61,
    0x00,0xab,0xab,0xab,0x00,0x00,0x03,0x00,0x01,0x00,0x01,0x00,0x01,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x4f,0x76,0x65,0x72,0x6c,0x61,0x79,0x43,0x6f,0x6c,0x6f,0x72,
    0x00,0xab,0xab,0xab,0x01,0x00,0x03,0x00,0x01,0x00,0x04,0x00,0x01,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x53,0x63,0x65,0x6e,0x65,0x43,0x6f,0x6c,0x6f,0x72,0x54,0x65,
    0x78,0x74,0x75,0x72,0x65,0x00,0xab,0xab,0x04,0x00,0x0c,0x00,0x01,0x00,0x01,0x00,
    0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x70,0x73,0x5f,0x33,0x5f,0x30,0x00,0x4d,
    0x69,0x63,0x72,0x6f,0x73,0x6f,0x66,0x74,0x20,0x28,0x52,0x29,0x20,0x48,0x4c,0x53,
    0x4c,0x20,0x53,0x68,0x61,0x64,0x65,0x72,0x20,0x43,0x6f,0x6d,0x70,0x69,0x6c,0x65,
    0x72,0x20,0x39,0x2e,0x31,0x39,0x2e,0x39,0x34,0x39,0x2e,0x31,0x31,0x30,0x34,0x00,
    0x51,0x00,0x00,0x05,0x01,0x00,0x0f,0xa0,0x17,0xb7,0xd1,0x38,0x00,0x00,0x80,0x3f,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x1f,0x00,0x00,0x02,0x05,0x00,0x00,0x80,
    0x00,0x00,0x03,0x90,0x1f,0x00,0x00,0x02,0x00,0x00,0x00,0x90,0x00,0x08,0x0f,0xa0,
    0x42,0x00,0x00,0x03,0x00,0x00,0x2f,0x80,0x00,0x00,0xe4,0x90,0x00,0x08,0xe4,0xa0,
    0x05,0x00,0x00,0x03,0x01,0x00,0x27,0x80,0x00,0x00,0xe4,0x80,0x00,0x00,0xe4,0xa0,
    0x01,0x00,0x00,0x02,0x02,0x00,0x27,0x80,0x00,0x00,0xe4,0xa0,0x04,0x00,0x00,0x04,
    0x00,0x00,0x27,0x80,0x00,0x00,0xe4,0x80,0x02,0x00,0xe4,0x81,0x02,0x00,0xe4,0xa0,
    0x04,0x00,0x00,0x04,0x00,0x00,0x17,0x80,0x02,0x00,0xff,0xa0,0x00,0x00,0xe4,0x80,
    0x01,0x00,0xe4,0x80,0x0b,0x00,0x00,0x03,0x01,0x00,0x07,0x80,0x00,0x00,0xe4,0x80,
    0x01,0x00,0x00,0xa0,0x0f,0x00,0x00,0x02,0x00,0x00,0x01,0x80,0x01,0x00,0x00,0x80,
    0x0f,0x00,0x00,0x02,0x00,0x00,0x02,0x80,0x01,0x00,0x55,0x80,0x0f,0x00,0x00,0x02,
    0x00,0x00,0x04,0x80,0x01,0x00,0xaa,0x80,0x05,0x00,0x00,0x03,0x00,0x00,0x07,0x80,
    0x00,0x00,0xe4,0x80,0x03,0x00,0x00,0xa0,0x0e,0x00,0x00,0x02,0x00,0x08,0x01,0x80,
    0x00,0x00,0x00,0x80,0x0e,0x00,0x00,0x02,0x00,0x08,0x02,0x80,0x00,0x00,0x55,0x80,
    0x0e,0x00,0x00,0x02,0x00,0x08,0x04,0x80,0x00,0x00,0xaa,0x80,0x01,0x00,0x00,0x02,
    0x00,0x08,0x08,0x80,0x01,0x00,0x55,0xa0,0xff,0xff,0x00,0x00
};
static void setup(unsigned scale,unsigned color)
{
    setenv("UT3_FSR1","1",1);setenv("UT3_ANTIALIAS","1",1);
    memset(&device,0,sizeof device);memset(&constants,0,sizeof constants);constants.data=&device.st.constants;device.constants=&constants;
    backbuffer=(d3d_surface){.width=128,.height=64};depth=backbuffer;
    scene=(d3d_texture){.rtype=3,.usage=1,.width=128,.height=64};
    scene_decl=(d3d_decl){.count=2,.elements={{0,0,3,0,0,0},{0,16,1,0,5,0}}};
    device.backbuffer=device.rt[0]=&backbuffer;device.ds=&depth;
    original_shader=(d3d_shader){.pixel=1,.bytecode=(uint8_t *)scene_ps,.size=sizeof scene_ps};
    original_vs=(d3d_shader){.bytecode=(uint8_t *)identity_vs,.size=sizeof identity_vs};
    device.st.vs=&original_vs;
    device.st.textures[0]=&scene;device.st.decl=&scene_decl;device.st.ps=&original_shader;
    device.st.viewport[2]=128;device.st.viewport[3]=64;device.st.viewport_z[1]=1;
    device.st.rs[168]=15;device.st.rs[194]=color;device.st.ss[0][11]=color;
    device.st.rs[22]=1;device.st.rs[8]=3;
    record.up=(RhiUPRecord){{5,2,0,0,0,4,RHI_DRAW_UP_BIT,0},24,96,0,0};
    float uv=(float)scale/100;
    float vertices[]={-1,1,0,1,0,0,1,1,0,1,uv,0,-1,-1,0,1,0,uv,1,-1,0,1,uv,uv};
    memcpy(record.vertices,vertices,sizeof vertices);memcpy(GPTR(1024),vertices,sizeof vertices);
    memset(&postfx,0,sizeof postfx);issued=0;heap=8192;
}
int main(void)
{
    const unsigned scales[]={25,33,50,67,75,99,100};
    for(int backend=0;backend<2;++backend)for(unsigned color=0;color<2;++color)
    for(unsigned scale_index=0;scale_index<sizeof scales/sizeof *scales;++scale_index)for(choices=0;choices<7;++choices){
        if(choices==5)continue; /* one upscaler at most */
        unsigned scale=scales[scale_index];
        d3d_vk_active=backend;setup(scale,color);rhi_postfx_release_targets(NULL);rhi_postfx_configure(1);
        d3d_state before=device.st;d3d_surface *target=device.rt[0];
        int before_lookups=lookups;
        int handled=rhi_postfx_draw_record(&device,&record.up,sizeof record,rhi_postfx_choices());
        assert(lookups==before_lookups);
        if(!handled)sink(&device,&record.up,sizeof record);
        assert(handled==!!choices);assert(!memcmp(&before,&device.st,sizeof before));assert(device.rt[0]==target && device.ds==&depth);
        unsigned expected=choices?1+!!(choices&2)+2*!!(choices&1)+!!(choices&4):1;
        assert(issued==expected);struct Issue native[4];memcpy(native,issues,issued*sizeof *issues);
        if(choices){
            assert(native[0].read==color && native[0].write==color && !native[0].depth);
            for(unsigned i=1;i<issued;++i)assert(!native[i].read && !native[i].write && !native[i].depth && !native[i].alpha && native[i].mask==15);
            assert(native[0].alpha==0 && native[0].mask==15);
            /* Either upscaler takes the small scene and writes the whole output; SGSR1
             * does it in one pass from the bilinear sample. */
            assert((native[0].w==backbuffer.width)==(!(choices&5) || scale==100));
            assert(native[issued-1].w==backbuffer.width && native[issued-1].h==backbuffer.height);
            assert(native[issued-1].shader==((choices&4)?4u:(choices&1)?1u:2u));
            for(unsigned i=1;i<issued;++i)assert(native[i].filter==(native[i].shader==4?2u:1u));
            int allocated=allocations;assert(!rhi_postfx_draw_record(&device,&record.up,sizeof record,rhi_postfx_choices()));assert(allocations==allocated);
            /* Subsequent HUD is submitted once, with original shaders/state. */
            scene.usage=0;assert(!rhi_postfx_draw_record(&device,&record.up,sizeof record,rhi_postfx_choices()));scene.usage=1;
            rhi_postfx_present(0x200);assert(rhi_fx.frame_done);drain();assert(!rhi_fx.frame_done);
            unsigned old=issued;assert(rhi_postfx_draw_record(&device,&record.up,sizeof record,rhi_postfx_choices()));assert(issued==old+expected && allocations==allocated);
        }
        /* Independent legacy getters/decision, production FX pass code. */
        issued=0;rhi_postfx_configure(2);uint64_t mismatches=counts[RHI_POSTFX_MISMATCH];
        uint32_t args[]={5,2,1024,24},result=99;
        handled=void_postfx_draw(0x200,83,args,&result);if(!handled)sink(&device,&record.up,sizeof record);
        assert(issued==expected && counts[RHI_POSTFX_MISMATCH]==mismatches);
        assert(!memcmp(native,issues,expected*sizeof *issues));
        assert(!memcmp(&before,&device.st,sizeof before));
        /* Mode 0 does no comparison and takes the unchanged legacy decision. */
        uint64_t compares=counts[RHI_POSTFX_COMPARE];rhi_postfx_configure(0);postfx.frame_done=0;issued=0;
        handled=void_postfx_draw(0x200,83,args,&result);if(!handled)sink(&device,&record.up,sizeof record);
        assert(issued==expected && counts[RHI_POSTFX_COMPARE]==compares);
        assert(!memcmp(native,issues,expected*sizeof *issues));
    }
    /* AB14 checked logs: 1080x540 SceneColorTexture composite to 2160x1080
     * backbuffer at ScreenPercentage=50, with FSR1+FXAA before present. */
    d3d_vk_active=0;setup(100,1);backbuffer.width=2160;backbuffer.height=1080;
    depth.width=2160;depth.height=1080;scene.width=1080;scene.height=540;
    device.st.viewport[2]=2160;device.st.viewport[3]=1080;
    choices=3;rhi_fx.frame_done=0;rhi_postfx_release_targets(NULL);rhi_postfx_configure(1);
    RhiPostfxPlan device_plan;assert(rhi_postfx_plan(&device,&record.up,sizeof record,3,&device_plan));
    assert(device_plan.width==2160 && device_plan.height==1080 && device_plan.input_w==1080 && device_plan.input_h==540);
    assert(rhi_postfx_draw_record(&device,&record.up,sizeof record,3) && issued==4);
    struct Issue device_native[4];memcpy(device_native,issues,sizeof device_native);
    assert(device_native[0].w==1080 && device_native[0].h==540 && device_native[3].w==2160 && device_native[3].h==1080);
    issued=0;rhi_postfx_configure(2);uint64_t device_mismatches=counts[RHI_POSTFX_MISMATCH];
    uint32_t device_args[]={5,2,1024,24},device_result;
    assert(void_postfx_draw(0x200,83,device_args,&device_result));
    assert(issued==4 && !memcmp(device_native,issues,sizeof device_native));
    assert(counts[RHI_POSTFX_MISMATCH]==device_mismatches);
    assert(!rhi_postfx_plan(&device,&record.up,sizeof record,5,&device_plan)); /* both upscalers */
    /* Unknown shader families remain fail-closed despite the admitted xy mask. */
    /* 60 % of 2784x1264 as the game draws it: 1670x758 texels on 2783x1263 pixels.
     * The capture quad must reach the edges; a quad shorter than that is refused. */
    for(int backend=0;backend<2;++backend)for(choices=1;choices<5;choices+=choices==1?1:2){
        d3d_vk_active=backend;setup(60,1);rhi_postfx_release_targets(NULL);rhi_postfx_configure(1);
        backbuffer.width=depth.width=scene.width=2784;backbuffer.height=depth.height=scene.height=1264;
        device.st.viewport[2]=2784;device.st.viewport[3]=1264;
        float l=-1.00035918f,t=1.00079119f,r=.998922467f,b=-.997626543f,u=.599856317f,v=.599683583f;
        float cut[]={l,t,0,1,0,0,r,t,0,1,u,0,l,b,0,1,0,v,r,b,0,1,u,v};
        memcpy(record.vertices,cut,sizeof cut);
        assert(rhi_postfx_draw_record(&device,&record.up,sizeof record,choices));
        assert(issues[0].w==(choices==2?2784u:1670u) && issues[0].h==(choices==2?1264u:758u));
        assert(sunk[0]==1.f-1.f/2784 && sunk[1]==-1.f+1.f/1264);
        assert(!memcmp(record.vertices,cut,sizeof cut));
        rhi_fx.frame_done=0;r-=2*4.f/2784;cut[6]=cut[18]=r;memcpy(record.vertices,cut,sizeof cut);
        assert(!rhi_postfx_draw_record(&device,&record.up,sizeof record,choices));
    }
    d3d_vk_active=0;
    setup(50,1);rhi_postfx_configure(1);RhiPostfxPlan unknown_plan;
    original_vs.bytecode=(uint8_t *)unknown_vs;original_vs.size=sizeof unknown_vs;
    assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&unknown_plan));
    original_vs.bytecode=(uint8_t *)identity_vs;original_vs.size=sizeof identity_vs;
    rhi_trace_enabled=1;trace_line[0]=0;
    assert(rhi_postfx_plan(&device,&record.up,sizeof record,3,&unknown_plan));
    assert(strstr(trace_line,"[postfx-probe]") && strstr(trace_line,"ctab=1") && strstr(trace_line,"identity=1") && strstr(trace_line,"tex=128x64"));
    original_vs.bytecode=(uint8_t *)unknown_vs;original_vs.size=sizeof unknown_vs;trace_line[0]=0;
    assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&unknown_plan));
    assert(strstr(trace_line,"reject=shader_identity"));
    trace_line[0]=0;assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&unknown_plan));assert(!trace_line[0]);
    original_vs.bytecode=(uint8_t *)identity_vs;original_vs.size=sizeof identity_vs;
    scene_ps[212]^=1;trace_line[0]=0;assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&unknown_plan));
    assert(strstr(trace_line,"reject=ctab"));scene_ps[212]^=1;
    rhi_trace_enabled=0;
    scene_ps[212]^=1;
    assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&unknown_plan));
    scene_ps[212]^=1;
    assert(!queued);rhi_postfx_frame_pending=0;rhi_postfx_present(0x200);assert(!queued);
    rhi_postfx_configure(1);choices=3;assert(rhi_postfx_choices()==3);choices=0;
    rhi_fx.frame_done=1;rhi_postfx_present(0x200);assert(queued);drain();assert(!rhi_fx.frame_done);
    /* Both guest UP COM layouts are checked against the actual legacy body;
     * native records are independently laid out from rhi_commands.h. */
    for(unsigned primitive=4;primitive<=5;++primitive)for(unsigned index32=0;index32<2;++index32){
        setup(50,1);choices=3;rhi_postfx_release_targets(NULL);rhi_postfx_configure(1);
        uint32_t elements=primitive==4?6:4,unit=index32?4:2;
        uint8_t bytes[48+96+24]={0};RhiUPRecord *up=(RhiUPRecord *)bytes;
        *up=(RhiUPRecord){{primitive,2,0,0,0,4,RHI_DRAW_UP_BIT|RHI_DRAW_INDEXED_BIT,0},24,96,elements*unit,index32};
        memcpy(up+1,record.vertices,96);uint32_t indices[]={0,1,2,2,1,3};
        if(primitive==5)for(unsigned i=0;i<4;++i)indices[i]=i;
        for(unsigned i=0;i<elements;++i){memcpy(bytes+48+96+i*unit,&indices[i],unit);memcpy(GPTR(2048+i*unit),&indices[i],unit);}
        assert(rhi_postfx_draw_record(&device,up,48+96+elements*unit,3));
        struct Issue native[4];assert(issued==4);memcpy(native,issues,sizeof native);
        issued=0;rhi_postfx_configure(2);uint64_t old=counts[RHI_POSTFX_MISMATCH];
        uint32_t args[]={primitive,0,4,2,2048,index32?102u:101u,1024,24},result;
        assert(void_postfx_draw(0x200,84,args,&result));
        assert(issued==4 && !memcmp(native,issues,sizeof native) && counts[RHI_POSTFX_MISMATCH]==old);
    }
    setup(50,1);choices=3;rhi_postfx_configure(2);
    RhiPostfxPlan plan;assert(rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan));
    /* Decl/texture/pass guards; corrupt records never read past owned bytes. */
    scene.usage=0;assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan));scene.usage=1;
    device.rt[0]=&depth;assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan));device.rt[0]=&backbuffer;
    scene_decl.elements[1].offset=23;assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan));scene_decl.elements[1].offset=16;
    record.vertices[0]=NAN;assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan));record.vertices[0]=-1;
    assert(!rhi_postfx_plan(&device,&record.up,sizeof record-1,3,&plan));
    uint32_t args[]={5,2,1024,24},result;
    for(unsigned mutation=0;mutation<8;++mutation){
        setup(50,1);choices=3;rhi_postfx_configure(2);
        rhi_postfx_legacy_begin(0x200,83,args,3,0);assert(rhi_fx_qa.expected);
        uint64_t old=counts[RHI_POSTFX_MISMATCH];
        if(mutation==0)rhi_fx_qa.plan.count--;
        if(mutation==1)rhi_fx_qa.plan.pass[1]=0;
        if(mutation==2)rhi_fx_qa.plan.input_w++;
        if(mutation==3)rhi_fx_qa.plan.source=NULL;
        if(mutation==4)rhi_fx_qa.plan.srgb_read^=1;
        if(mutation==5)rhi_fx_qa.plan.srgb_write^=1;
        fault=mutation==6?9:0;
        assert(void_postfx_draw(0x200,83,args,&result));fault=0;
        /* Legacy end also detects bad handled result and restored fields. */
        if(mutation==7){rhi_postfx_legacy_begin(0x200,83,args,3,0);rhi_postfx_legacy_end(1);}
        assert(counts[RHI_POSTFX_MISMATCH]>old);
    }
    /* The old bbox heuristic accepts a degenerate partial quad. Native
     * triangle coverage rejects it and QA names only this expected difference. */
    setup(50,1);choices=3;rhi_postfx_configure(2);
    record.vertices[12]=record.vertices[0];record.vertices[13]=record.vertices[1];
    memcpy(GPTR(1024),record.vertices,sizeof record.vertices);
    assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan));
    uint64_t expected_before=counts[RHI_POSTFX_MISMATCH];
    assert(void_postfx_draw(0x200,83,args,&result));
    assert(counts[RHI_POSTFX_MISMATCH]==expected_before && counts[RHI_POSTFX_EXPECTED]==1);
    /* Failure restores typed state before the caller's original-draw fallback. */
    setup(50,1);rhi_postfx_release_targets(NULL);d3d_state before=device.st;
    fail_at=2;assert(!rhi_postfx_draw_record(&device,&record.up,sizeof record,3));fail_at=-1;
    assert(!memcmp(&before,&device.st,sizeof before) && device.rt[0]==&backbuffer && device.ds==&depth && !rhi_fx.frame_done);
    sink(&device,&record.up,sizeof record);assert(issues[issued-1].shader==3);
    /* Missing legacy passes must fail even when no trace is enabled. */
    rhi_postfx_legacy_begin(0x200,83,args,3,0);uint64_t old=counts[RHI_POSTFX_MISMATCH];rhi_postfx_legacy_end(1);assert(counts[RHI_POSTFX_MISMATCH]==old+1);
    rhi_postfx_configure(1);rhi_postfx_reset(0x200);assert(queued);drain();assert(!rhi_fx.texture[0]);
    assert(allocations==frees && counts[RHI_POSTFX_EXPECTED]==1);
    puts("PASS PFX1/RH18: device 1080x540->2160x1080 composite, TEXCOORD.xy, GLES/Vulkan, off/AA/FSR/SGSR/combined, mode-2 parity and trace");
}
