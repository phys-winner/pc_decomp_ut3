#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <pthread.h>
#include <math.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <vulkan/vulkan.h>
#include "rhi_context.h"
#include "rhi_commands.h"
#include "../texconv/ut3tx.h"
int rhi_boot_native_enabled(void) { return 0; }
typedef void (*void_fn)(void);
static uint8_t memory[0x4000000];
#define GPTR(a) ((void *)(memory + (uint32_t)(a)))
#define MEM32(a) (*(uint32_t *)GPTR(a))
#define MEM16(a) (*(uint16_t *)GPTR(a))
#define MEM8(a) (*(uint8_t *)GPTR(a))
static uint32_t g_esp,g_eax,g_ecx,g_cur_func;
#define ARG(a) MEM32(g_esp + 4 + 4*(a))
#define RECOMP_RETADDR 0xffu
#define PUSH32(sp,v) do { (sp)-=4; MEM32(sp)=(v); } while (0)
#define VLOG(...) ((void)0)
#define RHI_TRACE_EVENT(...) ((void)0)
#define VOID_PERF_TEXTURE 0
/* TYPES */
#define COM_TODO(prefix,name) static void prefix##_##name(void) { abort(); }
typedef struct { d3d_texture t; int has_gl; const d3d_native_format *rt_native; uint32_t rt_lod; void *vk; } d3d_texture_rt;
typedef struct { d3d_surface s; int has_gl; void *vk; } d3d_surface_rt;
#define TEX_RT(t) ((d3d_texture_rt *)(t))
#define SURF_RT(t) ((d3d_surface_rt *)(t))
typedef struct { void *textures[20], *streams[16], *indices, *decl, *vs, *ps; } d3d_state;
typedef struct { d3d_state state; uint32_t rec_tex[20]; } d3d_stateblock;
struct d3d_device { void_com_object com; d3d_state st; d3d_stateblock *recording; };
static d3d_device device;
static int rhi_mode, rhi_trace_enabled=1, d3d_vk_active;
static unsigned fr12_mode_work, fr12_resolves, fr12_fault;
static struct { int astc_ldr; } d3d_gl_limits;
static uint32_t heap=0x10000;
static uint32_t void_galloc(uint32_t size) { uint32_t a=heap;heap+=(size+31)&~31u;assert(heap<0x1b00000);memset(GPTR(a),0,size);return a; }
static void void_gfree(uint32_t a) { if(a)memset(GPTR(a),0xdd,16); }
static void void_log(const char *fmt,...) { (void)fmt; }
static _Noreturn void void_fatal(const char *fmt,...) { fprintf(stderr,"%s\n",fmt);abort(); }
static void void_lift_trap(uint32_t a,const char *s) { (void)a;void_fatal("%s",s); }
static int void_vm_readable(uint32_t a,uint32_t n) { return a && (uint64_t)a+n<sizeof memory; }
static void_fn thunks[256]; static unsigned nthunk;
static uint32_t void_thunk(void_fn fn,const char *name) { free((void *)name);thunks[++nthunk]=fn;return 0x1000+4*nthunk; }
static void_fn void_dispatch_find(uint32_t va);
static uint32_t void_call_guest(uint32_t va,int n,const uint32_t *args,int stdcall) {
    (void)stdcall;uint32_t save=g_esp;g_esp=0x3f00000;
    for(int i=0;i<n;++i) { MEM32(g_esp+4+4*i)=args[i]; }
    void_dispatch_find(va)();g_esp=save;return g_eax;
}
static void rhi_return(uint32_t sp,uint32_t pop,uint32_t value) { g_esp=sp+4+pop;g_eax=value; }
/* COM */
static void *host_or_null(uint32_t va) { return va?void_com_host(va):NULL; }
static void bind_ref(void **slot,void *obj) { if(obj)void_com_addref(obj);void *old=*slot;*slot=obj;if(old)void_com_release(old); }
static void d3d_ref_set(void **slot,void *obj) { bind_ref(slot,obj); }
static int sampler_slot(uint32_t slot) { return slot<16?(int)slot:slot>=257&&slot<=260?(int)slot-241:-1; }
static uint32_t bound_texture[20];
static void d3d_rhi_invalidate_state(void) {}
#define DIRTY(...) ((void)0)
/* Deterministic ordered queue, delayed consumers, copied argument bytes. */
typedef void (*d3d_rt_fn)(void *);
static struct { d3d_rt_fn fn; void *args; } queue[2048];
static unsigned qcount;
static void *d3d_rt_begin(d3d_rt_fn fn,uint32_t bytes) { assert(qcount<2048);queue[qcount].fn=fn;return queue[qcount].args=calloc(1,bytes); }
static void d3d_rt_commit(void) { ++qcount; }
static void d3d_rt_call(d3d_rt_fn fn,const void *args,uint32_t size) { memcpy(d3d_rt_begin(fn,size),args,size);d3d_rt_commit(); }
static int d3d_rt_executing(void) { return 0; }
static void drain(void) { for(unsigned i=0;i<qcount;++i){queue[i].fn(queue[i].args);free(queue[i].args);}qcount=0; }
static uint64_t void_perf_now_ns(void) { return 0; }
static void void_perf_add(unsigned kind,uint64_t time,uint64_t bytes) { (void)kind;(void)time;(void)bytes; }
static void d3d_gl_forget_surface(d3d_surface *s) { (void)s; }
static void d3d_gl_forget_texture(GLuint g) { (void)g; }
static void d3d_gl_upload_unit(void) {}
static void d3d_gl_read_surface(d3d_surface *s,uint32_t mem,uint32_t pitch) { memset(GPTR(mem),0x6a,pitch*s->height); }
static int d3d_gl_read_rgba(d3d_surface *s,const uint32_t *rect,float *out) { (void)s;(void)rect;(void)out;return 0; }
static void d3d_format_decode(const d3d_format *f,const uint8_t *b,uint32_t w,uint32_t h,uint32_t p,float *out) { (void)f;(void)b;(void)w;(void)h;(void)p;(void)out; }
static int d3d_format_encode(uint32_t f,const float *s,uint32_t w,uint8_t *d) { (void)f;(void)s;(void)w;(void)d;return 1; }
static int d3d_vk_native_texture(const d3d_native_format *n) { return !!n; }
static int raw_bc;
static int d3d_vk_original_texture(const d3d_format *f) { return raw_bc && f->block_bytes; }
static void d3d_vk_surface_create(d3d_surface *s) { (void)s; }
static void d3d_vk_surface_free(d3d_surface *s) { (void)s; }
typedef struct { VkFormat format; unsigned id; } vk_image;
typedef struct { vk_image *image; unsigned level, face; } vk_attachment;
static unsigned vk_next=1;
static uint8_t vk_pixels[1024][4096]; static unsigned vk_bytes[1024];
static VkFormat vk_bc_of(const d3d_format *f) { (void)f;return VK_FORMAT_BC1_RGBA_UNORM_BLOCK; }
static void vk_upload(vk_attachment a,uint32_t x,uint32_t y,VkExtent3D e,const void *data,size_t bytes) {
    (void)x;(void)y;(void)e;assert(bytes<=4096);memcpy(vk_pixels[a.image->id],data,bytes);vk_bytes[a.image->id]=bytes;
}
/* VK_UPLOAD_KERNEL */
static void d3d_vk_texture_create(d3d_texture *t) { vk_image *i=calloc(1,sizeof *i);i->id=vk_next++;i->format=raw_bc && t->fmt->block_bytes?VK_FORMAT_BC1_RGBA_UNORM_BLOCK:VK_FORMAT_R8G8B8A8_UNORM;TEX_RT(t)->vk=i;assert(vk_next<1024); }
static void d3d_vk_texture_free(d3d_texture *t) { free(TEX_RT(t)->vk); }
static void d3d_vk_mips(d3d_texture *t) { (void)t; }
static void d3d_vk_upload_surface(d3d_surface *s,uint32_t x,uint32_t y,uint32_t w,uint32_t h,const uint8_t *data,uint32_t pitch) { (void)s;(void)x;(void)y;(void)w;(void)h;(void)data;(void)pitch; }
static void d3d_vk_upload_native(d3d_texture *t,uint32_t face,uint32_t l,uint32_t w,uint32_t h,const void *data,uint32_t size) { (void)t;(void)face;(void)l;(void)w;(void)h;(void)data;(void)size; }
static void d3d_vk_upload_texture(d3d_texture *t,uint32_t face,uint32_t l,uint32_t x,uint32_t y,uint32_t w,uint32_t h,const uint8_t *data,uint32_t pitch) {
    uint32_t depth=t->depth>>l;if(!depth)depth=1;
    vk_upload_guest((vk_attachment){TEX_RT(t)->vk,l,face},t->fmt,t->usage,x,y,(VkExtent3D){w,h,depth},data,pitch);
}

