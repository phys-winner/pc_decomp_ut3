#include <GLES3/gl32.h>
#include "rhi_constants.inc"
#include "rhi_commands.h"
#include <assert.h>
#include <limits.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct { unsigned bits, stencil; } d3d_format;
typedef struct d3d_surface { d3d_format *fmt; } d3d_surface;
typedef struct d3d_shader { int tag; } d3d_shader;
typedef struct d3d_vertex_element { uint16_t stream, offset; uint8_t type, method, usage, usage_index; } d3d_vertex_element;
typedef struct d3d_decl { int count; d3d_vertex_element elements[16]; } d3d_decl;
typedef struct d3d_buffer {
    uint32_t size, format; GLuint gl;
    int dirty_pages, rt_locks;
    uintptr_t rt_shadow;
    uint32_t bounds_start, bounds_count, bounds_format, bounds_lo, bounds_hi;
} d3d_buffer;
/* STATE_LAYOUT */
typedef struct d3d_device {
    d3d_state st;
    RhiConstants *constants;
    d3d_surface *rt[4], *ds, *backbuffer;
    uint32_t frame;
    int fbo_dirty;
} d3d_device;
#define BUF_RT(b) (b)
#define GPTR(p) ((void *)(uintptr_t)(p))
#define FB_UNKNOWN UINT_MAX
static d3d_device device;
#define RDEV (&device)
int rhi_trace_enabled;
static int d3d_vk_active;
static uint64_t route_counts[2], compares, mismatches;
static void rhi_gles_route_count(int direct) { ++route_counts[!!direct]; }
void rhi_draw_count(uint32_t bytes, int compare, int mismatch)
{ (void)bytes; compares += compare; mismatches += mismatch; }
static void void_log(const char *format, ...) { assert(strstr(format, "mismatch") || strstr(format, "index buffer")); }

