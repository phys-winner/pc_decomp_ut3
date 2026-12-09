#include "rhi_context.h"
#include <assert.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
static uint32_t memory[0x02000000 / 4], g_esp, g_ecx, g_eax;
#define MEM32(a) memory[(uint32_t)(a) / 4]
#define GPTR(a) ((void *)((char *)memory + (a)))
#define ARG(i) MEM32(g_esp + 4 + 4 * (i))
typedef void (*void_fn)(void);
typedef struct { uint32_t guest; int refs; } void_com_object;
typedef struct {
    uint32_t rs[256], ss[20][14], stream_offset[16], stream_stride[16], stream_freq[16], fvf;
    uint32_t tss[8][33], scissor[4], viewport[4];
    float viewport_z[2];
    void *textures[20], *streams[16], *decl, *vs, *ps, *indices;
} d3d_state;
typedef struct {
    struct d3d_device *dev;
    d3d_state state;
    uint8_t rec_rs[256], rec_ss[20][14], rec_tex[20], rec_stream[16], rec_decl, rec_vs, rec_ps, rec_indices, rec_scissor;
    uint8_t rec_tss[8][33];
} d3d_stateblock;
typedef struct image image;
typedef struct { struct { unsigned stencil, bits; } *fmt; image *vk; } surface;
typedef struct d3d_device { void_com_object com; d3d_state st; d3d_stateblock *recording; surface *ds; } d3d_device;
static d3d_device device;
static void_com_object objects[256];
static unsigned lookups, dirty, originals, mismatch;
static int rhi_trace_enabled = 1, rhi_mode = 1;
int rhi_token_active(void) { return 1; }
int rhi_shader_token_on(void) { return 1; }
#define D3D_OK 0u
#define D3DERR_INVALIDCALL 0x8876086cu
#define DIRTY(d, field) ((void)(d), (void)sizeof(field), ++dirty)
static void *host_or_null(uint32_t guest)
{
    ++lookups;
    if (!guest) return NULL;
    assert(guest < 256); objects[guest].guest = guest;
    return &objects[guest];
}
static void bind_ref(void **dst, void *src)
{
    if (*dst == src) return;
    if (*dst) --((void_com_object *)*dst)->refs;
    if (src) ++((void_com_object *)src)->refs;
    *dst = src;
}
#define d3d_ref_set bind_ref
/* Texture ownership is exercised by test_rhi_texture; this fixture isolates state. */
#include "rhi_commands.h"
typedef struct d3d_texture { void_com_object com; } d3d_texture;
struct d3d_texture *rhi_texture_resolve(uint32_t guest) { return host_or_null(guest); }
void rhi_texture_event(unsigned event, uint64_t count) { (void)event; (void)count; }
void rhi_texture_check(int equal) { assert(equal); }
/* ADAPTERS */
enum { RHI_SAMPLER, RHI_BLEND, RHI_STENCIL, RHI_DEPTH, RHI_RASTER, RHI_COLOR_ENABLE,
       RHI_COLOR_MASK, RHI_STREAM, RHI_SHADERS, RHI_SCISSOR, RHI_COUNT };
static uint64_t rhi_calls[RHI_COUNT], rhi_native_calls[RHI_COUNT];
enum { RHI_FB_VIEWPORT, RHI_FB_SCISSOR, RHI_FB_RT, RHI_FB_RENDER_STATE, RHI_FB_RASTER, RHI_FB_COLOR_WRITE,
       RHI_FB_SAMPLER, RHI_FB_STREAM, RHI_FB_SHADER_BIND, RHI_FB_CONSTANTS, RHI_FB_DRAW, RHI_FB_COUNT };