static int cache_hit;
static utx_entry cached;
static uint8_t cache_raw[256], cache_encoded[256];
static const utx_entry *void_texture_cache_find(uint32_t f,uint32_t w,uint32_t h,uint32_t l,const uint8_t *d,uint32_t p) { (void)f;(void)w;(void)h;(void)l;(void)d;(void)p;return cache_hit?&cached:NULL; }
static const uint8_t *void_texture_cache_raw(const utx_entry *e) { (void)e;return cache_raw; }
static const uint8_t *void_texture_cache_data(const utx_entry *e) { (void)e;return cache_encoded; }
static void void_texture_cache_prefault(const uint8_t *d,size_t size) { (void)d;(void)size; }
static unsigned next_gl=1, bound_gl, uploads, generated_mips, last_volume_depth, storage_calls;
static GLenum last_storage_internal;
static int last_upload_compressed;
static uint8_t pixels[1024][4096];
static unsigned pixel_bytes[1024];
GL_APICALL void GL_APIENTRY glGenTextures(GLsizei n,GLuint *out) { while(n--)*out++=next_gl++;assert(next_gl<1024); }
GL_APICALL void GL_APIENTRY glDeleteTextures(GLsizei n,const GLuint *g) { (void)n;(void)g; }
GL_APICALL void GL_APIENTRY glBindTexture(GLenum target,GLuint g) { (void)target;bound_gl=g; }
GL_APICALL void GL_APIENTRY glTexStorage2D(GLenum t,GLsizei l,GLenum f,GLsizei w,GLsizei h) { (void)t;(void)l;(void)w;(void)h; last_storage_internal=f; ++storage_calls; }
GL_APICALL void GL_APIENTRY glTexStorage3D(GLenum t,GLsizei l,GLenum f,GLsizei w,GLsizei h,GLsizei d) { (void)t;(void)l;(void)f;(void)w;(void)h;(void)d; }
GL_APICALL void GL_APIENTRY glTexParameteri(GLenum t,GLenum p,GLint v) { (void)t;(void)p;(void)v; }
GL_APICALL GLenum GL_APIENTRY glGetError(void) { return 0; }
GL_APICALL void GL_APIENTRY glPixelStorei(GLenum p,GLint v) { (void)p;(void)v; }
GL_APICALL void GL_APIENTRY glGenerateMipmap(GLenum t) { (void)t;++generated_mips; }
static unsigned texel_bytes(GLenum f,GLenum ty) {
    unsigned b=f==GL_RED || f==GL_DEPTH_COMPONENT?1:f==GL_RG?2:f==GL_RGB?3:4;
    if(ty==GL_FLOAT || ty==GL_UNSIGNED_INT)b*=4;
    if(ty==GL_UNSIGNED_SHORT)b*=2;
    if(ty==GL_UNSIGNED_INT_24_8)b=4;
    return b;
}
GL_APICALL void GL_APIENTRY glTexSubImage2D(GLenum t,GLint l,GLint x,GLint y,GLsizei w,GLsizei h,GLenum f,GLenum ty,const void *data) {
    (void)t;(void)l;(void)x;(void)y;
    unsigned n=w*h*texel_bytes(f,ty);assert(n<=4096);memcpy(pixels[bound_gl],data,n);pixel_bytes[bound_gl]=n;++uploads; last_upload_compressed=0;
}
GL_APICALL void GL_APIENTRY glTexSubImage3D(GLenum t,GLint l,GLint x,GLint y,GLint z,GLsizei w,GLsizei h,GLsizei d,GLenum f,GLenum ty,const void *data) {
    (void)t;(void)l;(void)x;(void)y;
    unsigned slice=w*h*texel_bytes(f,ty);
    assert((z+d)*slice<=4096);
    memcpy(pixels[bound_gl]+z*slice,data,d*slice);
    pixel_bytes[bound_gl]=(z+d)*slice;
    last_volume_depth=d;
    ++uploads;
}
GL_APICALL void GL_APIENTRY glCompressedTexSubImage2D(GLenum t,GLint l,GLint x,GLint y,GLsizei w,GLsizei h,GLenum f,GLsizei n,const void *data) {
    (void)t;(void)l;(void)x;(void)y;(void)w;(void)h;(void)f;memcpy(pixels[bound_gl],data,n);pixel_bytes[bound_gl]=n;++uploads; last_upload_compressed=1;
}
/* FORMATS */
void d3d_texture_upload_level(d3d_texture *,uint32_t,uint32_t,const uint8_t *,uint32_t);
void d3d_texture_upload_rect(d3d_texture *,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,const uint8_t *,uint32_t);
void d3d_texture_upload_native(d3d_texture *,uint32_t,uint32_t,const uint8_t *,uint32_t);
uint32_t d3d_wrap_texture(d3d_texture *);
int rhi_token_active(void) { return 0; }
void *rhi_token_lookup(uint32_t guest) { (void)guest; return NULL; }
int rhi_token_owns(const void_com_object *object) { (void)object; return 0; }
uint32_t rhi_token_publish(void_com_object *object, void_com_class *cls)
{ (void)object; (void)cls; abort(); return 0; }
uint32_t rhi_token_release(void_com_object *object) { (void)object; abort(); return 0; }
static uint32_t rhi_publish(void_com_object *object, void_com_class *cls)
{ return rhi_token_active() ? rhi_token_publish(object, cls) : void_com_wrap(object, cls, 0); }
static uint32_t rhi_release_object(void_com_object *object)
{ return rhi_token_owns(object) ? rhi_token_release(object) : void_com_release(object); }
/* RESOURCES */
#define DEV (&device)
static struct { RhiBinding sampler[20]; } states;
#define rhi_states(d) (&states)
#define rhi_buffer_ref_set(slot,obj) bind_ref(slot,obj)
/* CONSUMERS */
static d3d_device *rhi_device(uint32_t rhi) { (void)rhi;return &device; }
/* HOOKS */
static void_fn void_dispatch_find(uint32_t va) {
    if(va>=0x1000 && va<0x1400)return thunks[(va-0x1000)/4];
    switch(va) {
    case 0x015941B0:return rhi_delete_texture2d;
    case 0x015941F0:return rhi_delete_cube_texture;
    case 0x01594230:return rhi_delete_shared_texture;
    default:assert(0);return NULL;
    }
}
/* Independent lifted constructor fields: functions_0693.c 01593931..01593A59,
 * 01593F81..01594067, 015940C1..015941A2; actual caller pushes execute below. */
