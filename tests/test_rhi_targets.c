void rhi_postfx_configure(int mode) { (void)mode; }
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <GLES3/gl32.h>
#include "rhi_commands.h"
int rhi_boot_native_enabled(void) { return 0; }
typedef void (*void_fn)(void);
typedef uint64_t RhiHandle;
typedef unsigned RhiRefKind;
static uint8_t memory[0x2000000];
#define GPTR(a) (memory + (a))
#define MEM32(a) (*(uint32_t *)GPTR(a))
#define RECOMP_RETADDR 0xffu
#define D3D_OK 0u
#define D3DPOOL_DEFAULT 0u
#define D3DUSAGE_DEPTHSTENCIL 2u
#define D3DUSAGE_RENDERTARGET 1u
#define D3DRTYPE_TEXTURE 3u
static uint32_t g_esp, g_ecx, g_eax;
#define ARG(i) MEM32(g_esp + 4 + 4*(i))
typedef struct { uint32_t guest; int refs; } void_com_object;
typedef struct { int stencil; } d3d_format;
typedef struct d3d_texture { void_com_object com; uint32_t rtype,width,height,depth,levels,usage,format,pool; } d3d_texture;
typedef struct d3d_surface { void_com_object com; uint32_t width,height; d3d_format *fmt; void_com_object *owner; uint32_t format,usage,pool,multisample,face,level; d3d_texture *container; } d3d_surface;
typedef struct { uint32_t viewport[4],scissor[4],rs[256]; float viewport_z[2]; void *textures[20]; } d3d_state;
typedef struct d3d_device { d3d_state st; d3d_surface *rt[4],*ds,*backbuffer; int fbo_dirty; } d3d_device;
static d3d_device device;
static d3d_format formats[2]={{0},{1}};
static d3d_surface color={{0x1000,1},8,8,NULL}, depth={{0x1100,1},8,8,&formats[1]};
static d3d_surface dedicated={{0x1300,1},8,8,NULL};
static d3d_texture owned_texture={{0x1200,1}}, source_texture={{0x1400,1}};
static int rhi_mode, fault, d3d_trace, rhi_trace_enabled;
static unsigned mode_reads, clear_events, original_creates, original_refs;
static uint64_t counts[RHI_TARGET_COUNTERS], rhi_mismatches[1], rhi_calls[1], rhi_native_calls[1];
enum { RHI_FB_RT }; static unsigned rhi_fallback_kind;
static int rhi_native_lossy_skip_enabled(void) { return 0; }
static void rhi_note_native_fallback(const char *reason) { (void)reason; }
#define RHI_RENDER_TARGET 0
#define RHI_TRACE_FALLBACK(...) ((void)0)
#define DIRTY(...) ((void)0)
void rhi_target_count(unsigned i) { ++counts[i]; }
static void void_log(const char *s,...) { if(strstr(s,"[trace] clear"))++clear_events; }
static void void_fatal(const char *s,...) { fprintf(stderr,"%s\n",s);abort(); }
static void rhi_return(uint32_t sp,uint32_t bytes,uint32_t result) { g_esp=sp+4+bytes;g_eax=result; }
static uint32_t heap=0x4000;
static uint32_t void_galloc(uint32_t n) { uint32_t a=heap;heap+=n;return a; }
static void void_gfree(uint32_t a) { (void)a; }
static void *registry[512];
static uint32_t aliases[512];
static uint64_t serial;
static RhiHandle rhi_refs_create(RhiRefKind k,uint32_t g,uint32_t ref,void *v,uint32_t n)
{ (void)k;(void)n;unsigned i=++serial;registry[i]=v;aliases[i]=g;assert(ref==g+12);return i; }
static RhiHandle rhi_refs_borrow(uint32_t ref,RhiRefKind k) {
    (void)k;for(unsigned i=1;i<=serial;++i)if(aliases[i] && (aliases[i]==ref || aliases[i]+12==ref))return i;return 0;
}
static void *rhi_refs_legacy(RhiHandle h,RhiRefKind k) { (void)k;return registry[h]; }
static void rhi_refs_retire(uint32_t ref,RhiRefKind k) { RhiHandle h=rhi_refs_borrow(ref,k);aliases[h]=0; }
static void rhi_refs_reclaim(RhiHandle h) { registry[h]=NULL; }
static void d3d_rt_call(void (*fn)(void *),const void *data,uint32_t size) { (void)size;fn((void *)data); }
static void *host_or_null(uint32_t guest) {
    if(guest==color.com.guest)return &color;
    if(guest==depth.com.guest)return &depth;
    if(guest==dedicated.com.guest)return &dedicated;
    if(guest==owned_texture.com.guest)return &owned_texture;
    if(guest==source_texture.com.guest)return &source_texture;
    return NULL;
}
static void_com_object *d3d_surface_owner(d3d_surface *s) { return s->owner?s->owner:&s->com; }
static void void_com_addref(void_com_object *o) { ++o->refs; }
static void void_com_release(void_com_object *o) { --o->refs; }
static int bind_surface(d3d_surface **slot,d3d_surface *s) { int change=*slot!=s;*slot=s;return change; }
static const d3d_format *d3d_format_find(uint32_t f) { (void)f;return &formats[0]; }
static d3d_surface *d3d_surface_new(d3d_device *d,uint32_t w,uint32_t h,uint32_t f,uint32_t u,uint32_t p,uint32_t m)
{ (void)d;color.width=w;color.height=h;color.format=f;color.usage=u;color.pool=p;color.multisample=m;color.container=NULL;color.owner=NULL;color.com.refs=1;return &color; }
static uint32_t last_face;
static uint32_t d3d_texture_surface(d3d_texture *t,uint32_t face,uint32_t level) {
    assert(!level);last_face=face;
    if(t==&owned_texture) { dedicated.owner=&t->com;dedicated.container=t;dedicated.face=face;return dedicated.com.guest; }
    color.owner=&t->com;color.container=t;color.face=face;return color.com.guest;
}
static d3d_texture *d3d_texture_new(d3d_device *d,uint32_t type,uint32_t w,uint32_t h,uint32_t depth_,uint32_t levels,uint32_t usage,uint32_t format,uint32_t pool) {
    (void)d;assert(type==D3DRTYPE_TEXTURE && depth_==1 && levels==1);
    owned_texture.rtype=type;owned_texture.width=w;owned_texture.height=h;owned_texture.depth=depth_;owned_texture.levels=levels;owned_texture.usage=usage;owned_texture.format=format;owned_texture.pool=pool;
    dedicated.format=format;dedicated.usage=usage;dedicated.pool=pool;dedicated.multisample=0;
    owned_texture.com.refs=1;dedicated.width=w;dedicated.height=h;return &owned_texture;
}
static uint32_t d3d_wrap_texture(d3d_texture *t) { return t->com.guest; }
static void_fn owned_destroy;
static uint32_t void_thunk(void_fn fn,const char *name) { free((void *)name);owned_destroy=fn;return 0x888; }
static void_fn void_dispatch_find(uint32_t pc) { assert(pc==0x888);return owned_destroy; }
static d3d_device *rhi_device(uint32_t rhi) { (void)rhi;return &device; }
static int d3d_trace_active(void) { return d3d_trace; }
static const char *rhi_trace_device_reason(uint32_t rhi) { (void)rhi;return "test"; }
static void api_set_texture(d3d_device *d,unsigned i,uint32_t tex) { assert(!tex);d->st.textures[i]=NULL; }
static void api_set_viewport(d3d_device *d,const uint32_t *vp) { memcpy(d->st.viewport,vp,16);memcpy(d->st.viewport_z,vp+4,8); }
/* VIEWPORT */
static void rhi_check(int w,const char *s,unsigned i,uint32_t have,uint32_t want)
{ (void)w;(void)s;(void)i;if(have!=want)++rhi_mismatches[0]; }
static void rhi_check_viewport(int w,const d3d_device *d,const uint32_t *v) {
    for(unsigned i=0;i<4;++i)rhi_check(w,"vp",i,d->st.viewport[i],v[i]);
    uint32_t z[2];memcpy(z,d->st.viewport_z,8);for(unsigned i=0;i<2;++i)rhi_check(w,"z",i,z[i],v[i+4]);
}
void sub_015970E0(void) {
    uint32_t sp=g_esp,c=ARG(0)?ARG(0)-12:MEM32(g_ecx+16),z=ARG(1)?ARG(1)-12:0;
    for(unsigned i=0;i<16;++i)device.st.textures[i]=NULL;
    device.rt[0]=host_or_null(MEM32(c+8));device.ds=z?host_or_null(MEM32(z+8)):NULL;
    set_default_viewport(&device,device.rt[0]);
    uint32_t v=MEM32(g_ecx+32);
    if(v && c==MEM32(g_ecx+16)) { device.st.viewport[2]=MEM32(v+16);device.st.viewport[3]=MEM32(v+20); }
    if(fault==1)++device.st.viewport[2];
    rhi_return(sp,8,0);
}
/* LIFTED_MODEL */
static RhiClearRecord submitted;
void d3d_gl_clear(d3d_device *d,uint32_t n,uint32_t rect,uint32_t flags,uint32_t c,float z,uint32_t stencil);
void sub_01597250(void) {
    uint32_t sp=g_esp,ptr=ARG(1),c=0;unsigned shifts[]={16,8,0,24};
    for(unsigned i=0;i<4;++i) { float v;memcpy(&v,GPTR(ptr+4*i),4);int channel=(int)(v*255.0f);if(channel<0)channel=0;if(channel>255)channel=255;c|=(unsigned)channel<<shifts[i]; }
    float z;uint32_t bits=ARG(3);memcpy(&z,&bits,4);
    d3d_gl_clear(&device,0,0,(ARG(0)?1:0)|(ARG(2)?2:0)|(ARG(4)?4:0),c^(fault==2),z,ARG(5));rhi_return(sp,24,0);
}
void *rhi_token_lookup(uint32_t guest) { (void)guest; return NULL; }
int rhi_token_owns(const void_com_object *object) { (void)object; return 0; }
uint32_t rhi_token_release(void_com_object *object) { (void)object; abort(); return 0; }
/* PRODUCER */