typedef struct { char name[48]; uint64_t args[10]; unsigned count; } Call;
static Call calls[4096], expected_calls[4096];
static unsigned call_count, next_buffer = 100;
static void record_call(const char *name, const uint64_t *args, unsigned count)
{
    assert(call_count < 4096 && count <= 10);
    Call *c = &calls[call_count++]; memset(c, 0, sizeof *c);
    snprintf(c->name, sizeof c->name, "%s", name); c->count = count;
    memcpy(c->args, args, count * sizeof *args);
}
static uint64_t float_bits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
/* MOCK_GL */
static int raster_state_valid;
static void ui_rect(d3d_device *d, const uint32_t in[4], uint32_t out[4])
{ (void)d; memcpy(out, in, 16); }
static void ui_scissor(d3d_device *d, int x, int y, int w, int h)
{ (void)d; glScissor(x,y,w,h); }
static GLenum compare(uint32_t value) { return GL_NEVER + (value ? value - 1 : 7); }
static GLenum blend_factor(uint32_t value, int alpha) { return value + alpha * 100; }
static GLenum blend_op(uint32_t value) { return value + 200; }
static GLenum stencil_op(uint32_t value) { return value + 300; }
static float u2f(uint32_t value) { float f; memcpy(&f, &value, 4); return f; }
/* STATE */
static void draw_compare_result(uint64_t have, uint64_t want);
/* ATTRIBUTES */
static void d3d_buffer_flush(d3d_buffer *b)
{ record_call("flush-full", (uint64_t[]){b->gl}, 1); }
static void d3d_buffer_flush_range(d3d_buffer *b, uint32_t lo, uint32_t hi)
{ assert(lo < hi && hi <= b->size); record_call("flush-range", (uint64_t[]){b->gl,lo,hi}, 3); }
/* GEOMETRY */
static GLuint ring_buffer = 44, stream_vbos[16], up_vbo, up_ibo, elem_buffer;
static uint32_t stream_ring[16], sparse_ring_at;
static uint8_t ring_data[1 << 20], expected_ring[1 << 20];
static uint32_t ring_used;
static uint8_t *ring_alloc(uint32_t bytes, uint32_t *offset)
{
    uint32_t at = (ring_used + 15u) & ~15u;
    if (at + bytes > sizeof ring_data) return NULL;
    *offset = at; ring_used = at + bytes; return ring_data + at;
}
static void draw_stream_upload(unsigned stream, uint32_t size, const void *data)
{
    uint8_t *dst = ring_alloc(size, &stream_ring[stream]); assert(dst); memcpy(dst, data, size);
}
static uint64_t vb_sparse_calls, vb_sparse_saved, vb_upload_calls, vb_upload_bytes, vb_upload_frame_bytes, draw_calls;
static uint32_t enabled_attribs;
/* SPARSE */
typedef struct { GLuint buffer; GLint size; GLenum type; GLboolean norm; GLsizei stride; uintptr_t offset; GLuint divisor; } attr_state;
static attr_state attr_cache[16];
static int attr_cache_ready;
static unsigned program_bound, texture_bound;
static int shader_usage[2] = {0, 5}, shader_index[2];
static void d3d_gl_bind_targets(d3d_device *d)
{ if (d->fbo_dirty) { record_call("bind-target", (uint64_t[]){1}, 1); d->fbo_dirty=0; } }
static int d3d_shader_bind2(d3d_device *d, d3d_shader *vs, d3d_shader *ps, int (*bgra)(d3d_device *,int,int),
    int *count, const int **usage, const int **index, uint32_t *ps_samplers, uint32_t *vs_samplers,
    const int **ps_types, const int **vs_types)
{
    (void)d;(void)vs;(void)ps;(void)bgra;
    if (!program_bound) { record_call("program",(uint64_t[]){17},1); program_bound=1; }
    *count=2; *usage=shader_usage; *index=shader_index; *ps_samplers=1; *vs_samplers=0; *ps_types=*vs_types=NULL; return 1;
}
static int d3d_ff_bind(d3d_device *d,int *count,int *usage,int *index,uint32_t *samplers)
{ (void)d; *count=2;memcpy(usage,shader_usage,sizeof shader_usage);memcpy(index,shader_index,sizeof shader_index);*samplers=1;return 1; }
static int bgra_of(d3d_device *d,int usage,int index) { (void)d;(void)usage;(void)index;return 0; }
static uint32_t srgb_mask(d3d_device *d,uint32_t mask) { (void)d;return mask; }
static void d3d_shader_upload(d3d_device *d,float x,float y,int func,float ref,uint32_t srgb)
{ (void)d;record_call("uniforms",(uint64_t[]){float_bits(x),float_bits(y),func,float_bits(ref),srgb},5); }
static void rhi_gl_sampler_uniforms(d3d_device *d) { (void)d; }
static void bind_texture(d3d_device *d,int slot,GLuint unit)
{ (void)d;if (!texture_bound) { record_call("texture",(uint64_t[]){slot,unit},2);texture_bound=1; } }
static void gpu_profile_begin(uint32_t frame) { (void)frame; }
static uint32_t up_draw_vertex_bytes(uint32_t count,int indexed,const void *indices,int i32,uint32_t stride)
{ (void)indexed;(void)indices;(void)i32;return count * stride; }
static int d3d_vk_draw(d3d_device *d,uint32_t primitive,uint32_t start,uint32_t count,int indexed,int32_t base,
    uint32_t index,const void *vertices,uint32_t stride,uint32_t bytes,const void *indices,int i32)
{ (void)d;(void)primitive;(void)start;(void)count;(void)indexed;(void)base;(void)index;(void)vertices;(void)stride;(void)bytes;(void)indices;(void)i32;abort(); }
/* KERNEL */
static void rhi_vk_compare_record(d3d_device *d, const RhiDrawRecord *a)
{ (void)d; (void)a; abort(); }
static void rhi_vk_compare_finish(void) { abort(); }
/* LEGACY */
/* DIRECT */
typedef struct { d3d_surface *rt[4], *ds, *backbuffer; } targets_t;
#define TARGETS_AT ((uint32_t)((sizeof(d3d_state) + 63u) & ~63u))
#define CONSTANTS_LO ((uint32_t)offsetof(d3d_state, vs_f))
#define CONSTANTS_HI ((uint32_t)offsetof(d3d_state, viewport))
/* DECODE */
static const uint8_t *d3d_rt_decode_draw_state(d3d_device *d,const void *args)
{ return decode_draw_state(d,args,1); }
/* COMPARE */