static int fault;
static uint64_t expected_mismatches;
static void lifted_create(unsigned cube,unsigned shared) {
    unsigned sp=g_esp,out=ARG(0),w=ARG(1),h=cube?w:ARG(2),fi=ARG(cube?2:3)&255;
    unsigned flags=ARG(cube?4:shared?6:5),levels=ARG(cube?3:4);
    d3d_texture *t=d3d_texture_new(&device,cube?5:3,w,h,1,levels,((flags>>1)&3),MEM32(0x1d19f40+36*fi),flags&6?0:1);
    unsigned b=void_galloc(16);MEM32(b)=cube?0x1baaffc:shared?0x1bab000:0x1baaff8;MEM32(b+4)=1;
    MEM32(b+8)=d3d_wrap_texture(t);MEM32(b+12)=flags&1;
    if(fault==1)++t->width;
    MEM32(out)=b+12;rhi_return(sp,cube?24:28,out);
}
void sub_015938E0(void) { lifted_create(0,0); }
void sub_01593F30(void) { lifted_create(0,1); }
void sub_01594070(void) { lifted_create(1,0); }
static void lifted_delete(void) {
    unsigned sp=g_esp,b=g_ecx;
    void_com_release(void_com_host(MEM32(b+8)));
    MEM32(b)=0x019c1bf8; /* functions_0693.c:5177,5262,5347 */
    if(ARG(0)&1)void_gfree(b);
    rhi_return(sp,4,b);
}
void sub_01594230(void) { lifted_delete(); }
void sub_015941B0(void) { lifted_delete(); }
void sub_015941F0(void) { lifted_delete(); }
static void lifted_lock(unsigned cube) {
    unsigned sp=g_esp,ref=ARG(0),face=cube?ARG(1):0,level=ARG(cube?2:1),out=ARG(cube?4:3);
    d3d_texture *t=void_com_host(MEM32(ref-4));unsigned s=d3d_texture_surface(t,face,level);
    unsigned lr=0x3eff000,flags=cube?0:ARG(2)?0x800:0x810;if(!cube && MEM32(ref)&2)flags|=0x2000;
    unsigned args[]={s,lr,0,flags};assert(!void_call_guest(MEM32(MEM32(s)+52),4,args,1));
    MEM32(out)=MEM32(lr);rhi_return(sp,cube?24:20,MEM32(lr+4));
}
void sub_015933F0(void) { lifted_lock(0); }
void sub_015934A0(void) { lifted_lock(1); }
static void lifted_unlock(unsigned cube) {
    unsigned sp=g_esp,ref=ARG(0);d3d_texture *t=void_com_host(MEM32(ref-4));
    unsigned s=d3d_texture_surface(t,cube?ARG(1):0,ARG(cube?2:1)),args[]={s};
    unsigned result=void_call_guest(MEM32(MEM32(s)+56),1,args,1);rhi_return(sp,cube?16:12,result);
}
void sub_01593460(void) { lifted_unlock(0); }
void sub_01593500(void) { lifted_unlock(1); }
static void lifted_ref(int delta) {
    unsigned sp=g_esp,ref=ARG(0),b=ref-12,n=MEM32(b+4)+delta;
    MEM32(b+4)=n;if(!n){g_ecx=b;g_esp-=8;MEM32(g_esp+4)=1;void_dispatch_find(MEM32(MEM32(b)))();if(delta)MEM32(sp+4)=1;}
    rhi_return(sp,4,delta?(n?ref:b):n);
}
#define REF3(a,b,c) void a(void){lifted_ref(1);}void b(void){lifted_ref(-1);}void c(void){lifted_ref(0);}
REF3(sub_0158D4D0,sub_0158D4F0,sub_0158D520)
REF3(sub_0158D550,sub_0158D570,sub_0158D5A0)
REF3(sub_0158D5D0,sub_0158D5F0,sub_0158D620)
REF3(sub_0158D650,sub_0158D670,sub_0158D6A0)
static void prepare(unsigned n,...) {
    g_esp=0x3f00000;g_ecx=0x9000;va_list ap;va_start(ap,n);
    for(unsigned i=0;i<n;++i) { MEM32(g_esp+4+4*i)=va_arg(ap,unsigned); }
    va_end(ap);
}
static void creation_abi(void) {
    for(unsigned cube=0;cube<2;++cube)for(unsigned shared=0;shared<2;++shared) {
        if(cube&&shared)continue;
        for(unsigned flags=0;flags<8;++flags) {
            uint32_t out=0x90000,w=16,h=8,fi=2,levels=3,ebp=0x3d00000,esp=0x3e00000,esi=0,edx=0;
            MEM32(ebp+8)=out;MEM32(ebp+12)=w;
            if(!cube){MEM32(ebp+16)=h;MEM32(ebp+20)=fi;MEM32(ebp+24)=levels;MEM32(ebp+28)=flags;MEM32(ebp+32)=0;}
            else {MEM32(ebp+16)=fi;MEM32(ebp+20)=levels;MEM32(ebp+24)=flags;MEM32(ebp+28)=0;}
            if(!cube) { /* CALLER_2D */ }
            else { /* CALLER_CUBE */ }
            /* Last instruction before ICALL is PUSH hidden out. ICALL then
             * pushes its return address. Drop caller's saved ESI after return. */
            PUSH32(esp,RECOMP_RETADDR);g_esp=esp;g_ecx=0x9000;
            if(shared){prepare(7,out,w,h,fi,levels,0u,flags);esp=g_esp;}
            (cube?rhi_create_cube_texture:shared?rhi_create_shared_texture:rhi_create_texture2d)();
            assert(g_eax==out && g_esp==esp+4+(cube?24:28));
            unsigned ref=MEM32(out);d3d_texture *t=void_com_host(MEM32(ref-4));
            assert(t->width==w && t->height==(cube?w:h) && t->levels==levels && t->usage==((flags>>1)&3) && t->pool==(flags&6?0u:1u));
            if(rhi_mode)assert(rhi_texture_find(ref)==rhi_texture_find(t->com.guest));
            prepare(1,ref);if(rhi_mode)rhi_2d_texture_add();else lifted_ref(1);assert(MEM32(ref-8)==2 && g_eax==ref);
            prepare(1,ref);if(rhi_mode)rhi_2d_texture_count();else lifted_ref(0);assert(g_eax==2);
            prepare(1,ref);if(rhi_mode)rhi_2d_texture_remove();else lifted_ref(-1);assert(MEM32(ref-8)==1 && g_eax==ref);
            prepare(1,ref);if(rhi_mode)rhi_2d_texture_remove();else lifted_ref(-1);assert(!rhi_texture_find(ref));drain();
        }
    }
}
static void textures(void) {
    const unsigned fmts[]={21,22,50,51,28,75,80,FOURCC('D','X','T','1'),FOURCC('D','X','T','3'),FOURCC('D','X','T','5')};
    for(unsigned type=3;type<=5;++type)for(unsigned pool=0;pool<4;++pool)for(unsigned fi=0;fi<sizeof fmts/sizeof *fmts;++fi) {
        d3d_texture *t=d3d_texture_new(&device,type,8,8, type==4?4:1,0,0,fmts[fi],pool);assert(t);d3d_wrap_texture(t);drain();
        assert(t->levels==(type==4?4u:4u) && t->faces==(type==5?6:1));
        if(rhi_mode){assert(rhi_texture_resolve(t->com.guest)==t);assert(rhi_texture_find(t->com.guest+4));}
        if(type!=4)for(unsigned f=0;f<(unsigned)t->faces;++f)for(unsigned l=0;l<t->levels;++l) {
            for(unsigned flagcase=0;flagcase<5;++flagcase) {
                unsigned flags=(unsigned[]){0,D3DLOCK_DISCARD,D3DLOCK_READONLY,D3DLOCK_NOOVERWRITE,D3DLOCK_NO_DIRTY_UPDATE}[flagcase];
                unsigned s=d3d_texture_surface(t,f,l),lr=0x91000;d3d_surface *surface=void_com_host(s);
                if(rhi_mode==1)assert(!rhi_texture_lock(t,f,l,lr,0,flags));
                else assert(!texture_surface_lock(surface,lr,0,flags));
                assert(MEM32(lr)==surface->pitch);memset(GPTR(MEM32(lr+4)),0x55,surface->pitch*d3d_format_rows(t->fmt,surface->height));
                unsigned before=uploads;
                if(rhi_mode==1)assert(!rhi_texture_unlock(t,f,l));else assert(!texture_surface_unlock(surface));
                drain();if(flags&D3DLOCK_READONLY || pool>=2)assert(uploads==before);
            }
        }
        void_com_release(&t->com);drain();
    }
}