/* Software GL driver: compare resulting attachments, not API spelling. */
static uint32_t pixels[4][8][8], stencil_pixels[8][8];
static float depth_pixels[8][8];
static GLfloat clear_color[4], clear_depth;
static GLint clear_stencil;
static unsigned api_clear, api_clear_buffer;
static int sx,sy,sw,sh,scissored,raster_state_valid;
static unsigned color_mask[4],stencil_mask,depth_mask;
static unsigned area_color(float const *c) {
    return (unsigned)(c[0]*255+.5f)<<16 | (unsigned)(c[1]*255+.5f)<<8 | (unsigned)(c[2]*255+.5f) | (unsigned)(c[3]*255+.5f)<<24;
}
static void paint(unsigned slot,int kind,const float *c,float z,unsigned stencil) {
    for(int y=0;y<8;++y)for(int x=0;x<8;++x)if(!scissored || (x>=sx && y>=sy && x<sx+sw && y<sy+sh)) {
        if(kind&1) { assert(color_mask[slot]==15);pixels[slot][y][x]=area_color(c); }
        if(kind&2) { assert(depth_mask);depth_pixels[y][x]=z; }
        if(kind&4) { assert(stencil_mask==255);stencil_pixels[y][x]=stencil&255; }
    }
}
GL_APICALL void GL_APIENTRY glColorMask(GLboolean r,GLboolean g,GLboolean b,GLboolean a) { for(unsigned i=0;i<4;++i)color_mask[i]=r|(g<<1)|(b<<2)|(a<<3); }
GL_APICALL void GL_APIENTRY glColorMaski(GLuint i,GLboolean r,GLboolean g,GLboolean b,GLboolean a) { color_mask[i]=r|(g<<1)|(b<<2)|(a<<3); }
GL_APICALL void GL_APIENTRY glDepthMask(GLboolean m) { depth_mask=m; }
GL_APICALL void GL_APIENTRY glStencilMask(GLuint m) { stencil_mask=m; }
GL_APICALL void GL_APIENTRY glClearColor(GLfloat r,GLfloat g,GLfloat b,GLfloat a) { clear_color[0]=r;clear_color[1]=g;clear_color[2]=b;clear_color[3]=a; }
GL_APICALL void GL_APIENTRY glClearDepthf(GLfloat z) { clear_depth=z; }
GL_APICALL void GL_APIENTRY glClearStencil(GLint s) { clear_stencil=s; }
GL_APICALL void GL_APIENTRY glEnable(GLenum e) { assert(e==GL_SCISSOR_TEST);scissored=1; }
GL_APICALL void GL_APIENTRY glDisable(GLenum e) { assert(e==GL_SCISSOR_TEST);scissored=0; }
GL_APICALL void GL_APIENTRY glClear(GLbitfield mask) {
    ++api_clear;
    if(mask&GL_COLOR_BUFFER_BIT)for(unsigned i=0;i<4;++i)if(device.rt[i])paint(i,1,clear_color,0,0);
    paint(0,((mask&GL_DEPTH_BUFFER_BIT)?2:0)|((mask&GL_STENCIL_BUFFER_BIT)?4:0),NULL,clear_depth,clear_stencil);
}
GL_APICALL void GL_APIENTRY glClearBufferfv(GLenum b,GLint slot,const GLfloat *v) { ++api_clear_buffer; paint(slot,b==GL_COLOR?1:2,v,*v,0); }
GL_APICALL void GL_APIENTRY glClearBufferiv(GLenum b,GLint slot,const GLint *v) { ++api_clear_buffer; assert(b==GL_STENCIL);paint(slot,4,NULL,0,*v); }
GL_APICALL void GL_APIENTRY glClearBufferfi(GLenum b,GLint slot,GLfloat z,GLint s) { ++api_clear_buffer; assert(b==GL_DEPTH_STENCIL);paint(slot,6,NULL,z,s); }
static void ui_scissor(d3d_device *d,int x,int y,int w,int h) { (void)d;sx=x;sy=y;sw=w;sh=h; }
static void d3d_gl_bind_targets(d3d_device *d) { (void)d; }
static int tracing(d3d_device *d) { (void)d;return d3d_trace; }
static int d3d_vk_active;
static void d3d_vk_clear(d3d_device *d,uint32_t n,const int32_t *r,uint32_t f,uint32_t c,float z,uint32_t s) { (void)d;(void)n;(void)r;(void)f;(void)c;(void)z;(void)s;abort(); }
/* LEGACY_GL */
/* NATIVE_GL */
static d3d_device render_device,pending_state;
#define RDEV (&render_device)
static struct { void (*consume)(void *); d3d_device state; _Alignas(16) uint8_t data[128]; } commands[16];
static unsigned command_count;
static void d3d_rt_sync_state(d3d_device *d) { pending_state=*d; }
static void *d3d_rt_begin(void (*consume)(void *),uint32_t bytes) {
    assert(command_count<16 && bytes<=sizeof commands[0].data);
    commands[command_count].consume=consume;commands[command_count].state=pending_state;return commands[command_count].data;
}
static void d3d_rt_commit(void) { submitted=*(RhiClearRecord *)commands[command_count++].data; }
int rhi_vk_clear_record(d3d_device *d,const RhiClearRecord *a,const int32_t *r) { (void)d;(void)a;(void)r;abort(); }
static void drain(void) {
    for(unsigned i=0;i<command_count;++i) { render_device=commands[i].state;commands[i].consume(commands[i].data); }
    command_count=0;
}
/* QUEUE */
static void prepare(uint32_t a,uint32_t b) { g_esp=0x200;g_ecx=0x300;ARG(0)=a;ARG(1)=b; }
int main(void) {
    uint32_t c=0x600,z=0x700;MEM32(c+8)=color.com.guest;MEM32(z+8)=depth.com.guest;
    MEM32(g_ecx+16)=c;MEM32(0x310)=c;MEM32(0x17527a4)=0x437f0000;
    for(unsigned mode=1;mode<=2;++mode) {
        rhi_mode=mode;prepare(c+12,z+12);device.st.viewport[2]=1;device.st.scissor[2]=1;
        device.st.textures[3]=&color;rhi_set_render_target();assert(device.rt[0]==&color && device.ds==&depth);
        assert(device.st.viewport[2]==8 && device.st.scissor[2]==8 && !device.st.textures[3]);
        prepare(c+12,0);rhi_set_render_target();assert(!device.ds);
        prepare(0,0);rhi_set_render_target();assert(device.rt[0]==&color);
    }
    assert(!counts[RHI_TARGET_MISMATCH]);fault=1;prepare(c+12,0);rhi_set_render_target();assert(counts[RHI_TARGET_MISMATCH]);fault=0;
    RhiSurface *compare_view=rhi_surface_adopt(c+12,0);compare_view->surface=&depth;
    uint64_t before_view=counts[RHI_TARGET_MISMATCH];prepare(c+12,0);rhi_set_render_target();
    assert(counts[RHI_TARGET_MISMATCH]>before_view);compare_view->surface=&color;
    /* Native wrapper allocation, aliases, observable refs, retirement/reuse. */
    rhi_mode=1;uint32_t ref=rhi_surface_wrap(&color,0,0,0);assert(rhi_surface_find(ref)==rhi_surface_find(ref-12));
    prepare(ref,0);rhi_target_addref();assert(MEM32(ref-8)==2);
    prepare(ref,0);rhi_target_refcount();assert(g_eax==2);
    prepare(ref,0);rhi_target_release();assert(MEM32(ref-8)==1);
    prepare(ref,0);rhi_target_release();assert(!rhi_surface_find(ref));
    /* Native +070/+074: alias and dedicated resolve views retain both the
     * original source wrapper and the one backend owner, with exact fields. */
    uint32_t source=0x900,out=0xa00;MEM32(source+4)=1;MEM32(source+8)=source_texture.com.guest;
    MEM32(0x1d19f40+36*2)=1;
    for(unsigned cube=0;cube<2;++cube)for(unsigned separate=0;separate<2;++separate) {
        prepare(out,8);ARG(2)=cube?2:8;ARG(3)=cube?source+12:2;ARG(4)=cube?4:source+12;ARG(5)=separate;ARG(6)=0;
        if(cube)rhi_target_createcube();else rhi_target_create2d();
        uint32_t view=MEM32(out),base=view-12;assert(g_eax==out && g_esp==0x220);
        assert(rhi_surface_find(view)->surface==(separate?&dedicated:&color));
        /* 0158B990 / 01594430 / 015944C0, four literal guest fields. */
        assert(MEM32(base+12)==(cube?0:source));
        assert(MEM32(base+16)==(cube?source:0));
        assert(MEM32(base+20)==(separate?MEM32(base+20):cube?0:source));
        assert(MEM32(base+24)==(cube && !separate?source:0));
        assert(MEM32(source+4)==(separate?2u:3u));
        if(!separate)assert(last_face==(cube?4:0));
        else { uint32_t child=MEM32(base+20);assert(child && MEM32(child+4)==1 && MEM32(child+8)==owned_texture.com.guest && !MEM32(child+12));assert(owned_texture.com.refs==2); }
        prepare(view,0);rhi_target_release();assert(!rhi_surface_find(view) && MEM32(source+4)==1);
        if(separate)assert(!owned_texture.com.refs);
    }
    for(unsigned mode=1;mode<=2;++mode) {
        float c4[]={.2f,.4f,.6f,1};memcpy(GPTR(0x800),c4,16);
        rhi_mode=mode;rhi_target_configure(mode);prepare(1,0x800);ARG(2)=1;ARG(3)=0x3f000000;ARG(4)=1;ARG(5)=0x123;
        rhi_target_clear();assert(submitted.flags==7 && submitted.color==0xff336699 && submitted.z==.5f && submitted.stencil==0x123);
    }
    uint64_t mismatches=counts[RHI_TARGET_MISMATCH];fault=2;prepare(1,0x800);ARG(2)=0;ARG(3)=0;ARG(4)=0;ARG(5)=0;
    rhi_target_clear();assert(counts[RHI_TARGET_MISMATCH]>mismatches);fault=0;
    drain();
    /* Production clear publication owns rect bytes, state and mode until the
     * consumer runs; mutating guest memory or rhi-flip cannot change them. */
    for(unsigned mode=0;mode<=2;++mode) {
        memset(pixels,0,sizeof pixels);device.rt[0]=&color;set_default_viewport(&device,&color);device.st.rs[174]=0;
        int32_t one[]={1,1,3,3};memcpy(GPTR(0xb00),one,sizeof one);rhi_mode=mode;rhi_target_configure(mode);
        d3d_gl_clear(&device,1,0xb00,1,0xff123456,.5f,0);
        assert(submitted.native==(mode==1));memset(GPTR(0xb00),0,sizeof one);device.st.viewport[2]=0;rhi_mode=0;
        drain();assert(pixels[0][1][1]==0xff123456 && !pixels[0][0][0] && !pixels[0][3][3]);
    }
    /* All independent flag combinations, MRT, no stencil, scissor/viewport
     * intersection, full/empty/overlapping/offscreen rects, sRGB state, masks. */
    const int32_t rects[]={-2,-2,4,5, 3,3,7,9, 20,20,30,30};
    device.rt[0]=device.rt[1]=&color;device.ds=&depth;
    for(unsigned flags=0;flags<8;++flags)for(unsigned shape=0;shape<4;++shape)for(unsigned st=0;st<2;++st) {
        device.ds=shape==3?NULL:&depth;depth.fmt=&formats[st];
        set_default_viewport(&device,&color);device.st.rs[174]=shape&1;device.st.rs[194]=shape&1;
        device.st.viewport[0]=1;device.st.viewport[1]=2;device.st.viewport[2]=5;device.st.viewport[3]=5;
        device.st.scissor[0]=3;device.st.scissor[1]=1;device.st.scissor[2]=4;device.st.scissor[3]=4;
        RhiClearRecord a={shape==2?3:0,flags,0x9a123456,0x123,.25f,1};
        memset(pixels,0,sizeof pixels);memset(depth_pixels,0,sizeof depth_pixels);memset(stencil_pixels,0,sizeof stencil_pixels);
        memset(color_mask,0,sizeof color_mask);depth_mask=stencil_mask=0;
        d3d_gl_clear_rects(&device,a.count,rects,a.flags,a.color,a.z,a.stencil);
        uint32_t expected_pixels[4][8][8],expected_stencil[8][8];float expected_depth[8][8];
        memcpy(expected_pixels,pixels,sizeof pixels);memcpy(expected_stencil,stencil_pixels,sizeof stencil_pixels);memcpy(expected_depth,depth_pixels,sizeof depth_pixels);
        memset(pixels,0,sizeof pixels);memset(depth_pixels,0,sizeof depth_pixels);memset(stencil_pixels,0,sizeof stencil_pixels);
        memset(color_mask,0,sizeof color_mask);depth_mask=stencil_mask=0;
        rhi_gl_clear_record(&device,&a,rects);
        assert(!memcmp(expected_pixels,pixels,sizeof pixels));assert(!memcmp(expected_stencil,stencil_pixels,sizeof stencil_pixels));assert(!memcmp(expected_depth,depth_pixels,sizeof depth_pixels));
    }
    /* Full-attachment multi-plane clears are one glClear. Sub-rects and one plane stay on glClearBuffer. */
    depth.fmt=&formats[1];device.rt[0]=&color;device.rt[1]=device.rt[2]=device.rt[3]=NULL;device.ds=&depth;
    set_default_viewport(&device,&color);device.st.rs[174]=0;
    RhiClearRecord full={0,7,0xff112233,0x45,.25f,1};
    uint32_t exp_px[4][8][8],exp_st[8][8];float exp_z[8][8];unsigned exp_mask[4],exp_depth,exp_stencil;
    memset(pixels,0,sizeof pixels);memset(depth_pixels,0,sizeof depth_pixels);memset(stencil_pixels,0,sizeof stencil_pixels);
    memset(color_mask,0,sizeof color_mask);depth_mask=stencil_mask=0;
    d3d_gl_clear_rects(&device,0,NULL,full.flags,full.color,full.z,full.stencil);
    memcpy(exp_px,pixels,sizeof pixels);memcpy(exp_st,stencil_pixels,sizeof stencil_pixels);memcpy(exp_z,depth_pixels,sizeof depth_pixels);
    memcpy(exp_mask,color_mask,sizeof color_mask);exp_depth=depth_mask;exp_stencil=stencil_mask;
    assert(!scissored && !raster_state_valid && exp_mask[0]==15 && exp_depth && exp_stencil==255);
    memset(pixels,0,sizeof pixels);memset(depth_pixels,0,sizeof depth_pixels);memset(stencil_pixels,0,sizeof stencil_pixels);
    memset(color_mask,0,sizeof color_mask);depth_mask=stencil_mask=0;api_clear=api_clear_buffer=0;
    rhi_gl_clear_record(&device,&full,NULL);
    assert(api_clear==1 && api_clear_buffer==0 && "GOPT full clear");
    assert(!memcmp(pixels,exp_px,sizeof pixels) && !memcmp(stencil_pixels,exp_st,sizeof stencil_pixels) && !memcmp(depth_pixels,exp_z,sizeof depth_pixels));
    assert(!memcmp(color_mask,exp_mask,sizeof color_mask) && depth_mask==exp_depth && stencil_mask==exp_stencil);
    assert(!scissored && !raster_state_valid);
    int32_t sub[]={1,1,3,3};
    RhiClearRecord part={1,7,0xff112233,0x45,.25f,1};
    memset(pixels,0,sizeof pixels);memset(depth_pixels,0,sizeof depth_pixels);memset(stencil_pixels,0,sizeof stencil_pixels);
    d3d_gl_clear_rects(&device,1,sub,part.flags,part.color,part.z,part.stencil);
    memcpy(exp_px,pixels,sizeof pixels);memcpy(exp_st,stencil_pixels,sizeof stencil_pixels);memcpy(exp_z,depth_pixels,sizeof depth_pixels);
    memset(pixels,0,sizeof pixels);memset(depth_pixels,0,sizeof depth_pixels);memset(stencil_pixels,0,sizeof stencil_pixels);
    memset(color_mask,0,sizeof color_mask);depth_mask=stencil_mask=0;api_clear=api_clear_buffer=0;
    rhi_gl_clear_record(&device,&part,sub);
    assert(api_clear==0 && api_clear_buffer>0 && "GOPT sub-rect");
    assert(!memcmp(pixels,exp_px,sizeof pixels) && !memcmp(stencil_pixels,exp_st,sizeof stencil_pixels) && !memcmp(depth_pixels,exp_z,sizeof depth_pixels));
    assert(!scissored && !raster_state_valid);
    for(unsigned plane=1;plane<=4;plane<<=1) {
        RhiClearRecord one={0,plane,0xff112233,0x45,.25f,1};
        memset(pixels,0,sizeof pixels);memset(depth_pixels,0,sizeof depth_pixels);memset(stencil_pixels,0,sizeof stencil_pixels);
        d3d_gl_clear_rects(&device,0,NULL,one.flags,one.color,one.z,one.stencil);
        memcpy(exp_px,pixels,sizeof pixels);memcpy(exp_st,stencil_pixels,sizeof stencil_pixels);memcpy(exp_z,depth_pixels,sizeof depth_pixels);
        memset(pixels,0,sizeof pixels);memset(depth_pixels,0,sizeof depth_pixels);memset(stencil_pixels,0,sizeof stencil_pixels);
        api_clear=api_clear_buffer=0;
        rhi_gl_clear_record(&device,&one,NULL);
        assert(api_clear==0 && api_clear_buffer>0 && "GOPT single plane");
        assert(!memcmp(pixels,exp_px,sizeof pixels) && !memcmp(stencil_pixels,exp_st,sizeof stencil_pixels) && !memcmp(depth_pixels,exp_z,sizeof depth_pixels));
    }
    device.st.rs[174]=1;device.st.scissor[0]=device.st.scissor[1]=1;device.st.scissor[2]=device.st.scissor[3]=4;
    api_clear=api_clear_buffer=0;rhi_gl_clear_record(&device,&full,NULL);
    assert(api_clear==0 && api_clear_buffer>0 && "GOPT scissor");
    device.st.scissor[0]=device.st.scissor[1]=0;device.st.scissor[2]=device.st.scissor[3]=8;
    api_clear=api_clear_buffer=0;rhi_gl_clear_record(&device,&full,NULL);
    assert(api_clear==1 && api_clear_buffer==0 && "GOPT scissor covers");
    RhiClearRecord none={0,0,0,0,0,1};api_clear=api_clear_buffer=0;rhi_gl_clear_record(&device,&none,NULL);
    assert(api_clear==0 && api_clear_buffer==0 && "GOPT no plane");
    puts("RH14 producer/GL parity and injected mismatch: PASS");return 0;
}