static d3d_buffer buffers[3];
static d3d_decl declaration;
static d3d_shader vs, ps;
static uint8_t vertex_data[32768], instance_data[256];
static uint16_t index_data[64];
static void reset_backend(void)
{
    call_count=ring_used=0; next_buffer=100; memset(ring_data,0,sizeof ring_data);
    memset(attr_cache,0,sizeof attr_cache); attr_cache_ready=0; enabled_attribs=0;
    memset(stream_ring,0,sizeof stream_ring);memset(stream_vbos,0,sizeof stream_vbos);
    up_ibo=up_vbo=elem_buffer=0;program_bound=texture_bound=0;
    raster_state_valid=0;rhi_gles_raster_dirty=1;rhi_gles_resources_dirty=1;device.fbo_dirty=1;
    for (unsigned i=0;i<3;++i) buffers[i].bounds_count=0;
}
static void setup(void)
{
    memset(&device,0,sizeof device);memset(buffers,0,sizeof buffers);
    buffers[0]=(d3d_buffer){.gl=10,.size=sizeof vertex_data,.rt_shadow=(uintptr_t)vertex_data};
    buffers[1]=(d3d_buffer){.gl=11,.size=sizeof instance_data,.rt_shadow=(uintptr_t)instance_data};
    buffers[2]=(d3d_buffer){.gl=12,.size=sizeof index_data,.format=101,.rt_shadow=(uintptr_t)index_data};
    for (unsigned i=0;i<sizeof vertex_data;++i) vertex_data[i]=(uint8_t)i;
    for (unsigned i=0;i<64;++i) index_data[i]=i%3+4;
    declaration=(d3d_decl){.count=2,.elements={{0,0,2,0,0,0},{1,0,0,0,5,0}}};
    device.st.decl=&declaration;device.st.vs=&vs;device.st.ps=&ps;
    device.st.streams[0]=&buffers[0];device.st.streams[1]=&buffers[1];device.st.indices=&buffers[2];
    device.st.stream_stride[0]=16;device.st.stream_stride[1]=4;
    device.st.viewport[2]=640;device.st.viewport[3]=480;device.st.viewport_z[1]=1;
    device.st.rs[23]=4;device.st.rs[22]=1;device.st.rs[168]=15;
    reset_backend();
}
static int legacy_draw(const RhiDrawRecord *a)
{
    int indexed=!!(a->flags&RHI_DRAW_INDEXED_BIT);
    return gl_draw(&device,a->primitive,indexed?0:a->start,rhi_draw_vertex_count(a),a->primitives,
        indexed,a->base_vertex,indexed?a->start:0,a->min_index,NULL,0,0,NULL,0);
}
static unsigned sequence(const RhiDrawRecord *a,int direct,int repeat)
{
    for (int i=0;i<repeat;++i) assert(direct?rhi_gl_draw_record(&device,a):legacy_draw(a));
    return call_count;
}
static void parity(RhiDrawRecord draw,int repeat)
{
    reset_backend(); unsigned count=sequence(&draw,0,repeat), bytes=ring_used;
    memcpy(expected_calls,calls,count*sizeof *calls);memcpy(expected_ring,ring_data,bytes);
    reset_backend(); assert(sequence(&draw,1,repeat)==count);
    assert(!memcmp(expected_calls,calls,count*sizeof *calls));assert(ring_used==bytes);
    assert(!memcmp(expected_ring,ring_data,bytes));
}
static void prepare_compare(RhiDrawRecord a,int corrupt_state)
{
    struct { RhiDrawRecord draw; uint16_t end[2]; } record={a,{0,0}};
    run_compare_candidate(&record);
    if (corrupt_state) { device.st.rs[19]++; rhi_gles_state_changed(offsetof(d3d_state,rs[19]),4); }
}
static void exercise_compare_draw(RhiDrawRecord a,int bad_count)
{
    compare_draw_args actual={0};int indexed=!!(a.flags&RHI_DRAW_INDEXED_BIT);
    actual.draw=(draw_args){a.primitive,indexed?0:a.start,rhi_draw_vertex_count(&a)-bad_count,a.primitives,
        a.base_vertex,indexed?a.start:0,a.min_index,indexed,0,0,0,0,0};
    actual.num_vertices=a.num_vertices;run_draw_compare(&actual);
}
static void test_compare(void)
{
    setup();RhiDrawRecord a={4,2,0,77,2,91,RHI_DRAW_INDEXED_BIT,4};
    uint64_t before=mismatches;prepare_compare(a,0);exercise_compare_draw(a,0);
    assert(mismatches==before && !rhi_gles_compare_pending);
    prepare_compare(a,1);exercise_compare_draw(a,0);assert(mismatches>=before+2);
    before=mismatches;prepare_compare(a,0);exercise_compare_draw(a,1);assert(mismatches>=before+2);
    /* Lowered-call negative control: a wrong base/range/type/offset is counted. */
    RhiGlesResources v=rhi_gles_resources(&device);
    RhiGlesGeometry g={4,6,0,0,0,1,0,0,0};
    prepare_compare(a,0);RhiGlesCall c=rhi_gles_lower(&a,&v,rhi_draw_vertex_count(&a),&g);c.offset++;
    before=mismatches;rhi_gles_compare_call(&c,&g);assert(mismatches==before+1);
    prepare_compare(a,0);rhi_gles_compare_raster ^= 1;
    before=mismatches;unsigned gl_before=call_count;rhi_gles_compare_state(&v);
    assert(mismatches==before+1 && call_count==gl_before);run_compare_finish(NULL);
    /* No backend work is issued for zero primitives, including strips. */
    for (unsigned p=1;p<=6;++p) { a.primitive=p;a.primitives=0;reset_backend();parity(a,2);assert(!call_count && !ring_used); }
}
static void test_invalidation(void)
{
    setup(); RhiDrawRecord a={4,1,0,0,0,0,0,0};
    assert(rhi_gl_draw_record(&device,&a));unsigned cold=call_count;
    assert(rhi_gl_draw_record(&device,&a));assert(call_count-cold<10);
    RhiGlesResources v=rhi_gles_resources(&device);raster_state_key held=raster_state_held;
    device.st.rs[27]=1;rhi_gles_state_changed(offsetof(d3d_state,rs[27]),4);rhi_gles_apply_state(&v,1);
    assert(memcmp(&held,&raster_state_held,sizeof held));
    rhi_gles_state_changed(offsetof(d3d_state,vs_f[0]),16);assert(!rhi_gles_raster_dirty);
    device.st.viewport[0]=13;rhi_gles_state_changed(offsetof(d3d_state,viewport),4);rhi_gles_apply_state(&v,1);
    assert(raster_state_held.viewport[0]==13);
    device.st.scissor[2]=23;rhi_gles_state_changed(offsetof(d3d_state,scissor),16);rhi_gles_apply_state(&v,1);
    assert(raster_state_held.scissor[2]==23);
    d3d_format fmt={16,1};d3d_surface depth={&fmt};device.ds=&depth;
    rhi_gles_state_changed(TARGETS_AT,sizeof(targets_t));v=rhi_gles_resources(&device);rhi_gles_apply_state(&v,1);
    assert(raster_state_held.depth[0] && raster_state_held.depth[1] && raster_state_held.depth[2]);
    raster_state_valid=0;call_count=0;rhi_gles_apply_state(&v,1);assert(call_count);
}
static void consumer_patch(uint32_t offset,const void *data,uint32_t bytes)
{
    uint8_t patch[128]={0};assert(bytes+8<=sizeof patch && !(offset%4) && !(bytes%4));
    uint16_t header[2]={offset/4,bytes/4};memcpy(patch,header,4);memcpy(patch+4,data,bytes);
    (void)decode_draw_state(&device,patch,0);
}
static void test_resource_view(void)
{
    setup();const RhiGlesResources *v=rhi_gles_bound_resources(&device);
    assert(v->indices==&buffers[2] && !rhi_gles_resources_dirty);
    void *index=&buffers[1];consumer_patch(offsetof(d3d_state,indices),&index,sizeof index);
    assert(rhi_gles_resources_dirty);v=rhi_gles_bound_resources(&device);assert(v->indices==index);
    void *shader=NULL;consumer_patch(offsetof(d3d_state,vs),&shader,sizeof shader);
    assert(rhi_gles_bound_resources(&device)->vertex_shader==NULL);
    void *decl=NULL;consumer_patch(offsetof(d3d_state,decl),&decl,sizeof decl);
    assert(rhi_gles_bound_resources(&device)->declaration==NULL);
    uint32_t stride=24;consumer_patch(offsetof(d3d_state,stream_stride[0]),&stride,4);
    assert(!rhi_gles_resources_dirty && v->strides[0]==24);
    uint32_t view_x=19;consumer_patch(offsetof(d3d_state,viewport[0]),&view_x,4);
    assert(rhi_gles_raster_dirty && v->viewport[0]==19);
    d3d_format format={24,1};d3d_surface depth={&format};targets_t targets={.ds=&depth};
    consumer_patch(TARGETS_AT,&targets,sizeof targets);
    assert(rhi_gles_resources_dirty && rhi_gles_bound_resources(&device)->depth==&depth);
    RhiDrawRecord draw={4,1,0,0,0,0,0,4};prepare_compare(draw,0);assert(rhi_gles_compare_pending);
    run_compare_finish(NULL);assert(!rhi_gles_compare_pending);
}
static void transition_sequence(int direct)
{
    setup();RhiDrawRecord a={4,2,0,0,0,0,0,0};
    sequence(&a,direct,2);
    uint32_t enabled=1;consumer_patch(offsetof(d3d_state,rs[27]),&enabled,4);sequence(&a,direct,2);
    uint32_t scissor[4]={1,2,300,200};consumer_patch(offsetof(d3d_state,scissor),scissor,sizeof scissor);
    consumer_patch(offsetof(d3d_state,rs[174]),&enabled,4);sequence(&a,direct,2);
    uint32_t viewport[4]={3,4,320,240};consumer_patch(offsetof(d3d_state,viewport),viewport,sizeof viewport);
    sequence(&a,direct,2);
    /* A sampler-only span leaves raster suppression valid. */
    consumer_patch(offsetof(d3d_state,ss[0][1]),&enabled,4);sequence(&a,direct,2);
}
static void test_transitions(void)
{
    transition_sequence(0);unsigned n=call_count;memcpy(expected_calls,calls,n*sizeof *calls);
    transition_sequence(1);assert(call_count==n && !memcmp(calls,expected_calls,n*sizeof *calls));
}
static void test_up_records(void)
{
    setup();
    for (unsigned primitive=1;primitive<=6;++primitive)
    for (unsigned indexed=0;indexed<2;++indexed)
    for (unsigned width=2;width<=4;width+=2)
    for (unsigned count=0;count<=3;count+=3) {
        union { max_align_t alignment; uint8_t bytes[2048]; } storage={0};
        RhiUPRecord *up=(RhiUPRecord *)storage.bytes;
        up->draw=(RhiDrawRecord){primitive,count,0,0,0,0,
            RHI_DRAW_UP_BIT|(indexed?RHI_DRAW_INDEXED_BIT:0),0};
        unsigned elements=rhi_draw_vertex_count(&up->draw);
        up->draw.num_vertices=indexed?7:elements;
        up->stride=17;up->vertex_bytes=(indexed?7:elements)*17;
        up->index_bytes=indexed?elements*width:0;up->index32=indexed&&width==4;
        uint8_t *vertices=(uint8_t *)(up+1), *indices=vertices+((up->vertex_bytes+15u)&~15u);
        memcpy(vertices,vertex_data,up->vertex_bytes);
        for (unsigned i=0;i<elements&&indexed;++i) {
            uint32_t index=i%3+4;memcpy(indices+i*width,&index,width);
        }
        reset_backend();
        assert(gl_draw(&device,primitive,0,elements,count,indexed,0,0,0,vertices,
            up->stride,up->vertex_bytes,indexed?indices:NULL,up->index32));
        unsigned n=call_count, bytes=ring_used;
        memcpy(expected_calls,calls,n*sizeof *calls);memcpy(expected_ring,ring_data,bytes);
        unsigned record_bytes=(unsigned)(indices-storage.bytes)+up->index_bytes;
        reset_backend();assert(rhi_gles_draw_up_record(&device,up,record_bytes));
        assert(n==call_count&&!memcmp(expected_calls,calls,n*sizeof *calls));
        assert(bytes==ring_used&&!memcmp(expected_ring,ring_data,bytes));
    }
}
static const Call *last_call(const char *name)
{
    for (unsigned i=call_count;i;--i) if (!strcmp(calls[i-1].name,name)) return &calls[i-1];
    return NULL;
}
static void test_known_parameters(void)
{
    setup();RhiDrawRecord a={4,2,(uint32_t)-2,999,1,91,RHI_DRAW_INDEXED_BIT,0};
    assert(rhi_gl_draw_record(&device,&a));
    const Call *c=last_call("glDrawRangeElementsBaseVertex");assert(c);
    assert(c->args[0]==GL_TRIANGLES && c->args[1]==4 && c->args[2]==6 && c->args[3]==6);
    assert(c->args[4]==GL_UNSIGNED_SHORT && c->args[5]==2 && (int32_t)c->args[6]==-2);
    device.st.stream_freq[0]=0x40000005u;device.st.stream_freq[1]=0x80000002u;
    call_count=0;assert(rhi_gl_draw_record(&device,&a));c=last_call("glDrawElementsInstancedBaseVertex");assert(c);
    assert(c->args[1]==6 && c->args[4]==5 && (int32_t)c->args[5]==-2);
    c=last_call("glVertexAttribDivisor");assert(c && c->args[0]==1 && c->args[1]==2);
    unsigned instance_flush=0;
    for (unsigned i=0;i<call_count;++i) if (!strcmp(calls[i].name,"flush-range") && calls[i].args[0]==11)
        instance_flush += calls[i].args[1]==0 && calls[i].args[2]==12;
    assert(instance_flush==1);
    a.flags=0;a.start=17;call_count=0;assert(rhi_gl_draw_record(&device,&a));
    c=last_call("glDrawArraysInstanced");assert(c && c->args[1]==17 && c->args[2]==6 && c->args[3]==5);
    setup();a=(RhiDrawRecord){4,2,0,0,0,91,RHI_DRAW_INDEXED_BIT,0};
    for (unsigned i=0;i<64;++i) index_data[i]=i%3==0?4:i%3==1?900:1800;
    buffers[0].dirty_pages=1;device.st.stream_freq[1]=0x80000002u;
    assert(rhi_gl_draw_record(&device,&a));c=last_call("glDrawElementsInstancedBaseVertex");assert(c);
    assert(c->args[1]==6 && c->args[2]==GL_UNSIGNED_INT && c->args[4]==1 && c->args[5]==0);
}
static double monotonic_seconds(void)
{ struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9; }
static __attribute__((noinline)) void bench_state(const RhiGlesResources *v,int direct)
{ rhi_gles_apply_state(v,direct); }
static void state_cost_probe(void)
{
    setup();RhiGlesResources v=rhi_gles_resources(&device);rhi_gles_apply_state(&v,0);
    for (unsigned trial=0;trial<3;++trial) {
        double old_time=monotonic_seconds();
        for (unsigned i=0;i<1000000;++i) bench_state(&v,0);
        old_time=monotonic_seconds()-old_time;
        double new_time=monotonic_seconds();
        for (unsigned i=0;i<1000000;++i) bench_state(&v,1);
        new_time=monotonic_seconds()-new_time;
        printf("warm raster validation: legacy %.2f ns/draw, direct %.2f ns/draw (184-byte key, no GL calls)\n",
            old_time*1e3,new_time*1e3);
    }
}
static void test_fr8_fetch(void)
{
    setup();
    declaration.elements[0].type = 2; declaration.elements[0].offset = 0;
    union { max_align_t alignment; uint8_t bytes[256]; } storage = {0};
    RhiUPRecord *up = (RhiUPRecord *)storage.bytes;
    up->draw = (RhiDrawRecord){4,1,0,0,0,3,RHI_DRAW_UP_BIT,0};
    up->stride = 8; up->vertex_bytes = 24;
    assert(!rhi_gles_draw_up_record(&device, up, sizeof(*up)+32));
    assert(!gl_draw(&device,4,0,3,1,0,0,0,0,up+1,8,24,NULL,0));
    reset_backend(); up->stride = 16; up->vertex_bytes = 32;
    assert(!gl_draw(&device,4,0,3,1,0,0,0,0,up+1,16,32,NULL,0));
    reset_backend(); up->vertex_bytes = 48; declaration.elements[0].offset = 8;
    assert(!rhi_gles_draw_up_record(&device, up, sizeof(*up)+48));
    puts("PASS FR8.3 GLES stride/offset/copied-slice bounds");
}
/* Checked normal draws share raster suppression with unobserved UP/compat
 * work. FNV's offset basis here means no raster calls, not no geometry. */