static void lock_abi(void) {
    if(!rhi_mode)return;
    for(unsigned cube=0;cube<2;++cube) {
        prepare(7,0x90000u,8u,cube?2u:8u,cube?3u:2u,cube?0u:3u,0u,0u);
        (cube?rhi_create_cube_texture:rhi_create_texture2d)();unsigned ref=MEM32(0x90000);
        d3d_texture *t=rhi_texture_resolve(ref);
        for(unsigned l=0;l<3;++l) {
            uint32_t esp=0x3e00000,esi=cube?l:ref,edi=cube?5:0,ebp=ref,eax=0,edx=0;
            MEM32(esp+24)=l;
            unsigned start=esp;
            if(!cube){ /* LOCK_2D_PUSHES */ }
            else { /* LOCK_CUBE_PUSHES */ }
            PUSH32(esp,RECOMP_RETADDR);g_esp=esp;g_ecx=0x9000;
            (cube?rhi_lock_cube_texture:rhi_lock_texture2d)();
            assert(g_esp==start);d3d_surface *s=t->surfaces[(cube?5:0)*t->levels+l];
            assert(s && s->level==l && g_eax==s->lock_mem);
            if(rhi_mode==1)assert(!s->com.guest);
            assert(s->lock_flags==(cube?0:0x810));assert(MEM32(start+(cube?28:20))==s->pitch);
            if(cube){esp=start; /* UNLOCK_CUBE_PUSHES */ PUSH32(esp,RECOMP_RETADDR);g_esp=esp;rhi_unlock_cube_texture();assert(g_esp==start);}
            else {prepare(3,ref,l,0u);rhi_unlock_texture2d();}
        }
        prepare(1,ref);rhi_2d_texture_remove();drain();
    }
}
static void uploads_and_lifetime(void) {
    for(unsigned backend=0;backend<2;++backend) {
        d3d_vk_active=backend;
        d3d_texture *t=d3d_texture_new(&device,3,8,8,1,1,D3DUSAGE_AUTOGENMIPMAP,21,0);
        unsigned guest=d3d_wrap_texture(t);drain();
        unsigned gl=t->gl,vid=backend?((vk_image *)TEX_RT(t)->vk)->id:0,lr=0x92000;
        assert(!api_set_texture(&device,0,guest));assert(t->com.refs==2);
        prepare(3,0u,0u,0x93000u);dev_GetTexture();assert(MEM32(0x93000)==guest && t->com.refs==3);
        void_com_release(&t->com);assert(t->com.refs==2);
        d3d_surface *s=void_com_host(d3d_texture_surface(t,0,0));
        if(rhi_mode==1)assert(!rhi_texture_lock(t,0,0,lr,0,D3DLOCK_DISCARD));else assert(!texture_surface_lock(s,lr,0,D3DLOCK_DISCARD));
        memset(GPTR(MEM32(lr+4)),0x7b,256);
        if(rhi_mode==1)assert(!rhi_texture_unlock(t,0,0));else assert(!texture_surface_unlock(s));
        assert(qcount);void_com_release(&t->com);assert(t->com.refs==1); /* Release while bound and upload pending */
        assert(!api_set_texture(&device,0,0));assert(!rhi_texture_find(guest));drain();
        const uint8_t *result=backend?vk_pixels[vid]:pixels[gl];for(unsigned j=0;j<256;++j)assert(result[j]==0x7b);
        /* Reset's actual ownership kernel drops bindings, retaining managed storage. */
        t=d3d_texture_new(&device,3,8,8,1,1,0,21,1);guest=d3d_wrap_texture(t);drain();
        assert(!api_set_texture(&device,0,guest));d3d_state_release(&device.st);memset(bound_texture,0,sizeof bound_texture);
        assert(t->com.refs==1 && !device.st.textures[0]);void_com_release(&t->com);drain();
        /* Production conversion parity for DXT, BGRA, L8/A8L8 and depth. */
        const unsigned f[]={21,50,51,75,80,FOURCC('D','X','T','1'),FOURCC('D','X','T','3'),FOURCC('D','X','T','5')};
        for(unsigned k=0;k<sizeof f/sizeof *f;++k) {
            t=d3d_texture_new(&device,3,8,8,1,1,0,f[k],0);d3d_wrap_texture(t);drain();
            uint8_t raw[256];memset(raw,0x35,sizeof raw);unsigned pitch=d3d_format_pitch(t->fmt,8);
            void *owned;size_t bytes;const void *expected=d3d_format_convert(t->fmt,raw,8,8,pitch,&owned,&bytes,0);
            d3d_texture_upload_level(t,0,0,raw,pitch);memset(raw,0xee,sizeof raw);drain();
            const void *actual=backend?vk_pixels[((vk_image *)TEX_RT(t)->vk)->id]:pixels[t->gl];
            /* CONV_NONE borrows raw, so reconstruct after deliberately reusing it. */
            if(!owned)memset(raw,0x35,sizeof raw);
            if(memcmp(expected,actual,bytes))fprintf(stderr,"conversion mismatch backend=%u format=%u bytes=%zu actual=%u expected=%u\n",backend,f[k],bytes,*(const unsigned char *)actual,*(const unsigned char *)expected);
            assert(!memcmp(expected,actual,bytes));free(owned);void_com_release(&t->com);drain();
        }
    }
    d3d_vk_active=0;
}
static uint32_t update_texture(d3d_texture *src,d3d_texture *dst)
{
#ifndef FR12_FROZEN
    if(rhi_mode==2)return rhi_texture_update_checked(src,dst);
#endif
    return rhi_texture_update(src,dst);
}
static uint32_t update_surface(d3d_surface *src,uint32_t rect,d3d_surface *dst,uint32_t point)
{
#ifndef FR12_FROZEN
    if(rhi_mode==2)return rhi_texture_update_surface_checked(src,rect,dst,point);
#endif
    return rhi_texture_update_surface(src,rect,dst,point);
}