static unsigned rhi_fallback_kind;
static int rhi_native_lossy_skip_enabled(void) { return 0; }
static void rhi_note_native_fallback(const char *reason) { (void)reason; }
static d3d_device *rhi_device(uint32_t guest)
{ return guest == 0x100 && !device.recording ? &device : NULL; }
static const char *rhi_trace_device_reason(uint32_t guest) { (void)guest; return "fixture"; }
static int d3d_trace_active(void) { return 0; }
#define RHI_STATE_FALLBACK(reason) ((void)(reason), rhi_state_event(RHI_STATE_FALLBACK))
static void rhi_return(uint32_t sp, uint32_t pop, uint32_t result) { g_eax = result; g_esp = sp + pop + 4; }
static void rhi_check(int which, const char *what, uint32_t index, uint32_t have, uint32_t want)
{ (void)which; (void)what; (void)index; mismatch += have != want; }
static void sub_01596FD0(void), sub_01596EA0(void), sub_01596E40(void), sub_01596900(void);
static void sub_01597200(void), sub_01597230(void), sub_01596C80(void), sub_01596890(void), sub_01597E70(void);
static d3d_state *target_state(d3d_device *d) { return d->recording ? &d->recording->state : &d->st; }
static void sub_01596A00(void) { assert(0); }
/* SCISSOR */
/* APPLY */
/* CAPTURE */
/* HOOKS */
typedef struct { uint32_t states[64], depth, stencil, samples, colors; } vk_pipeline_key;
struct image { uint32_t aspect, samples; };
typedef struct { image *image; } vk_attachment;
typedef struct { vk_attachment depth, color[4]; } vk_targets;
static vk_attachment vk_surface(surface *s) { return (vk_attachment){s ? s->vk : NULL}; }
static struct { struct { int fillModeNonSolid; } features; } vk = {{1}};
#define VK_IMAGE_ASPECT_STENCIL_BIT 2
#define VK_SAMPLE_COUNT_1_BIT 1
/* BACKENDS */
static void original_rs(const uint8_t *states, unsigned count)
{
    ++originals;
    uint32_t object = MEM32(g_esp + 4);
    for (unsigned i = 0; i < count; ++i) api_set_render_state(&device, states[i], MEM32(object + i * 4));
    rhi_return(g_esp, 4, D3D_OK);
}
static void sub_01596FD0(void) { static const uint8_t s[] = {27,171,19,20,206,209,207,208,15,25,24}; original_rs(s,11); }
static void sub_01596EA0(void) { static const uint8_t s[] = {52,185,56,53,54,55,189,186,187,188,58,59,57}; original_rs(s,13); }
static void sub_01596E40(void) { static const uint8_t s[] = {7,14,23}; original_rs(s,3); }
static void original_raster(int immediate)
{
    ++originals;
    uint32_t object = MEM32(g_esp + 4), bias;
    assert(rhi_raster_bias(object, &bias));
    uint32_t fill = MEM32(object), cull = MEM32(object + 4);
    if (immediate) { fill = fill < 2 ? fill + 1 : 3; cull = cull == 1 ? 2 : cull == 2 ? 3 : 1; }
    api_set_render_state(&device,8,fill); api_set_render_state(&device,22,cull);
    api_set_render_state(&device,195,bias); api_set_render_state(&device,175,MEM32(object+12));
    rhi_return(g_esp,4,D3D_OK);
}
static void sub_01596900(void) { original_raster(0); }
void sub_015912C0(void) { original_raster(1); }
static void sub_01597200(void) { ++originals; api_set_render_state(&device,168,MEM32(g_esp+4)?15:0); rhi_return(g_esp,4,0); }
static void sub_01597230(void) { ++originals; api_set_render_state(&device,168,MEM32(g_esp+4)&15); rhi_return(g_esp,4,0); }
static void sub_01596C80(void)
{
    ++originals;
    uint32_t stage=MEM32(g_esp+8), state=MEM32(g_esp+16), tex=MEM32(g_esp+20);
    api_set_texture(&device,stage,MEM32(tex-4)); api_set_sampler_state(&device,stage,11,MEM32(tex)&1);
    for (unsigned i=0;i<7;++i) api_set_sampler_state(&device,stage,rhi_sampler_types[i],MEM32(state+4*i));
    rhi_return(g_esp,20,0);
}
static void sub_01596890(void)
{
    ++originals;
    uint32_t n=MEM32(g_esp+4), buffer=MEM32(g_esp+8);
    api_set_stream_source(&device,n,buffer?buffer-4:0,0,MEM32(g_esp+12));
    api_set_stream_source_freq(&device,n,rhi_stream_frequency(MEM32(g_esp+16),MEM32(g_esp+24)));
    rhi_return(g_esp,24,0);
}
static void sub_01597E70(void)
{
    ++originals;
    uint32_t object=MEM32(g_esp+4);
    api_set_vertex_declaration(&device,MEM32(object)); api_set_vertex_shader(&device,MEM32(object+4));
    api_set_pixel_shader(&device,MEM32(object+8)?MEM32(object+8):99); rhi_return(g_esp,4,0);
}
static uint32_t created_ref;
static unsigned create_words;
static void original_create(void)
{
    memcpy(GPTR(created_ref),GPTR(MEM32(g_esp+8)),create_words*4);
    MEM32(created_ref-4)=1; MEM32(MEM32(g_esp+4))=created_ref;
    rhi_return(g_esp,8,MEM32(g_esp+4));
}
static void original_destroy(RhiRefKind kind)
{
    assert(!rhi_state_find(g_ecx,kind)); rhi_return(g_esp,4,g_ecx);
}
#define ORIGINAL_LIFETIME(create,destroy,kind) \
    void sub_##create(void) { original_create(); } \
    void sub_##destroy(void) { original_destroy(kind); }