static void test_fgles(void)
{
    for (unsigned route=0;route<5;++route) {
        if (getenv("FGLES_ROUTE") && route!=(unsigned)atoi(getenv("FGLES_ROUTE"))) continue;
        setup(); RhiDrawRecord a={4,1,0,0,0,0,0,0};
        prepare_compare(a,0);exercise_compare_draw(a,0);
        device.st.rs[23]=8;
        rhi_gles_state_changed(offsetof(d3d_state,rs[23]),4);
        union { max_align_t alignment; uint8_t bytes[128]; } storage={0};
        RhiUPRecord *up=(RhiUPRecord *)storage.bytes;
        up->draw=a;up->draw.flags=RHI_DRAW_UP_BIT;up->draw.num_vertices=3;
        up->stride=16;up->vertex_bytes=48;
        uint8_t *vertices=(uint8_t *)(up+1);
        uint16_t indices[3]={0,1,2};
        uint32_t indices32[3]={0,1,2};
        /* Bound legacy, UP, indexed UP and RH8 native UP all disturb the
         * same held key without participating in normal draw comparison. */
        if (route==0) assert(legacy_draw(&a));
        else if (route==4) assert(rhi_gles_draw_up_record(&device,up,sizeof(*up)+48));
        else assert(gl_draw(&device,4,0,3,1,route==2||route==3,0,0,0,
            vertices,16,48,route==3?(void *)indices32:route==2?(void *)indices:NULL,route==3));
        uint64_t before=mismatches;
        prepare_compare(a,0);
        RhiGlesResources v=rhi_gles_resources(&device);
        assert(rhi_gles_capture_actual_state(&v)==UINT64_C(14695981039346656037));
        if (getenv("FGLES_BEFORE"))
            printf("FGLES route %u: actual %016llX expected %016llX\n",route,
                (unsigned long long)rhi_gles_capture_actual_state(&v),
                (unsigned long long)rhi_gles_compare_raster);
        fflush(stdout);
        exercise_compare_draw(a,0);
        assert(mismatches==before && !rhi_gles_compare_pending);

        /* The opposite direction: an intervening draw changes the GL key,
         * then a checked draw returns to its preceding checked state. */
        device.st.rs[23]=4;
        rhi_gles_state_changed(offsetof(d3d_state,rs[23]),4);
        assert(legacy_draw(&a));
        device.st.rs[23]=8;
        rhi_gles_state_changed(offsetof(d3d_state,rs[23]),4);
        prepare_compare(a,0);exercise_compare_draw(a,0);
        assert(mismatches==before && !rhi_gles_compare_pending);
    }
    if (getenv("FGLES_ROUTE") && atoi(getenv("FGLES_ROUTE"))!=5) return;
    /* A zero-count candidate does not apply its predicted raster state. */
    setup();RhiDrawRecord a={4,1,0,0,0,0,0,0};
    prepare_compare(a,0);exercise_compare_draw(a,0);
    device.st.rs[23]=8;rhi_gles_state_changed(offsetof(d3d_state,rs[23]),4);
    RhiDrawRecord zero=a;zero.primitives=0;
    prepare_compare(zero,0);exercise_compare_draw(zero,0);
    uint64_t before=mismatches;
    prepare_compare(a,0);exercise_compare_draw(a,0);assert(mismatches==before);
    puts("PASS FGLES raster baseline across unchecked legacy/indexed-UP/native-UP and zero draws");
}
int main(void)
{
    if (getenv("FGLES_CASE")) { test_fgles(); return 0; }
    if (getenv("FR8_CASE")) { test_fr8_fetch(); return 0; }
    setup();RhiDrawRecord a={4,2,(uint32_t)-2,2,1,91,RHI_DRAW_INDEXED_BIT,0};
    for (unsigned p=1;p<=6;++p) { a.primitive=p;parity(a,2);a.flags=0;parity(a,2);a.flags=RHI_DRAW_INDEXED_BIT; }
    a.primitive=4;device.st.stream_freq[0]=0x40000005u;device.st.stream_freq[1]=0x80000002u;parity(a,2);
    device.st.stream_freq[0]=0;parity(a,2);device.st.stream_freq[1]=0;
    device.st.stream_stride[1]=0;parity(a,2);device.st.stream_stride[1]=4;
    /* Sparse pooled indices force the production map/gather and rebase path. */
    for (unsigned i=0;i<64;++i) index_data[i]=i%3==0?4:i%3==1?900:1800;
    buffers[0].dirty_pages=1;buffers[1].dirty_pages=1;device.st.stream_freq[1]=0x80000002u;
    uint64_t sparse_before=vb_sparse_calls;parity(a,2);assert(vb_sparse_calls>sparse_before);
    device.st.stream_offset[0]=buffers[0].size-4;parity(a,1);device.st.stream_offset[0]=0;
    declaration.elements[0].usage=9;parity(a,1);declaration.elements[0].usage=0;
    rhi_trace_enabled=0;uint64_t before=route_counts[1];parity(a,1);assert(route_counts[1]==before);
    rhi_trace_enabled=1;parity(a,2);assert(route_counts[0] && route_counts[1]);
    test_fgles();test_up_records();test_known_parameters();test_compare();test_invalidation();test_resource_view();test_transitions();state_cost_probe();
    puts("PASS GLES direct/legacy full call sequences: indexed/arrays, instances/divisors, base/min, sparse/bounds, zero, suppression, mode 2 negatives, route counts");
    return 0;
}