static void partial_updates(void) {
    if(!rhi_mode)return;
    d3d_texture *src=d3d_texture_new(&device,3,16,16,1,3,0,21,2),*dst=d3d_texture_new(&device,3,8,8,1,2,0,21,0);
    d3d_wrap_texture(src);d3d_wrap_texture(dst);drain();
    for(unsigned l=0;l<3;++l) {
        d3d_surface *s=void_com_host(d3d_texture_surface(src,0,l));unsigned lr=0x92000;
        assert(!rhi_texture_lock(src,0,l,lr,0,0));memset(GPTR(MEM32(lr+4)),0x62,s->pitch*s->height);assert(!rhi_texture_unlock(src,0,l));
    }
    assert(!update_texture(src,dst));assert(qcount==2);drain();
    assert(!update_texture(src,dst));assert(!qcount); /* dirty state consumed */
    unsigned rect=0x94000;MEM32(rect)=4;MEM32(rect+4)=4;MEM32(rect+8)=8;MEM32(rect+12)=8;
    assert(!texture_add_dirty(src,0,rect));assert(!update_texture(src,dst));assert(qcount==2);
    const texture_upload_args *a=queue[0].args;assert(a->level==0 && a->x==2 && a->y==2 && a->w==2 && a->h==2 && a->pitch==32);drain();
    d3d_surface *s=void_com_host(d3d_texture_surface(src,0,1)),*d=void_com_host(d3d_texture_surface(dst,0,0));
    MEM32(rect)=0;MEM32(rect+4)=0;MEM32(rect+8)=4;MEM32(rect+12)=4;unsigned point=0x94020;MEM32(point)=4;MEM32(point+4)=4;
    assert(!update_surface(s,rect,d,point));assert(qcount==1);
    a=queue[0].args;
    assert(a->x==4 && a->y==4 && a->w==4 && a->h==4 && a->pitch==32);drain();
    unsigned lr=0x92000;assert(!rhi_texture_lock(dst,0,0,lr,rect,D3DLOCK_NOOVERWRITE));
    assert(MEM32(lr+4)==d->lock_mem);memset(GPTR(MEM32(lr+4)),0x12,16);assert(!rhi_texture_unlock(dst,0,0));
    assert(qcount==1);drain();
    assert(rhi_texture_lock(dst,0,0,lr,rect,D3DLOCK_DISCARD)==D3DERR_INVALIDCALL);
    void_com_release(&src->com);void_com_release(&dst->com);drain();
}