ORIGINAL_LIFETIME(01591440,01591560,RHI_REF_SAMPLER)
ORIGINAL_LIFETIME(015915C0,01591680,RHI_REF_RASTER)
ORIGINAL_LIFETIME(015916E0,01591770,RHI_REF_DEPTH)
ORIGINAL_LIFETIME(015917D0,015918D0,RHI_REF_STENCIL)
ORIGINAL_LIFETIME(01591930,01591A80,RHI_REF_BLEND)
void rhi_shadow_retire(uint32_t guest,RhiRefKind kind)
{ RhiHandle h=rhi_refs_retire(guest,kind); assert(h); rhi_refs_reclaim(h); }
/* LIFETIME */
static void call(void_fn fn, uint32_t arg)
{ g_esp=0x200; g_ecx=0x100; MEM32(g_esp+4)=arg; fn(); }
static uint32_t bits(float f) { uint32_t b; memcpy(&b,&f,4); return b; }
static void *mirror_context_churn(void *unused)
{
    (void)unused;
    int mirror;
    RhiConstantData data={0};
    for (unsigned i=0;i<5000;++i) {
        assert(rhi_context_constants(&mirror,&data));
        rhi_context_forget(&mirror);
    }
    return NULL;
}
int main(void)
{
    bound_clear();
    RhiStateCache *stable=rhi_context_states(&device);
    pthread_t mirror_thread;
    assert(!pthread_create(&mirror_thread,NULL,mirror_context_churn,NULL));
    for(unsigned i=0;i<10000;++i) assert(rhi_context_states(&device)==stable);
    assert(!pthread_join(mirror_thread,NULL));
    image attachment={2,1};vk_targets targets={.depth={&attachment},.color={{&attachment}}};
    const void_fn setters[]={rhi_set_blend_state,rhi_set_stencil_state,rhi_set_depth_state,rhi_set_rasterizer_state};
    const void_fn creates[]={rhi_blend_create,rhi_stencil_create,rhi_depth_create,rhi_raster_create,rhi_sampler_create};
    const void_fn destroys[]={rhi_blend_destroy,rhi_stencil_destroy,rhi_depth_destroy,rhi_raster_destroy,rhi_sampler_destroy};
    const unsigned counts[]={11,13,3,4,7};
    for (unsigned k=0;k<5;++k) {
        uint32_t ref=0x1008+0x100*k;
        for(unsigned i=0;i<13;++i) MEM32(0x800+4*i)=i+1;
        if(k==3) { MEM32(0x808)=bits(-0.25f); MEM32(0x80c)=bits(-2.0f); }
        created_ref=ref;create_words=counts[k];MEM32(0x208)=0x800;
        call(creates[k],0x700); assert(MEM32(0x700)==ref && g_eax==0x700 && g_esp==0x20c);
        RhiStateBlock *b=rhi_state_find(ref,RHI_REF_BLEND+k); assert(b && b->count==counts[k]);
    }
    api_set_render_state(&device,194,1);api_set_render_state(&device,152,1);api_set_render_state(&device,136,1);
    for(unsigned k=0;k<4;++k) {
        uint32_t ref=0x1008+0x100*k;
        call(setters[k],ref);assert(g_esp==0x208 && !g_eax);
        unsigned before=dirty;
        uint64_t counters[RHI_STATE_COUNTERS];rhi_state_counters(counters);uint64_t probes=counters[RHI_STATE_LOOKUP];
        for(unsigned j=0;j<100000;++j)call(setters[k],ref);
        rhi_state_counters(counters);assert(dirty==before && counters[RHI_STATE_LOOKUP]==probes);
        RhiStateBlock *b=rhi_state_find(ref,RHI_REF_BLEND+k);
        unsigned state=b->state[0];uint32_t value=b->value[0];
        api_set_render_state(&device,state,999);call(setters[k],ref);assert(device.st.rs[state]==value);
        vk_pipeline_key native_key={0}, legacy_key={0};vk_raster_key(&native_key,&device,&targets);
        raster_state_key gl_native=capture_gl_state_key(&device);
        rhi_mode=2;unsigned old=originals;call(setters[k],ref);assert(originals==old+1 && !mismatch);rhi_mode=1;
        vk_raster_key(&legacy_key,&device,&targets);raster_state_key gl_legacy=capture_gl_state_key(&device);
        assert(!memcmp(&native_key,&legacy_key,sizeof native_key) && !memcmp(&gl_native,&gl_legacy,sizeof gl_native));
    }
    assert(device.st.rs[194]==1 && device.st.rs[152]==1 && device.st.rs[136]==1);
    assert(device.st.rs[185]==2 && device.st.rs[189]==7 && device.st.rs[57]==13);
    assert(device.st.rs[15]==9 && device.st.rs[25]==10 && device.st.rs[24]==11);
    MEM32(RHI_DEPTH_BIAS_OFFSET)=bits(0.5f);call(rhi_set_rasterizer_state,0x1308);
    assert(device.st.rs[195]==bits(0.25f) && device.st.rs[175]==bits(-2.0f));
    MEM32(0x808)=bits(-0.75f);MEM32(0x800)=1;MEM32(0x804)=2;
    call(rhi_set_rasterizer_immediate,0x800);assert(device.st.rs[8]==2 && device.st.rs[22]==3 && device.st.rs[195]==bits(-0.25f));
    rhi_mode=2;call(rhi_set_rasterizer_immediate,0x800);assert(!mismatch);rhi_mode=1;
    call(rhi_set_rasterizer_state,0x1308);assert(device.st.rs[195]==bits(0.25f));
    /* V4/2: compare the immutable raster snapshot, not edited guest fields. */
    uint32_t saved_cull=MEM32(0x130c); MEM32(0x130c)=99;
    rhi_mode=2; call(rhi_set_rasterizer_state,0x1308);assert(mismatch==1);
    mismatch=0;rhi_mode=1;MEM32(0x130c)=saved_cull;
    call(rhi_set_rasterizer_state,0x1308);assert(device.st.rs[22]==saved_cull);
    unsigned untouched=dirty;assert(!rhi_state_apply(&device,0x1308,RHI_REF_RASTER,bits(NAN)) && dirty==untouched);
    /* Global scissor override wins without perturbing unrelated immutable blocks. */
    MEM32(0x208)=10;MEM32(0x20c)=20;MEM32(0x210)=50;MEM32(0x214)=80;
    MEM32(0x01DEE008u)=1;call(rhi_set_scissor,1);assert(!device.st.rs[174]);
    MEM32(0x01DEE008u)=0;call(rhi_set_scissor,1);assert(device.st.rs[174]==1 && device.st.scissor[2]==40 && device.st.scissor[3]==60);
    uint64_t trace_before[RHI_STATE_COUNTERS],trace_after[RHI_STATE_COUNTERS];
    rhi_state_counters(trace_before);call(rhi_set_scissor,1);rhi_state_counters(trace_after);
    assert(trace_after[RHI_STATE_SKIP]==trace_before[RHI_STATE_SKIP]+1);
    api_set_render_state(&device,168,0);rhi_state_counters(trace_before);
    call(rhi_set_color_write_mask,15);call(rhi_set_color_write_mask,15);rhi_state_counters(trace_after);
    assert(trace_after[RHI_STATE_APPLY]==trace_before[RHI_STATE_APPLY]+1 && trace_after[RHI_STATE_SKIP]==trace_before[RHI_STATE_SKIP]+1);
    /* Whole sampler+texture key, including vertex slots and mutable sRGB bit. */
    MEM32(0x6fc)=30;MEM32(0x700)=1;
    for(unsigned stage=0;stage<2;++stage) {
        MEM32(0x208)=stage?257:0;MEM32(0x210)=0x1408;MEM32(0x214)=0x700;
        call(rhi_set_sampler_state,0);unsigned before=dirty,probes=lookups;
        call(rhi_set_sampler_state,0);assert(dirty==before && lookups==probes);
        /* Rebind only the texture. api_set_texture invalidates the combined
         * key, but the immutable sampler must survive without another probe. */
        rhi_state_counters(trace_before);
        MEM32(0x6fc)=31;call(rhi_set_sampler_state,0);
        rhi_state_counters(trace_after);
        assert(trace_after[RHI_STATE_LOOKUP]==trace_before[RHI_STATE_LOOKUP]);
        assert(rhi_states(&device)->sampler[stage?16:0].guest==0x1408);
        MEM32(0x6fc)=30;call(rhi_set_sampler_state,0);
        int slot=stage?16:0;assert(device.st.ss[slot][11]==1);
        api_set_sampler_state(&device,stage?257:0,1,999);call(rhi_set_sampler_state,0);assert(device.st.ss[slot][1]==4);
        MEM32(0x700)=0;call(rhi_set_sampler_state,0);assert(!device.st.ss[slot][11]);MEM32(0x700)=1;
        rhi_mode=2;call(rhi_set_sampler_state,0);assert(!mismatch);rhi_mode=1;
    }
    uint32_t sampler_mag=MEM32(0x1408);MEM32(0x1408)=99;
    rhi_mode=2;call(rhi_set_sampler_state,0);assert(mismatch==1);
    mismatch=0;rhi_mode=1;MEM32(0x1408)=sampler_mag;call(rhi_set_sampler_state,0);
    /* BSS transitions preserve default PS creation and invalidate on legacy changes. */
    rhi_refs_create(RHI_REF_BSS,0x1800,0x1808,NULL,20);
    MEM32(0x1808)=40;MEM32(0x180c)=41;MEM32(0x1810)=42;
    call(rhi_set_bound_shader_state,0x1808);unsigned before=lookups;
    call(rhi_set_bound_shader_state,0x1808);assert(lookups==before);
    api_set_pixel_shader(&device,43);call(rhi_set_bound_shader_state,0x1808);assert(device.st.ps==&objects[42]);
    MEM32(0x1810)=0;rhi_states(&device)->bss=0;before=originals;
    call(rhi_set_bound_shader_state,0x1808);assert(originals==before+1 && device.st.ps==&objects[99]);
    /* V4/1: a missed creation must never cache an address without a generation. */
    MEM32(0x1908)=40;MEM32(0x190c)=41;MEM32(0x1910)=42;
    call(rhi_set_bound_shader_state,0x1908);assert(!rhi_states(&device)->bss);
    rhi_refs_create(RHI_REF_BSS,0x1900,0x1908,NULL,20);MEM32(0x1910)=0;
    before=originals;call(rhi_set_bound_shader_state,0x1908);
    assert(originals==before+1 && device.st.ps==&objects[99]);
    rhi_refs_create(RHI_REF_BSS,0x1a00,0x1a08,NULL,20);
    MEM32(0x1a08)=40;MEM32(0x1a0c)=41;MEM32(0x1a10)=43;MEM32(0x1810)=42;
    rhi_state_counters(trace_before);call(rhi_set_bound_shader_state,0x1a08);call(rhi_set_bound_shader_state,0x1808);
    rhi_state_counters(trace_after);assert(trace_after[RHI_STATE_LOOKUP]==trace_before[RHI_STATE_LOOKUP]+2);
    rhi_state_counters(trace_before);call(rhi_set_bound_shader_state,0x1808);rhi_state_counters(trace_after);
    assert(trace_after[RHI_STATE_LOOKUP]==trace_before[RHI_STATE_LOOKUP]);
    /* Stream frequency is part of the batch key and must survive unchanged buffers. */
    rhi_refs_create(RHI_REF_VERTEX,50,54,NULL,128);
    MEM32(0x208)=54;MEM32(0x20c)=16;MEM32(0x210)=0;MEM32(0x218)=7;
    call(rhi_set_stream_source,0);assert(device.st.stream_freq[0]==0x40000007);
    before=lookups;call(rhi_set_stream_source,0);assert(lookups==before);
    MEM32(0x210)=1;call(rhi_set_stream_source,0);assert(device.st.stream_freq[0]==0x80000001);
    api_set_stream_source_freq(&device,0,1);call(rhi_set_stream_source,0);assert(device.st.stream_freq[0]==0x80000001);
    /* Recording does not perturb live blocks; Apply's invalidation forces rebind. */
    d3d_stateblock sb={.dev=&device};device.recording=&sb;before=device.st.rs[27];
    api_set_render_state(&device,27,777);assert(device.st.rs[27]==before && sb.rec_rs[27]);device.recording=NULL;
    d3d_stateblock_apply(&sb);assert(device.st.rs[27]==777);call(rhi_set_blend_state,0x1008);assert(device.st.rs[27]==1);
    /* V4/3: recording/capturing either stream half leaves the other live. */
    d3d_stateblock freq={.dev=&device};device.recording=&freq;
    api_set_stream_source_freq(&device,1,0x80000001u);device.recording=NULL;
    api_set_stream_source(&device,1,51,4,12);api_set_stream_source_freq(&device,1,1);
    d3d_stateblock_apply(&freq);
    assert(device.st.stream_freq[1]==0x80000001u && device.st.streams[1]==&objects[51] && device.st.stream_stride[1]==12);
    api_set_stream_source_freq(&device,1,7);rhi_stateblock_capture(&freq);
    assert(freq.state.stream_freq[1]==7 && !freq.state.streams[1]);
    api_set_stream_source_freq(&device,1,1);d3d_stateblock_apply(&freq);assert(device.st.stream_freq[1]==7);
    d3d_stateblock source={.dev=&device};device.recording=&source;
    api_set_stream_source(&device,1,52,8,16);device.recording=NULL;
    api_set_stream_source_freq(&device,1,1);d3d_stateblock_apply(&source);
    assert(device.st.stream_freq[1]==1 && device.st.streams[1]==&objects[52]);
    api_set_stream_source(&device,1,53,12,20);source.state.stream_freq[1]=123;
    rhi_stateblock_capture(&source);assert(source.state.stream_freq[1]==123 && source.state.streams[1]==&objects[53]);
    api_set_stream_source_freq(&device,1,3);d3d_stateblock_apply(&source);
    assert(device.st.stream_freq[1]==3 && device.st.stream_stride[1]==20);
    d3d_stateblock both={.dev=&device};device.recording=&both;
    api_set_stream_source_freq(&device,1,0x80000001u);api_set_stream_source(&device,1,54,0,24);device.recording=NULL;
    d3d_stateblock_apply(&both);assert(device.st.stream_freq[1]==0x80000001u && device.st.streams[1]==&objects[54]);
    d3d_stateblock preset={.dev=&device};preset.rec_stream[1]=1;
    rhi_stateblock_capture(&preset);api_set_stream_source_freq(&device,1,1);d3d_stateblock_apply(&preset);
    assert(device.st.stream_freq[1]==0x80000001u && device.st.streams[1]==&objects[54]);
    rhi_state_counters(trace_before);api_set_stream_source(&device,1,55,0,24);api_set_stream_source(&device,1,54,0,24);
    rhi_state_counters(trace_after);assert(trace_after[RHI_STATE_LOOKUP]==trace_before[RHI_STATE_LOOKUP]+2);
    /* Destroy invalidates before guest-address reuse, even with cached bindings. */
    RhiHandle old=rhi_state_find(0x1008,RHI_REF_BLEND)->handle;
    for(unsigned k=0;k<5;++k) {g_ecx=0x1000+k*0x100;g_esp=0x200;destroys[k]();}
    assert(!rhi_states(&device)->render[0].guest && !rhi_states(&device)->sampler[0].guest);
    uint32_t fields[13]={333};rhi_state_create(RHI_REF_BLEND,0x1008,fields);
    assert(rhi_state_find(0x1008,RHI_REF_BLEND)->handle!=old);call(rhi_set_blend_state,0x1008);assert(device.st.rs[27]==333);
    rhi_mode=0;before=originals;call(rhi_set_blend_state,0x1008);assert(originals==before+1);rhi_mode=1;
    uint64_t counters[RHI_STATE_COUNTERS];rhi_state_counters(counters);assert(counters[RHI_STATE_SKIP]>=400000 && counters[RHI_STATE_FALLBACK]>0);
    assert(!mismatch);
    puts("PASS state decode/lifetime, 400000 redundant binds, legacy invalidation, mode 2, bias, stencil/alpha/sRGB, sampler/BSS/stream batches");
    return 0;
}
