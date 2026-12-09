/* Host recorder: ownership, shader parsing and ABI adapters are production. */
#include "rhi_context.h"
#include "mojoshader.h"
#include <GLES3/gl32.h>
#include <assert.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <dirent.h>
#include <ctype.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
int rhi_boot_native_enabled(void) { return 0; }
typedef void (*void_fn)(void);
typedef struct void_com_class { const char *name; int count; const void_fn *methods; uint32_t vtable; } void_com_class;
typedef struct void_com_object { void_com_class *cls; uint32_t guest; int refs; void (*destroy)(struct void_com_object *); } void_com_object;
typedef struct d3d_device d3d_device;
/* TYPES */
typedef struct d3d_state { void *decl, *vs, *ps; uint32_t fvf, stream_freq[16]; } d3d_state;
typedef struct d3d_stateblock {
    void_com_object com;
    d3d_device *dev;
    d3d_state state;
    int rec_decl, rec_vs, rec_ps;
} d3d_stateblock;
struct d3d_device { void_com_object com; d3d_state st; d3d_stateblock *recording; };
#ifndef TEST_GUEST_BASE
#define TEST_GUEST_BASE 0x2000000000ull
#endif
#define GPTR(a) ((void *)(TEST_GUEST_BASE + (uint32_t)(a)))
#define MEM32(a) (*(uint32_t *)GPTR(a))
#define MEM16(a) (*(uint16_t *)GPTR(a))
#define MEM8(a) (*(uint8_t *)GPTR(a))
#define ARG(a) MEM32(g_esp + 4 + 4 * (a))
#define FOURCC(a,b,c,d) ((a) | (b)<<8 | (c)<<16 | (d)<<24)
#define ICALL_TRACE_SIZE 16
#define VOID_PERF_SHADER_COMPILE 0
#define VLOG(...) ((void)0)
static uint32_t g_icall_trace_idx = 1, g_icall_from[16];
static uint32_t g_eax, g_ecx, g_edx, g_esp;
int rhi_trace_enabled = 1;
static int d3d_vk_active, mode = 1, threaded = 1;
static d3d_device device, *g_d3d_device = &device;
static const char *archive_dir;
static unsigned dirty, prelinks, invalidations, com_calls, com_wraps, d3d_objects, originals, default_lookups, default_creates;
static d3d_shader *last_prelink;
static uint32_t next_guest = 0x10000, reused_guest;
static int fault;
static void_fn entries[18];
static uint32_t entry_va[18];
static unsigned entries_count;
static uint32_t void_galloc(uint32_t size)
{
    uint32_t guest;
    if (reused_guest) { guest = reused_guest; reused_guest = 0; }
    else { guest = next_guest; next_guest += (size + 31) & ~31u; }
    memset(GPTR(guest), 0, size); return guest;
}
static uint32_t gfree_watch;
static unsigned gfree_watch_hits;
static void void_gfree(uint32_t guest)
{
    if (guest && guest == gfree_watch) ++gfree_watch_hits;
    reused_guest = guest;
}
static void *com_slot_object(uint32_t index);
void d3d_state_release(d3d_state *state);
static void stateblock_destroy(void_com_object *o);
#ifndef RHI_SHADER_HOOKS2
void rhi_buffer_ref_set(void **slot, void *object)
{
    if (!slot || *slot == object) return;
    *slot = object;
}
#endif
static unsigned rhi_lookup_calls;
RhiContext *__real_rhi_context_lookup(uint32_t rhi);
RhiContext *__wrap_rhi_context_lookup(uint32_t rhi)
{
    ++rhi_lookup_calls;
    return __real_rhi_context_lookup(rhi);
}
static uint32_t sl4_decoy_guest;
static void sl4_corrupt_interior_ps(uint32_t object) { MEM32(object + 8) = sl4_decoy_guest; }
static int void_vm_readable(uint32_t guest, uint32_t size)
{ return guest && (uint64_t)guest + size < 0x2000000; }
static void void_log(const char *fmt, ...) { (void)fmt; }
static _Noreturn void void_fatal(const char *fmt, ...) { fprintf(stderr, "%s\n", fmt); abort(); }
static uint64_t void_perf_now_ns(void) { return 0; }
static void void_perf_add(unsigned kind, uint64_t ns, uint64_t bytes) { (void)kind; (void)ns; (void)bytes; }
static const char *void_data_dir(void) { return archive_dir; }
static void void_dispatch_add(uint32_t va, void_fn fn)
{ assert(entries_count < 18); entry_va[entries_count] = va; entries[entries_count++] = fn; }
static void invalidate(void) { ++invalidations; }
#define D3D_RT_DIRTY(d, v) do { \
    uintptr_t off = (uintptr_t)&(v) - (uintptr_t)&(d)->st; \
    if (off < sizeof (d)->st) ++dirty; \
} while (0)
typedef struct { void_fn unused; void (*fn)(void *); unsigned size; _Alignas(16) uint8_t bytes[64]; } record;
static record queue[10000];
static unsigned queued;
static void d3d_rt_call(void (*fn)(void *), const void *args, uint32_t bytes)
{
    if (!threaded) { uint8_t copy[64]; assert(bytes <= sizeof copy); memcpy(copy,args,bytes); fn(copy); return; }
    assert(queued < 10000 && bytes <= 64);
    queue[queued].fn = fn; queue[queued].size = bytes; memcpy(queue[queued++].bytes, args, bytes);
}
static void drain(void)
{
    unsigned n = queued; queued = 0;
    for (unsigned i = 0; i < n; ++i) queue[i].fn(queue[i].bytes);
}
static void forget_shader(d3d_shader *s) { (void)s; }
static void prelink_forget(d3d_shader *s) { (void)s; }
static void prelink_created(d3d_shader *s) { ++prelinks; last_prelink = s; }
static void d3d_vk_forget_shader(d3d_shader *s) { (void)s; }
/* Production COM plumbing, including unregister and guest vtables. */
/* COM_SUPPORT */
/* COM_SOURCE */
/* PRODUCER */
#include "shader_spirv.inc"
typedef struct vk_program vk_program;
static struct { struct { struct { unsigned maxVertexInputAttributes; } limits; } props; } vk = {.props.limits.maxVertexInputAttributes=32};
/* VK_LOADER */
/* LEGACY_BIND */
/* DEVICE_GETTERS */
static uint32_t wrap_legacy(void *payload, void (*destroy)(void_com_object *))
{
    void_com_object *o = payload;
    static const void_fn methods[] = {invalidate};
    static void_com_class cls = {"fixture legacy", 1, methods, 0};
    uint32_t guest = void_com_wrap(o, &cls, 0); o->destroy = destroy; return guest;
}
static void prepare(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e)
{
    g_esp = 0x8000; g_ecx = 0x300;
    MEM32(g_esp) = 0xdeadbeef;
    MEM32(g_esp + 4) = a; MEM32(g_esp + 8) = b; MEM32(g_esp + 12) = c;
    MEM32(g_esp + 16) = d; MEM32(g_esp + 20) = e;
}
static void oracle_decl(uint32_t input, d3d_decl *decl)
{
    static const int types[12] = {-1,0,1,2,3,5,5,8,4,6,9,15}, usages[8] = {0,5,1,2,3,6,7,10};
    memset(decl, 0, sizeof *decl);
    for (unsigned stream = 0; stream < 16; ++stream)
        for (unsigned offset = 0; offset < 256; ++offset)
            for (unsigned i = 0; i < MEM32(input + 256); ++i) {
                uint32_t p = input + i * 16;
                if (MEM8(p) == stream && MEM8(p+1) == offset)
                    decl->elements[decl->count++] = (d3d_vertex_element){stream,offset,types[MEM8(p+2)],0,usages[MEM8(p+3)],MEM8(p+4)};
            }
}
void sub_01592600(void)
{
    ++originals; uint32_t out = ARG(0);
    d3d_decl *d = calloc(1,sizeof *d); oracle_decl(ARG(1),d); d->dev = &device;
    if (fault == 1) ++d->elements[0].offset;
    wrap_legacy(d,NULL); ++d->com.refs; /* the declaration cache */
    MEM32(out) = d->com.guest + 4; rhi_shader_return(g_esp,8,out);
}
static void original_stage(int pixel)
{
    ++originals; uint32_t out = ARG(0);
    d3d_shader *s = d3d_shader_create(&device,pixel,MEM32(ARG(1))); assert(s);
    if (fault == 2) s->bytecode[4] ^= 1;
    if (fault == 3 && s->parse && s->parse->uniform_count)
        ++((MOJOSHADER_uniform *)s->parse->uniforms)[0].index;
    wrap_legacy(s,shader_destroy); MEM32(out) = s->com.guest + 4; rhi_shader_return(g_esp,8,out);
}
void sub_015928F0(void) { original_stage(0); }
void sub_015929C0(void) { original_stage(1); }
void sub_01592A90(void)
{
    ++originals; uint32_t out = ARG(0), refs[] = {ARG(1),ARG(3),ARG(4)}, guest = void_galloc(20);
    MEM32(guest+4) = 1;
    for (unsigned i=0;i<3;++i) {
        MEM32(guest+8+4*i) = refs[i] ? refs[i]-4 : 0;
        if (refs[i]) void_com_addref(void_com_host(refs[i]-4));
    }
    if (fault == 4) { void_com_release(void_com_host(MEM32(guest+12))); MEM32(guest+12) = 0; }
    MEM32(out) = guest+8; rhi_shader_return(g_esp,20,out);
}
void sub_01592BA0(void)
{
    ++originals; uint32_t guest = g_ecx;
    for (unsigned i=0;i<3;++i) if (MEM32(guest+8+4*i)) void_com_release(void_com_host(MEM32(guest+8+4*i)));
    if (ARG(0)&1) void_gfree(guest);
    rhi_shader_return(g_esp,4,guest);
}
static void legacy_publish(void **slot, void *p)
{
    if (*slot == p) return;
    if (p) void_com_addref(p);
    if (*slot) void_com_release(*slot);
    *slot = p;
}
void sub_01597E70(void)
{
    ++originals; uint32_t sp=g_esp, ref=ARG(0);
    void *p[3];
    for (unsigned i=0;i<3;++i) p[i] = MEM32(ref+4*i) ? void_com_host(MEM32(ref+4*i)) : NULL;
    if (!p[2]) p[2] = rhi_shader_default_ps(sp + 4);
    if (fault == 5) p[1] = NULL;
    if (fault == 6) { void_com_object *wrong = calloc(1, sizeof *wrong); wrap_legacy(wrong, NULL); p[2] = wrong; }
    legacy_publish(&device.st.decl,p[0]); legacy_publish(&device.st.vs,p[1]); legacy_publish(&device.st.ps,p[2]);
    rhi_shader_return(sp,4,0);
}
static uint32_t default_ref;
static uint32_t mod_code;
void sub_00C6BBB0(void) { ++default_lookups; g_eax = 0x400; g_esp += 4; }
void sub_01281FB0(void) { MEM32(g_ecx)=0x500; g_eax=g_ecx; g_esp+=8; }
void sub_00C645D0(void)
{
    if (!default_ref) {
        ++default_creates;
        if (mode == 1) default_ref = rhi_shader_create(&device,1,mod_code)->guest+4;
        else { d3d_shader *s=d3d_shader_create(&device,1,mod_code); assert(s); default_ref=wrap_legacy(s,shader_destroy)+4; }
    }
    MEM32(0x530)=default_ref; g_eax=0x530; g_esp+=4;
}
static void original_ref(int delta, int bss)
{
    ++originals; uint32_t sp=g_esp, ref=ARG(0), count;
    if (bss) {
        count = MEM32(ref-4)+(uint32_t)delta; MEM32(ref-4)=count;
        if (!count) { g_ecx=ref-8; MEM32(sp+4)=1; rhi_shader_bss_destroy_entry(); return; }
    } else {
        void_com_object *o=void_com_host(ref-4);
        count=delta>0 ? void_com_addref(o) : delta<0 ? void_com_release(o) : (uint32_t)o->refs;
    }
    rhi_shader_return(sp,4,bss && delta ? ref : count);
}
#define ORIGINAL_REFS(add,remove,count,bss) \
void sub_##add(void){original_ref(1,bss);} \
void sub_##remove(void){original_ref(-1,bss);} \
void sub_##count(void){original_ref(0,bss);}
ORIGINAL_REFS(0158D150,0158D170,0158D190,0)
ORIGINAL_REFS(0158D1D0,0158D1F0,0158D210,0)
ORIGINAL_REFS(0158D250,0158D270,0158D290,0)
ORIGINAL_REFS(0158D2D0,0158D2F0,0158D320,1)
static uint32_t load(const char *dir, const char *file)
{
    char path[2048]; snprintf(path,sizeof path,"%s/%s",dir,file); FILE *f=fopen(path,"rb"); assert(f);
    fseek(f,0,SEEK_END); long size=ftell(f); rewind(f); uint32_t guest=void_galloc((uint32_t)size);
    assert(fread(GPTR(guest),1,(size_t)size,f)==(size_t)size); fclose(f); return guest;
}
static void clear_state(void)
{
    rhi_shader_publish(&device,&device.st.decl,NULL); rhi_shader_publish(&device,&device.st.vs,NULL);
    rhi_shader_publish(&device,&device.st.ps,NULL); rhi_context_states(&device)->bss=0;
}
static uint64_t mismatches(void) { uint64_t c[RHI_SHADER_COUNTERS]; rhi_shader_counters(c); return c[RHI_SHADER_MISMATCHES]; }
static void reflection_faults(void)
{
    MOJOSHADER_uniform u[2]={{MOJOSHADER_UNIFORM_FLOAT,3,2,0,"c3"},{MOJOSHADER_UNIFORM_FLOAT,3,2,0,"c3"}};
    MOJOSHADER_constant c[2]={{.type=MOJOSHADER_UNIFORM_FLOAT,.index=8},{.type=MOJOSHADER_UNIFORM_FLOAT,.index=8}};
    MOJOSHADER_sampler s[2]={{MOJOSHADER_SAMPLER_2D,1,"s1",0},{MOJOSHADER_SAMPLER_2D,1,"s1",0}};
    MOJOSHADER_attribute a[2]={{MOJOSHADER_USAGE_TEXCOORD,2,"v2"},{MOJOSHADER_USAGE_TEXCOORD,2,"v2"}};
    MOJOSHADER_parseData p={.shader_type=MOJOSHADER_TYPE_PIXEL,.uniform_count=1,.uniforms=&u[0],
        .constant_count=1,.constants=&c[0],.sampler_count=1,.samplers=&s[0],.attribute_count=1,.attributes=&a[0]};
    MOJOSHADER_parseData q=p;q.uniforms=&u[1];q.constants=&c[1];q.samplers=&s[1];q.attributes=&a[1];
    assert(rhi_shader_reflection_equal(&p,&q));
    ++u[1].array_count;assert(!rhi_shader_reflection_equal(&p,&q));--u[1].array_count;
    c[1].value.f[2]=1;assert(!rhi_shader_reflection_equal(&p,&q));c[1].value.f[2]=0;
    s[1].type=MOJOSHADER_SAMPLER_CUBE;assert(!rhi_shader_reflection_equal(&p,&q));s[1].type=MOJOSHADER_SAMPLER_2D;
    ++a[1].index;assert(!rhi_shader_reflection_equal(&p,&q));--a[1].index;
    a[1].name="wrong_input";assert(!rhi_shader_reflection_equal(&p,&q));a[1].name="v2";
    s[1].name="wrong_sampler";assert(!rhi_shader_reflection_equal(&p,&q));s[1].name="s1";
    u[1].name="wrong_constant";assert(!rhi_shader_reflection_equal(&p,&q));u[1].name="c3";
    c[0].type=c[1].type=MOJOSHADER_UNIFORM_BOOL;c[1].value.i[2]=17;
    assert(rhi_shader_reflection_equal(&p,&q));c[1].value.b=1;assert(!rhi_shader_reflection_equal(&p,&q));
}
/* FR11_CASES */
int main(int argc, char **argv)
{
    assert(argc==3 || argc==4); archive_dir=argv[1];
    reflection_faults();
    assert(mmap(GPTR(0),0x2000000,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED,-1,0)==GPTR(0));
    device.com.guest=0x200; MEM32(0x30c)=device.com.guest;
    rhi_context_legacy(0x300,0x200,0x200,&device);
    /* INIT_SHADER */ assert(entries_count==18);
    for(unsigned i=0;i<18;++i) assert(entries[i] && entry_va[i]);
    uint32_t input=0x1000,out=0x2000,code_array=0x2100;
    if (argc==4) return fr11(atoi(argv[3]), argv);
    /* Deliberately unsorted, multiple streams, packed normal/color/half types. */
    const uint8_t ue[][5]={{2,8,11,1,0},{0,12,8,7,0},{0,0,3,0,0},{1,0,5,4,0}};
    for(unsigned i=0;i<4;++i) memcpy(GPTR(input+16*i),ue[i],5);
    MEM32(input+256)=4; device.st.stream_freq[0]=0x40000005; device.st.stream_freq[2]=0x80000002;
    prepare(out,input,0,0,0); rhi_shader_decl_entry(); assert(g_esp==0x800c && g_eax==out);
    uint32_t decl_ref=MEM32(out); RhiShaderResource *decl=rhi_shader_find(decl_ref,RHI_SHADER_DECL_KIND); assert(decl);
    d3d_decl oracle; oracle_decl(input,&oracle); assert(!memcmp(oracle.elements,decl->payload.decl->elements,32));
    assert(decl->strides[0]==16 && decl->strides[1]==4 && decl->strides[2]==12);
    /* Overlapping keys retain the original selection sort's tie swaps. */
    d3d_vertex_element overlapping[]={{0,0,0,0,0,0},{0,0,1,0,5,0}};
    rhi_shader_sort_decl(overlapping,0,1);assert(overlapping[0].type==1 && overlapping[1].type==0);
    prepare(out,input,0,0,0); rhi_shader_decl_entry(); assert(MEM32(out)==decl_ref && decl->payload.decl->com.refs==3);
    rhi_shader_ref(decl,-1); assert(device.st.stream_freq[0]==0x40000005 && device.st.stream_freq[2]==0x80000002);
    uint32_t vs_code=load(argv[2],"vs.bin"),ps_code=load(argv[2],"ps.bin"),refs[3]={decl_ref,0,0};
    for(unsigned pixel=0;pixel<2;++pixel) {
        MEM32(code_array)=pixel?ps_code:vs_code; prepare(out,code_array,0,0,0); rhi_shader_stage_entry(pixel,pixel?sub_015929C0:sub_015928F0);
        refs[1+pixel]=MEM32(out); RhiShaderResource *r=rhi_shader_lookup(MEM32(out)); assert(r && r->payload.shader->parse);
        assert(r->payload.shader->parse->profile==archive_profile);
        assert(rhi_shader_token_on() ? MEM32(r->guest)==0 : MEM32(r->guest)!=0);
        assert(rhi_shader_payload_equal(pixel?ps_code:vs_code,pixel,r->payload.shader));
        drain(); assert(last_prelink==r->payload.shader); /* no pointer to the moved temporary */
    }
    const uint32_t mod[]={0xffff0300,0x05000051,0xa00f0000,0,0x3f800000,0,0x3f800000,0x02000001,0x800f0800,0xa0e40000,0xffff};
    mod_code=void_galloc(sizeof mod); memcpy(GPTR(mod_code),mod,sizeof mod);
    RhiShaderResource *miss=rhi_shader_create(&device,1,mod_code); assert(miss && miss->payload.shader->parse->profile!=archive_profile);
    assert(rhi_shader_payload_equal(mod_code,1,miss->payload.shader)); rhi_shader_ref(miss,-1); drain();
    prepare(out,refs[0],0x12345678,refs[1],refs[2]); rhi_shader_bss_entry();
    uint32_t bss_ref=MEM32(out); RhiShaderResource *bss=rhi_shader_lookup(bss_ref); assert(bss && rhi_shader_bss_equal(bss_ref,refs));
    assert(g_esp==0x8018 && g_eax==out);
    /* The generated call stack carries the same decl/VS/PS triple; mode 1
     * interns it and increments only the BSS lifetime, not child refs. */
    prepare(out,refs[0],0,refs[1],refs[2]); rhi_shader_bss_entry();
    assert(MEM32(out)==bss_ref && MEM32(bss->guest+4)==2);
    prepare(bss_ref,0,0,0,0); rhi_shader_bss_remove(); assert(MEM32(bss->guest+4)==1);
    for(unsigned i=0;i<3;++i) assert(bss->children[i]->payload.object->refs==(i?2:3));
    unsigned before=com_calls; prepare(bss_ref,0,0,0,0); rhi_shader_bind_entry(); assert(com_calls==before && g_esp==0x8008);
    assert(device.st.decl==bss->child_payload[0] && device.st.vs==bss->child_payload[1] && device.st.ps==bss->child_payload[2]);
    unsigned old_dirty=dirty; for(unsigned i=0;i<100000;++i){prepare(bss_ref,0,0,0,0);rhi_shader_bind_entry();}
    assert(dirty==old_dirty && com_calls==before && invalidations==1);
    /* Retain children after callers release their own refs, then bind/release. */
    for(unsigned i=0;i<3;++i) rhi_shader_ref(bss->children[i],-1);
    prepare(bss_ref,0,0,0,0);rhi_shader_bss_add();assert(g_eax==bss_ref && MEM32(bss_ref-4)==2);
    prepare(bss_ref,0,0,0,0);rhi_shader_bss_remove();assert(MEM32(bss_ref-4)==1);
    RhiHandle stale=bss->handle; uint32_t old_base=bss->guest;
    RhiShaderResource *held_children[3];
    for(unsigned i=0;i<3;++i) { held_children[i]=bss->children[i]; rhi_shader_ref(held_children[i],1); }
    rhi_shader_ref(bss,-1);
    assert(!rhi_shader_lookup(bss_ref) && !rhi_refs_borrow(bss_ref,RHI_REF_BSS));
    prepare(out,refs[0],0x87654321,refs[1],refs[2]); rhi_shader_bss_entry();
    RhiShaderResource *reinterned=rhi_shader_lookup(MEM32(out));
    assert(reinterned && reinterned->handle!=stale && rhi_shader_bss_equal(reinterned->guest+8,refs));
    rhi_shader_ref(reinterned,-1);
    for(unsigned i=0;i<3;++i) rhi_shader_ref(held_children[i],-1);
    uint32_t empty_refs[3]={decl_ref,0,0};
    RhiShaderResource *replacement=rhi_shader_bss_create(&device,empty_refs,0);
    assert(replacement->guest==old_base && replacement->handle!=stale);
    prepare(replacement->guest+8,0,0,0,0);rhi_shader_bind_entry();
    assert(default_creates==1 && default_lookups==1 && replacement->child_payload[2]==NULL);
    assert(MEM32(0x8004)==0x500); /* original default lookup's hidden result overwrites the argument */
    prepare(replacement->guest+8,0,0,0,0);rhi_shader_bind_entry();assert(default_creates==1 && default_lookups==2);
    /* State block borrows native payloads even when native creation is flipped off. */
    d3d_stateblock block={0};device.recording=&block;mode=3;
    prepare(replacement->guest+8,0,0,0,0);rhi_shader_bind_entry(); assert(block.rec_decl && block.rec_vs && block.rec_ps);
    device.recording=NULL; rhi_shader_publish(&device,&block.state.decl,NULL);rhi_shader_publish(&device,&block.state.ps,NULL);
    mode=1;rhi_shader_ref(replacement,-1);clear_state();
    RhiShaderResource *def=rhi_shader_lookup(default_ref);assert(def);rhi_shader_ref(def,-1);default_ref=0;
    rhi_shader_forget_device(&device);drain();
    /* Real SPIR-V archive and mod miss use exactly the same loader for each identity. */
    d3d_vk_active=1;
    for(unsigned pixel=0;pixel<2;++pixel) {
        uint32_t code=pixel?ps_code:vs_code;
        RhiShaderResource *native=rhi_shader_create(&device,pixel,code);
        d3d_shader *legacy=d3d_shader_create(&device,pixel,code);
        vk_spirv_source a={0},b={0};assert(vk_load_source(native->payload.shader,0,NULL,&a));assert(vk_load_source(legacy,0,NULL,&b));
        assert(a.from_archive && b.from_archive && rhi_shader_reflection_equal(a.meta,b.meta));
        assert(a.module.pd.output_len==b.module.pd.output_len && !memcmp(a.module.pd.output,b.module.pd.output,(size_t)a.module.pd.output_len));
        vk_free_source(&a);vk_free_source(&b);rhi_shader_ref(native,-1);run_shader_destroy(&legacy);drain();
    }
    RhiShaderResource *vm=rhi_shader_create(&device,1,mod_code);vk_spirv_source ms={0};assert(vk_load_source(vm->payload.shader,0,NULL,&ms)&&!ms.from_archive);
    vk_free_source(&ms);rhi_shader_ref(vm,-1);drain();d3d_vk_active=0;
    /* Mode 0 forwards; mode 2 uses the originals once and catches corruptions. */
    mode=0;prepare(out,input,0,0,0);unsigned orig=originals;rhi_shader_decl_entry();assert(originals==orig+1);
    void_com_object *ld=void_com_host(MEM32(out)-4);void_com_release(ld);void_com_release(ld);
    mode=2;
    for(unsigned iteration=0;iteration<2;++iteration){fault=iteration?1:0;uint64_t m=mismatches();prepare(out,input,0,0,0);rhi_shader_decl_entry();assert(mismatches()==m+(iteration!=0));ld=void_com_host(MEM32(out)-4);void_com_release(ld);void_com_release(ld);}
    for(int f=0;f<=3;++f) {
        if(f==1)continue;
        fault=f;uint64_t m=mismatches();MEM32(code_array)=vs_code;prepare(out,code_array,0,0,0);rhi_shader_vs_entry();
        assert(mismatches()==m+(f!=0));void_com_release(void_com_host(MEM32(out)-4));drain();
    }
    fault=0;prepare(out,input,0,0,0);rhi_shader_decl_entry();uint32_t lr[3]={MEM32(out),0,0};
    MEM32(code_array)=vs_code;prepare(out,code_array,0,0,0);rhi_shader_vs_entry();lr[1]=MEM32(out);
    MEM32(code_array)=ps_code;prepare(out,code_array,0,0,0);rhi_shader_ps_entry();lr[2]=MEM32(out);
    for(int f=0;f<=5;f+=4){fault=f;uint64_t m=mismatches();prepare(out,lr[0],0,lr[1],lr[2]);rhi_shader_bss_entry();assert(mismatches()==m+(f!=0));uint32_t b=MEM32(out);prepare(b,0,0,0,0);rhi_shader_bind_entry();if(!f){fault=5;m=mismatches();prepare(b,0,0,0,0);rhi_shader_bind_entry();assert(mismatches()==m+1);}fault=0;prepare(b,0,0,0,0);rhi_shader_bss_remove();}
    fault=0;prepare(out,lr[0],0,lr[1],0);rhi_shader_bss_entry();uint32_t legacy_default_bss=MEM32(out);
    unsigned lookups_before=default_lookups;prepare(legacy_default_bss,0,0,0,0);rhi_shader_bind_entry();
    assert(default_lookups==lookups_before+1 && default_creates==2 && MEM32(0x8004)==0x500);
    assert(device.st.ps==void_com_host(default_ref-4));prepare(legacy_default_bss,0,0,0,0);rhi_shader_bss_remove();
    /* F3. Mode 2 decodes with bind_raw, then one lifted call. Corrupt the interior
     * after that decode: the lifted PS no longer matches the scratch decode. */
    {
        uint32_t raw=void_galloc(16);
        void_com_object *decoy=calloc(1,sizeof *decoy);
        sl4_decoy_guest=wrap_legacy(decoy,NULL);
        MEM32(raw+0)=lr[0]-4; MEM32(raw+4)=lr[1]-4; MEM32(raw+8)=lr[2]-4;
        void_com_object *real_ps=void_com_host(lr[2]-4);
        int ps_refs=real_ps->refs, decoy_refs=decoy->refs;
        uint64_t before_binds[RHI_SHADER_COUNTERS];
        rhi_shader_counters(before_binds);
        rhi_shader_mode2_after_decode=sl4_corrupt_interior_ps;
        uint64_t m=mismatches(); unsigned orig=originals;
        prepare(raw,0,0,0,0); rhi_shader_bind_entry();
        rhi_shader_mode2_after_decode=NULL;
        assert(originals==orig+1 && mismatches()==m+1);
        uint64_t after_binds[RHI_SHADER_COUNTERS];
        rhi_shader_counters(after_binds);
        assert(after_binds[RHI_SHADER_BINDS]==before_binds[RHI_SHADER_BINDS]+1);
        assert(real_ps->refs==ps_refs && decoy->refs==decoy_refs+1 && device.st.ps==decoy);
        clear_state();
        void_com_release(decoy);
    }
    clear_state();void_com_release(void_com_host(default_ref-4));default_ref=0;
    for(unsigned i=0;i<3;++i)void_com_release(void_com_host(lr[i]-4));
    void_com_release(void_com_host(lr[0]-4));drain();
    uint64_t counters[RHI_SHADER_COUNTERS];rhi_shader_counters(counters);assert(counters[0]>0 && counters[1]>0 && counters[2]>0 && counters[3]>=100000 && counters[4]==0);
    /* The identical destroy/retire callback is also safe inline. */
    threaded=0;mode=1;
    RhiShaderResource *inline_shader=rhi_shader_create(&device,1,mod_code);assert(inline_shader);
    uint32_t inline_ref=inline_shader->guest+4;prepare(inline_ref,0,0,0,0);rhi_shader_ps_count();assert(g_eax==1);
    prepare(inline_ref,0,0,0,0);rhi_shader_ps_add();assert(g_eax==2 && MEM32(0x8004)==inline_ref-4);
    prepare(inline_ref,0,0,0,0);rhi_shader_ps_remove();assert(g_eax==1);
    prepare(inline_ref,0,0,0,0);rhi_shader_ps_remove();assert(g_eax==0 && !rhi_shader_payload(inline_ref));
    rhi_shader_counters(counters);rhi_trace_enabled=0;uint64_t before_off=counters[0];rhi_shader_count(RHI_SHADER_CREATES);rhi_shader_counters(counters);assert(counters[0]==before_off);
    uint64_t before_mismatch=mismatches();rhi_shader_compare(0);assert(mismatches()==before_mismatch+1);
    assert(com_wraps > 0);
    if (rhi_shader_token_on()) {
        /* F2. guest+4 is a real table index. Reset, stateblock destroy and teardown
         * go through the copied d3d_state_release / void_com_release. */
        static const void_fn foreign_methods[]={invalidate};
        static void_com_class foreign_cls={"fsl4-foreign",1,foreign_methods,0};
        void_com_object *foreign=calloc(1,sizeof *foreign);
        uint32_t foreign_guest=void_com_wrap(foreign,&foreign_cls,0);
        uint32_t foreign_index=MEM32(foreign_guest);
        assert(foreign_index==0 || MEM32(foreign_guest)!=0);
        foreign_index=MEM32(foreign_guest+4);
        assert(com_slot_object(foreign_index)==foreign);
        prepare(out,input,0,0,0); rhi_shader_decl_entry();
        RhiShaderResource *decl=rhi_shader_lookup(MEM32(out));
        assert(decl && MEM32(decl->guest)==0 && decl->payload.object->cls==NULL);
        assert(rhi_shader_decl_known(MEM32(out)) && rhi_shader_decl_payload(MEM32(out))==decl->payload.decl);
        for (int pass=0; pass<3; ++pass) {
            int pixel=pass==2;
            MEM32(code_array)=pixel?ps_code:vs_code;
            prepare(out,code_array,0,0,0);
            if (pixel) rhi_shader_ps_entry(); else rhi_shader_vs_entry();
            uint32_t ref=MEM32(out);
            RhiShaderResource *token=rhi_shader_lookup(ref);
            assert(token && MEM32(token->guest)==0 && token->payload.object->refs==1);
            uint32_t index=MEM32(token->guest+4);
            assert(index && index!=foreign_index && com_slot_object(index)==token->payload.object);
            d3d_stateblock *sb=NULL;
            if (pass==1) {
                sb=calloc(1,sizeof *sb);
                static void_com_class sb_cls={"IDirect3DStateBlock9",1,foreign_methods,0};
                sb->com.cls=&sb_cls;
                device.recording=sb;
            }
            uint32_t raw=void_galloc(16);
            MEM32(raw)=decl->guest; MEM32(raw+4)=pixel?0:token->guest; MEM32(raw+8)=pixel?token->guest:0;
            prepare(raw,0,0,0,0); rhi_shader_bind_entry();
            assert(token->payload.object->refs==2);
            prepare(ref,0,0,0,0);
            if (pixel) rhi_shader_ps_remove(); else rhi_shader_vs_remove();
            assert(token->payload.object->refs==1 && MEM32(token->guest+4)==index);
            gfree_watch=token->guest; gfree_watch_hits=0;
            if (pass==1) {
                device.recording=NULL;
                stateblock_destroy(&sb->com); /* d3d9_resource.c stateblock_destroy */
            } else {
                d3d_state_release(&device.st); /* Reset d3d9_device.c:488 and teardown :1670 */
            }
            assert(gfree_watch_hits==1);
            assert(com_slot_object(index)==NULL && com_slot_object(foreign_index)==foreign);
            assert(!rhi_shader_lookup(token->guest) && !rhi_shader_lookup(ref));
            assert(MEM32(foreign_guest)!=0);
        }
        if (default_ref) {
            RhiShaderResource *held=rhi_shader_lookup(default_ref);
            if (held) rhi_shader_ref(held,-1);
            default_ref=0;
        }
        rhi_shader_forget_device(&device);
        rhi_shader_ref(decl,-1);
        void_com_release(foreign);
        drain();
    }
    /* SL4_CASES */
    if (!rhi_shader_token_on()) {
        /* F1. Switch absent: zero lookups, and the COM gate still admits every hooked entry. */
        assert(rhi_lookup_calls==0);
        static int foreign_legacy;
        assert(rhi_context_register(0x300,&foreign_legacy));
        unsigned lookups=rhi_lookup_calls;
        uint32_t saved_gate=MEM32(0x30c);
        MEM32(0x30c)=device.com.guest; mode=0;
        MEM32(code_array)=vs_code; prepare(out,code_array,0,0,0); rhi_shader_vs_entry();
        uint32_t legacy_guest=MEM32(out)-4;
        void_com_object *decoy=calloc(1,sizeof *decoy);
        uint32_t decoy_guest=wrap_legacy(decoy,NULL);
        for (int m=0;m<=2;++m) {
            mode=m;
            MEM32(0x30c)=device.com.guest;
            unsigned orig=originals;
            prepare(out,input,0,0,0); rhi_shader_decl_entry();
            if (m==1) {
                assert(originals==orig);
                RhiShaderResource *created=rhi_shader_lookup(MEM32(out));
                assert(created);
                rhi_shader_forget_device(&device);
                rhi_shader_ref(created,-1);
            } else {
                assert(originals==orig+1);
                void_com_object *o=void_com_host(MEM32(out)-4);
                void_com_release(o); void_com_release(o);
            }
            MEM32(0x30c)=0x111; orig=originals;
            prepare(out,input,0,0,0); rhi_shader_decl_entry();
            assert(originals==orig+1);
            { void_com_object *o=void_com_host(MEM32(out)-4); void_com_release(o); void_com_release(o); }
            MEM32(code_array)=vs_code; MEM32(0x30c)=device.com.guest; orig=originals;
            prepare(out,code_array,0,0,0); rhi_shader_vs_entry();
            if (m==1) { assert(originals==orig); rhi_shader_ref(rhi_shader_lookup(MEM32(out)),-1); }
            else { assert(originals==orig+1); void_com_release(void_com_host(MEM32(out)-4)); }
            MEM32(0x30c)=0x111; orig=originals;
            prepare(out,code_array,0,0,0); rhi_shader_vs_entry();
            assert(originals==orig+1); void_com_release(void_com_host(MEM32(out)-4));
            MEM32(code_array)=ps_code; MEM32(0x30c)=device.com.guest; orig=originals;
            prepare(out,code_array,0,0,0); rhi_shader_ps_entry();
            if (m==1) { assert(originals==orig); rhi_shader_ref(rhi_shader_lookup(MEM32(out)),-1); }
            else { assert(originals==orig+1); void_com_release(void_com_host(MEM32(out)-4)); }
            MEM32(0x30c)=0x111; orig=originals;
            prepare(out,code_array,0,0,0); rhi_shader_ps_entry();
            assert(originals==orig+1); void_com_release(void_com_host(MEM32(out)-4));
            MEM32(0x30c)=device.com.guest; orig=originals;
            prepare(out,0,0,0,0); rhi_shader_bss_entry();
            if (m==1) { assert(originals==orig); rhi_shader_ref(rhi_shader_lookup(MEM32(out)),-1); }
            else { assert(originals==orig+1); prepare(MEM32(out),0,0,0,0); rhi_shader_bss_remove(); }
            MEM32(0x30c)=0x111; orig=originals;
            prepare(out,0,0,0,0); rhi_shader_bss_entry();
            assert(originals==orig+1); prepare(MEM32(out),0,0,0,0); rhi_shader_bss_remove();
            uint32_t raw=void_galloc(16);
            MEM32(raw)=legacy_guest; MEM32(raw+4)=legacy_guest; MEM32(raw+8)=legacy_guest;
            MEM32(0x30c)=device.com.guest;
            uint64_t mcount=mismatches(); orig=originals;
            if (m==2) {
                rhi_shader_mode2_after_decode=sl4_corrupt_interior_ps;
                sl4_decoy_guest=decoy_guest;
            }
            prepare(raw,0,0,0,0); rhi_shader_bind_entry();
            rhi_shader_mode2_after_decode=NULL;
            if (m==2) assert(mismatches()==mcount+1 && originals==orig+1);
            else assert(mismatches()==mcount);
            clear_state();
            MEM32(0x30c)=0x111; mcount=mismatches(); orig=originals;
            prepare(raw,0,0,0,0); rhi_shader_bind_entry();
            assert(mismatches()==mcount);
            clear_state();
            (void)orig;
        }
        assert(rhi_lookup_calls==lookups);
        void_com_release(void_com_host(legacy_guest));
        void_com_release(decoy);
        rhi_context_unregister(0x300);
        MEM32(0x30c)=saved_gate; mode=1;
    }
    RhiRefCounters rc;rhi_refs_counters(&rc);assert(rc.live==0 && rc.pending==0 && rc.wrong_kind==0);
    puts("PASS RH11 production native shaders, real stock archives, miss, composition, lifetimes and mismatch injection");
    return 0;
}