static void autogen_and_compare(void) {
    if(!rhi_mode)return;
    d3d_texture *t=d3d_texture_new(&device,3,8,8,1,0,D3DUSAGE_AUTOGENMIPMAP,21,0);
    d3d_wrap_texture(t);drain();unsigned lr=0x92000;
    assert(t->levels==4);assert(!rhi_texture_lock(t,0,0,lr,0,D3DLOCK_DISCARD));
    memset(GPTR(MEM32(lr+4)),0x2a,256);assert(!rhi_texture_unlock(t,0,0));drain();assert(t->mips_dirty);
    unsigned before=generated_mips;d3d_generate_mips(t);drain();assert(generated_mips==before+1 && !t->mips_dirty);
    void_com_release(&t->com);drain();
    if(rhi_mode!=2)return;
    rhi_trace_enabled=0;uint64_t c[RHI_TEX_COUNTERS];rhi_texture_counters(c);uint64_t before_mismatch=c[RHI_TEX_MISMATCH];
#ifndef FR12_FROZEN
    uint8_t expected[4]={1,2,3,4},changed[4]={1,2,3,5};
    RhiTextureUpload span={NULL,0,0,0,0,1,1,4};
    texture_add_span(&texture_qa.expected,span,NULL,1,expected,0);
    texture_observe_record(span,NULL,1,changed,0);
    texture_upload_compare_end(D3D_OK);
    rhi_texture_counters(c);assert(c[RHI_TEX_MISMATCH]==before_mismatch+1);
    t=d3d_texture_new(&device,3,4,4,1,1,0,21,0);d3d_wrap_texture(t);
    d3d_texture *other=d3d_texture_new(&device,3,4,4,1,1,0,21,0);d3d_wrap_texture(other);drain();
    TextureAlias *alias=texture_alias(t->com.guest);RhiTexture *saved=alias->texture;
    alias->texture=(RhiTexture *)other;assert(!api_set_texture_checked(&device,0,t->com.guest));alias->texture=saved;
    rhi_texture_counters(c);assert(c[RHI_TEX_MISMATCH]==before_mismatch+2);
    assert(!api_set_texture(&device,0,0));void_com_release(&t->com);void_com_release(&other->com);drain();
#else
    (void)before_mismatch;
#endif
    rhi_trace_enabled=1;
}

static void gopt_fill_cache(void)
{
    cache_hit=1;d3d_gl_limits.astc_ldr=1;memset(&cached,0,sizeof cached);cached.gl_format=TVTX_GL_ASTC_4x4;
    for(unsigned i=0;i<sizeof cache_raw;++i)cache_raw[i]=(uint8_t)(0x30+i);
    for(unsigned i=0;i<sizeof cache_encoded;++i)cache_encoded[i]=(uint8_t)(0x80+i);
}
static void gopt_assert_compressed(d3d_texture *t)
{
    assert(t->cache_active && t->native && !t->cache_disabled);
    if(rhi_mode)assert(!((RhiTexture *)t)->raw_faces);
    unsigned before=storage_calls;drain();
    const d3d_native_format *native=d3d_native_find(FOURCC('H','5','A','4'));
    assert(native && last_storage_internal==native->internal && last_upload_compressed);
    assert(storage_calls>=before);
}
/* Real level uploads: two cube faces interleaved, then a 2D chain whose tail is never locked. */
static void gopt_promotion(void)
{
    gopt_fill_cache();
    d3d_texture *cube=d3d_texture_new(&device,5,8,8,1,0,0,FOURCC('D','X','T','1'),0);
    d3d_wrap_texture(cube);drain();
    d3d_texture_upload_level(cube,0,0,cache_raw,16);
    gopt_assert_compressed(cube);
    d3d_texture_upload_level(cube,1,0,cache_raw,16);
    gopt_assert_compressed(cube);
    d3d_texture_upload_level(cube,0,1,cache_raw+32,8);
    assert(cube->cache_active && cube->native && !cube->cache_disabled);
    void_com_release(&cube->com);drain();
    d3d_texture *tex=d3d_texture_new(&device,3,8,8,1,4,0,FOURCC('D','X','T','1'),0);
    d3d_wrap_texture(tex);drain();assert(tex->levels==4);
    unsigned stored=storage_calls;
    d3d_texture_upload_level(tex,0,0,cache_raw,16);
    gopt_assert_compressed(tex);
    uint8_t bad[8];memset(bad,0x14,sizeof bad);
    d3d_texture_upload_level(tex,0,1,bad,8);
    assert(!tex->cache_active && !tex->native && tex->cache_disabled);
    if(rhi_mode)assert(((RhiTexture *)tex)->raw_faces&1u);
    drain();
    assert(storage_calls>stored && last_storage_internal==GL_RGBA8 && !last_upload_compressed);
    void_com_release(&tex->com);drain();
    if(rhi_mode==2) {
        d3d_texture *src=d3d_texture_new(&device,3,8,8,1,4,0,FOURCC('D','X','T','1'),2);
        d3d_texture *dst=d3d_texture_new(&device,3,8,8,1,4,0,FOURCC('D','X','T','1'),0);
        d3d_wrap_texture(src);d3d_wrap_texture(dst);drain();
        src->sysmem[0]=void_galloc(32);memcpy(GPTR(src->sysmem[0]),cache_raw,32);
        uint64_t c[RHI_TEX_COUNTERS];rhi_texture_counters(c);uint64_t before=c[RHI_TEX_MISMATCH];
        assert(!update_texture(src,dst));
        assert(dst->cache_active && dst->native && !dst->cache_disabled);
        rhi_texture_counters(c);assert(c[RHI_TEX_MISMATCH]==before);
        void_com_release(&src->com);void_com_release(&dst->com);drain();
    }
    cache_hit=0;
}

static void cache_and_bc(void) {
    if(!rhi_mode)return;
    for(unsigned encoding=0;encoding<3;++encoding) {
        cache_hit=1;d3d_gl_limits.astc_ldr=encoding==0;
        memset(&cached,0,sizeof cached);cached.gl_format=encoding==1?TVTX_GL_ETC2_RGBA8:TVTX_GL_ASTC_4x4;
        memset(cache_raw,0x53,sizeof cache_raw);memset(cache_encoded,0x31,sizeof cache_encoded);
        d3d_texture *t=d3d_texture_new(&device,3,8,8,1,0,0,FOURCC('D','X','T','1'),0);
        d3d_wrap_texture(t);drain();d3d_texture_upload_level(t,0,0,cache_raw,16);
        if(encoding<2)assert(t->cache_active && t->native);
        else assert(!t->cache_active);
        for(unsigned l=1;l<4;++l)d3d_texture_upload_level(t,0,l,cache_raw+32+8*(l-1),8);
        if(encoding<2){assert(t->cache_active && t->native);assert(qcount==5);}
        else assert(!t->cache_active && !t->native && t->cache_disabled);
        drain();
        if(encoding<2) {
            unsigned before=uploads;d3d_texture_upload_level(t,0,1,cache_raw+32,8);assert(!qcount && uploads==before);
            uint8_t changed[8];memset(changed,0x14,8);d3d_texture_upload_rect(t,0,0,0,0,4,4,changed,8);
            assert(!t->cache_active && !t->native && t->cache_disabled);assert(qcount==6);drain();
        }
        void_com_release(&t->com);drain();cache_hit=0;
    }
    d3d_vk_active=raw_bc=1;
    d3d_texture *t=d3d_texture_new(&device,3,8,8,1,1,0,FOURCC('D','X','T','1'),0);d3d_wrap_texture(t);drain();
    uint8_t data[32];memset(data,0x91,sizeof data);d3d_texture_upload_level(t,0,0,data,16);drain();
    unsigned id=((vk_image *)TEX_RT(t)->vk)->id;assert(vk_bytes[id]==32 && !memcmp(data,vk_pixels[id],32));
    void_com_release(&t->com);drain();d3d_vk_active=raw_bc=0;
}

static void volume_uploads(void) {
    if(!rhi_mode)return;
    for(unsigned backend=0;backend<2;++backend)for(unsigned k=0;k<3;++k) {
        d3d_vk_active=backend;unsigned f=(unsigned[]){21,51,FOURCC('D','X','T','1')}[k];
        d3d_texture *t=d3d_texture_new(&device,4,4,4,3,1,0,f,0);d3d_wrap_texture(t);drain();
        unsigned pitch=d3d_format_pitch(t->fmt,4),slice=pitch*d3d_format_rows(t->fmt,4);uint8_t raw[256];
        memset(raw,0x14,slice);memset(raw+slice,0x37,slice);memset(raw+2*slice,0x59,slice);
        uint8_t expected[1024];size_t converted_size=0;
        for(unsigned z=0;z<3;++z) {
            void *owned;size_t bytes;const void *converted=d3d_format_convert(t->fmt,raw+z*slice,4,4,pitch,&owned,&bytes,0);
            memcpy(expected+z*bytes,converted,bytes);converted_size=bytes;free(owned);
        }
        d3d_texture_upload_level(t,0,0,raw,pitch);memset(raw,0xcc,sizeof raw);drain();
        if(backend)assert(!memcmp(vk_pixels[((vk_image *)TEX_RT(t)->vk)->id],expected,converted_size*3));
        else assert(!memcmp(pixels[t->gl],expected,converted_size*3));
        void_com_release(&t->com);drain();
    }
    d3d_vk_active=0;
}
/* FR12 REGRESSIONS */
int main(int argc,char **argv) {
    rhi_mode=atoi(argv[1]);rhi_texture_configure(rhi_mode);
    MEM32(0x1d19f40+72)=21;MEM32(0x1baaff8)=0x015941B0;MEM32(0x1baaffc)=0x015941F0;MEM32(0x1bab000)=0x01594230;
    if(argc>2) {
        int finding=atoi(argv[2]);
        fr12_cases[finding-1]();
        if(rhi_mode==2 && finding!=6) {
            uint64_t counts[RHI_TEX_COUNTERS];
            rhi_texture_counters(counts);
            assert(!counts[RHI_TEX_MISMATCH]);
        }
        printf("FR12 finding %d mode %d: PASS\n",finding,rhi_mode);
        return 0;
    }
    creation_abi();lock_abi();textures();uploads_and_lifetime();partial_updates();gopt_promotion();cache_and_bc();volume_uploads();
    uint64_t c[RHI_TEX_COUNTERS];rhi_texture_counters(c);assert(c[RHI_TEX_MISMATCH]==expected_mismatches);
    autogen_and_compare();
    if(rhi_mode==2){rhi_trace_enabled=0;fault=1;prepare(7,0x90000u,8u,8u,2u,1u,0u,0u);rhi_create_texture2d();rhi_texture_counters(c);assert(c[RHI_TEX_MISMATCH]);fault=0;unsigned ref=MEM32(0x90000);prepare(1,ref);rhi_2d_texture_remove();drain();}
    printf("RH12 mode %d: PASS\n",rhi_mode);return 0;
}
