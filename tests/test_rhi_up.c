#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "rhi_commands.h"
#undef void_postfx_draw
#include <math.h>

int rhi_postfx_native_active,rhi_postfx_compare_enabled;
static unsigned postfx_probes,postfx_choice_reads,span_checks;
static unsigned fixture_choices;
void rhi_postfx_observe_enqueue(struct d3d_device *d,uint32_t p,uint32_t n,uint32_t v,uint32_t stride,
    uint32_t vb,uint32_t ib,int index32,const void *data,const void *indices)
{(void)d;(void)p;(void)n;(void)v;(void)stride;(void)vb;(void)ib;(void)index32;(void)data;(void)indices;}
void rhi_postfx_validate_enqueued(struct d3d_device *d) {(void)d;}
unsigned rhi_postfx_choices(void) { ++postfx_choice_reads;return fixture_choices; }
int rhi_postfx_draw_record(struct d3d_device *d,const RhiUPRecord *up,uint32_t bytes,unsigned choices)
{ (void)d;(void)up;(void)bytes;(void)choices;++postfx_probes;return 0; } /* RH18 owns recognition. */
static uint8_t memory[16u << 20];
#define GPTR(a) (memory + (uint32_t)(a))
static uint32_t guest_rhi_global;
static uint32_t *guest_word(uint32_t address)
{
    if (address == 0x1DEB3E8) return &guest_rhi_global;
    assert(address <= sizeof memory - 4);return (uint32_t *)GPTR(address);
}
#define MEM32(a) (*guest_word((uint32_t)(a)))
static uint32_t unreadable_lo, unreadable_hi;
static int void_vm_readable(uint32_t p, uint32_t n) {
    return p && p < sizeof memory && n <= sizeof memory - p &&
        !(unreadable_hi && p < unreadable_hi && (uint64_t)p + n > unreadable_lo);
}
typedef struct d3d_buffer { uint64_t read_at; } d3d_buffer;
typedef struct { uint16_t stream, offset; uint8_t type, method, usage, usage_index; } d3d_vertex_element;
typedef struct { int count; d3d_vertex_element elements[64]; } d3d_decl;
typedef struct { uint32_t width, height; } d3d_surface;
typedef struct { uint32_t rtype, usage, width, height; } d3d_texture;
typedef struct { void *streams[16], *indices; uint32_t stream_freq[16], stream_stride[16], stream_offset[16];
    uint32_t rs[256], viewport[4]; d3d_texture *textures[16]; d3d_decl *decl; } d3d_state;
typedef struct d3d_device {
    struct { uint32_t guest; } com;
    d3d_state st;
    d3d_surface *backbuffer, *rt[4];
    void *recording;
} d3d_device;
static d3d_device device, mirror;
static void *void_com_host(uint32_t guest) { return guest == 0x200 ? &device : NULL; }
int void_postfx_draw(uint32_t, unsigned, const uint32_t *, uint32_t *);
int d3d_gl_draw(d3d_device *, uint32_t, uint32_t, uint32_t, uint32_t, int, uint32_t, uint32_t, uint32_t, const void *, uint32_t, const void *, int);
#define BUF_RT(b) (b)
#define DIRTY(d, field) ((void)(d), (void)(field))
#define RDEV (&mirror)
static uint32_t bound_stream[16], bound_indices;
static struct { uint32_t streams[16], indices; } rhi_producer;
static void bind_ref(void **p, void *v) { *p = v; }
#define rhi_buffer_ref_set bind_ref /* Native ownership is covered by RH10/HOOKS2. */
static int rhi_mode;
enum { RHI_FB_DRAW }; static unsigned rhi_fallback_kind;
static int rhi_native_lossy_skip_enabled(void) { return 0; }
static void rhi_note_native_fallback(const char *reason) { (void)reason; }
int rhi_copy_draw_enabled;
static void api_set_indices(d3d_device *d, uint32_t ib)
{ assert(!ib); d->st.indices = NULL; bound_indices = rhi_producer.indices = 0; }
static void api_set_stream_source_freq(d3d_device *d, unsigned stream, uint32_t f) { d->st.stream_freq[stream] = f; }

int rhi_trace_enabled = 1;
static uint64_t events[RHI_UP_COUNTERS], compares, mismatches;
void rhi_up_event(unsigned event, uint64_t n) { events[event] += n; }
static void rhi_draw_count(uint64_t bytes, int compare, int mismatch)
{ (void)bytes; compares += compare; mismatches += mismatch; }
static void void_log(const char *format, ...) { assert(strstr(format, "mismatch")); }
typedef struct { uint64_t ring_waits; } d3d_rt_stats_t;
static uint64_t position, ring_waits;
static void d3d_rt_stats(d3d_rt_stats_t *out) { out->ring_waits = ring_waits; }
typedef void (*d3d_rt_fn)(void *);
static struct { d3d_rt_fn fn; void *data; uint32_t bytes; } records[256];
static unsigned queued, inline_mode, executing, simulate_stall;
static uint32_t reserved;
/* UP ring stress fixture: retain the production 32 MiB ring / 4 MiB small
 * record limits, but account in a smaller virtual ring so wrap is deterministic. */
#define TEST_RING_BYTES (256u << 10)
#define TEST_BIG_BYTES ((32u << 20) / 8)
static uint64_t test_ring_cursor;
static unsigned test_ring_wraps, test_big_records;
static void *d3d_rt_begin(d3d_rt_fn fn, uint32_t size)
{
    assert(queued < 256); reserved = size;
    records[queued].fn = fn; records[queued].bytes = size;
    if (getenv("UP_RING_TEST")) {
        uint32_t charge = size > TEST_BIG_BYTES ? 64u : (size + 31u) & ~15u;
        uint32_t at = (uint32_t)(test_ring_cursor % TEST_RING_BYTES);
        if (charge > TEST_RING_BYTES || at + charge > TEST_RING_BYTES) {
            ++test_ring_wraps;
            test_ring_cursor += TEST_RING_BYTES - at;
        }
        if (size > TEST_BIG_BYTES) ++test_big_records;
        test_ring_cursor += charge;
    }
    if (simulate_stall) ++ring_waits;
    return records[queued].data = malloc(size);
}
static void execute(unsigned i)
{ ++executing; records[i].fn(records[i].data); --executing; free(records[i].data); }
static void d3d_rt_commit(void)
{ if (inline_mode) execute(queued); else { ++queued; ++position; } }
static uint64_t d3d_rt_position(void) { return inline_mode ? 0 : position; }
static int d3d_rt_executing(void) { return executing; }
static void run_state(void *p) { mirror = *(d3d_device *)p; }
static void d3d_rt_sync_state(d3d_device *d)
{ void *p = d3d_rt_begin(run_state, sizeof *d); memcpy(p, d, sizeof *d); d3d_rt_commit(); }
static void drain(void) { for (unsigned i = 0; i < queued; ++i) execute(i); queued = 0; }

typedef struct { const void *vertices, *indices; uint32_t stride, bytes; int index32; } RhiGlesUP;
typedef RhiGlesUP RhiVkUP;
typedef struct { d3d_device *shared; } RhiVkResources;
static RhiGlesResources gles_view;
static RhiVkResources vk_view;
static const RhiGlesResources *rhi_gles_bound_resources(d3d_device *d)
{ gles_view.shared = d; return &gles_view; }
static const RhiVkResources *rhi_vk_bound_resources(d3d_device *d)
{ vk_view.shared = d; return &vk_view; }
static int d3d_vk_active;
static uint64_t vk_direct_routes[2], gl_direct_routes;
static void rhi_gles_route_count(int direct) { gl_direct_routes += direct; }
static unsigned backend_calls, compat_calls, compat_handled;
static int ring_compare;
static uint8_t *ring_expected_vertices[256], *ring_expected_indices[256];
static uint32_t ring_expected_vbytes[256], ring_expected_ibytes[256];
static unsigned ring_expected_count, ring_seen;
static uint8_t captured_vertices[8u << 20], captured_indices[1u << 20];
static struct { uint32_t primitive, primitives, min_index, stride, index32, count, vb, ib, freq; } last;
/* HASH */
static void capture(const RhiDrawRecord *a, d3d_device *d, const RhiGlesUP *up, uint32_t count)
{
    assert(up && up->vertices);
    ++backend_calls;
    memset(&last, 0, sizeof last);
    last.primitive = a->primitive; last.primitives = a->primitives; last.min_index = a->min_index;
    last.stride = up->stride; last.index32 = up->index32; last.count = count;
    last.vb = up->bytes; last.ib = up->indices ? count * (up->index32 ? 4u : 2u) : 0;
    last.freq = d->st.stream_freq[0];
    assert(last.vb <= sizeof captured_vertices && last.ib <= sizeof captured_indices);
    memcpy(captured_vertices, up->vertices, last.vb);
    if (last.ib) memcpy(captured_indices, up->indices, last.ib);
    if (ring_compare) {
        assert(ring_seen < ring_expected_count);
        assert(last.vb == ring_expected_vbytes[ring_seen]);
        assert(last.ib == ring_expected_ibytes[ring_seen]);
        assert(!memcmp(up->vertices, ring_expected_vertices[ring_seen], last.vb));
        if (last.ib) assert(!memcmp(up->indices, ring_expected_indices[ring_seen], last.ib));
        else assert(!up->indices);
        ++ring_seen;
    }
}
static int rhi_gles_draw_kernel(const RhiDrawRecord *a, const RhiGlesResources *v, const RhiGlesUP *up, uint32_t n)
{ capture(a, v->shared, up, n); return 1; }
static int vk_draw_record_kernel(const RhiDrawRecord *a, const RhiVkResources *v, const RhiVkUP *up, uint32_t n, int shadow)
{ assert(!shadow); capture(a, v->shared, up, n); return 1; }
/* VK */
/* GLES */
static int corrupt_pack, corrupt_reset;
static uint32_t indexed_min_index, indexed_num_vertices = 17;
#define RHI_UP_IMPLEMENTATION
#include "rhi_up.inc"
#undef RHI_UP_IMPLEMENTATION
static uint32_t up_draw_vertex_bytes(uint32_t n, int indexed, const void *indices, int index32, uint32_t stride)
{
    /* Independent legacy reference: production legacy supports aligned arrays;
     * memcpy extends the fixture to check unaligned input safely as well. */
    uint32_t vertices = n;
    if (indexed) {
        uint32_t largest = 0;
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t v = 0; memcpy(&v, (const uint8_t *)indices + i * (index32 ? 4 : 2), index32 ? 4 : 2);
            if (v > largest) largest = v;
        }
        vertices = largest + 1;
    }
    return vertices * stride;
}
static int gl_draw(d3d_device *d, uint32_t p, uint32_t start, uint32_t count, uint32_t prims,
    int indexed, uint32_t base, uint32_t first, uint32_t min, const void *up, uint32_t stride,
    uint32_t bytes, const void *indices, int index32)
{
    assert(!start && !base && !first);
    RhiDrawRecord a = {p, prims, 0, min, 0, 0, indexed ? RHI_DRAW_INDEXED_BIT : 0, 0};
    RhiGlesUP input = {up, indices, stride, bytes, index32};
    capture(&a, d, &input, count); return 1;
}
static int compare_armed, compare_submitted;
static uint32_t compare_vertices;
/* LEGACY_ARGS */
static void run_draw_compare(void *p) { (void)p; abort(); }
/* LEGACY_QUEUE */
#define D3D_OK 0
#define D3DERR_INVALIDCALL 0x8876086cu
int void_postfx_draw(uint32_t dev, unsigned slot, const uint32_t *args, uint32_t *out)
{ (void)dev;(void)slot;(void)args; *out = 0; ++compat_calls; return compat_handled; }
/* LEGACY_API */

static uint32_t g_esp = 16, g_ecx = 0x100, g_eax;
static int originals;
static uint64_t stats_calls, stats_triangles, stats_lines;
enum { RHI_DRAW_UP, RHI_DRAW_INDEXED_UP, RHI_COUNT };
static uint64_t rhi_calls[RHI_COUNT], rhi_native_calls[RHI_COUNT];
static struct { uint32_t hits; } rhi_seen_draw;
static d3d_device *rhi_device(uint32_t guest) { assert(guest == 0x100); return &device; }
static uint32_t rhi_primitive_type(uint32_t type) { return type == 0 ? 4 : type == 1 ? 5 : type == 2 ? 2 : 0; }
static int rhi_draw_stats(uint32_t type, uint32_t count)
{ ++stats_calls; if (type == 2) stats_lines += count; else stats_triangles += count; return 1; }
static void rhi_return(uint32_t sp, uint32_t pop, uint32_t value) { g_eax = value; g_esp = sp + pop + 4; }
static const char *rhi_trace_device_reason(uint32_t guest) { (void)guest; return "fixture"; }
#define RHI_TRACE_FALLBACK(reason) ((void)(reason))
static void rhi_check(int w, const char *s, uint32_t i, uint32_t have, uint32_t want)
{ (void)w;(void)s;(void)i; assert(have == want); }
static void rhi_check_draw(int w, uint32_t hits, uint32_t p, uint32_t b, uint32_t m, uint32_t s, uint32_t n, int i)
{ (void)w;(void)p;(void)b;(void)m;(void)s;(void)n;(void)i; assert(rhi_seen_draw.hits == hits + 1); }
static void sub_01597B50(void)
{
    ++originals; ++rhi_seen_draw.hits;
    uint32_t sp = g_esp, p = rhi_primitive_type(MEM32(sp + 4)), n = MEM32(sp + 8);
    rhi_draw_stats(MEM32(sp + 4), n); api_set_stream_source_freq(&device, 0, 1);
    rhi_return(sp, 16, api_draw_primitive_up(&device, device.com.guest, p, n, MEM32(sp + 12), MEM32(sp + 16)));
}
static void sub_01597CD0(void)
{
    ++originals; ++rhi_seen_draw.hits;
    uint32_t sp = g_esp, p = rhi_primitive_type(MEM32(sp + 4)), n = MEM32(sp + 16);
    rhi_draw_stats(MEM32(sp + 4), n); api_set_stream_source_freq(&device, 0, 1);
    rhi_return(sp, 32, api_draw_indexed_primitive_up(&device, device.com.guest, p, MEM32(sp + 8), MEM32(sp + 12), n,
        MEM32(sp + 20), MEM32(sp + 24) == 2 ? 101 : 102, MEM32(sp + 28), MEM32(sp + 32)));
}
static void rhi_copy_observe_draw(d3d_device *d,const RhiDrawRecord *a,uint32_t data,uint32_t stride,uint32_t indices,int index32) { (void)d;(void)a;(void)data;(void)stride;(void)indices;(void)index32; }
static int rhi_copy_intercept_draw(d3d_device *d,const RhiDrawRecord *a,uint32_t data,uint32_t stride,uint32_t indices,int index32) { (void)d;(void)a;(void)data;(void)stride;(void)indices;(void)index32;return 0; }
/* HOOKS */
/* Run the real warm Begin/End bodies. Their retained guest arrays have ample
 * capacity; an unexpected allocation/assertion fails instead of being mocked. */
static uint32_t g_ebx, g_esi, g_edi, g_ebp, g_edx;
#define RECOMP_REGS_LOCALS uint32_t esp=g_esp,eax=g_eax,ecx=g_ecx,ebx=g_ebx,esi=g_esi,edi=g_edi,ebp=g_ebp,edx=g_edx;
#define RECOMP_REGS_OUT() do {g_esp=esp;g_eax=eax;g_ecx=ecx;g_ebx=ebx;g_esi=esi;g_edi=edi;g_ebp=ebp;g_edx=edx;}while(0)
#define RECOMP_ENTER(va) ((void)(va))
#define RECOMP_FLAGS_IN() ((void)0)
#define RECOMP_FLAGS_OUT() ((void)0)
#define FK_NONE 0
#define FK_CMP 1
#define FK_ADD 2
#define FK_TEST 3
#define FK_EFLAGS 4
#define ADDR(a) ((uintptr_t)guest_word((uint32_t)(a)))
/* INSTRUCTION_MATH */
#define CMP_B(a,b) ((a)<(b))
#define CMP_AE(a,b) ((a)>=(b))
#define CMP_EQ(a,b) ((a)==(b))
#define CMP_NE(a,b) ((a)!=(b))
#define TEST_NZ(a,b) (((a)&(b))!=0)
#define PUSH32(sp,v) do {(sp)-=4;MEM32(sp)=(v);}while(0)
#define POP32_VAL(sp) ({uint32_t value=MEM32(sp);(sp)+=4;value;})
#define RECOMP_CALL(fn) assert(!"unexpected lifted allocation/assertion")
#define RECOMP_ICALL(target) do { \
    g_esp=esp-4;MEM32(g_esp)=0;g_ecx=ecx; \
    if((target)==0x01597B50) rhi_draw_primitive_up(); \
    else {assert((target)==0x01597CD0);rhi_draw_indexed_primitive_up();} \
    esp=g_esp;eax=g_eax;ecx=g_ecx; \
}while(0)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-label"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
/* LIFTED_PENDING */
#pragma GCC diagnostic pop
static d3d_buffer buffers[3];
static void bindings(void)
{
    device.st.streams[0] = &buffers[0]; device.st.streams[1] = &buffers[1]; device.st.indices = &buffers[2];
    device.st.stream_offset[0] = 17; device.st.stream_stride[0] = 91; device.st.stream_freq[0] = 0x40000007;
    bound_stream[0] = rhi_producer.streams[0] = bound_indices = rhi_producer.indices = 123;
}
static void fill(unsigned width)
{
    for (unsigned i = 0; i < 8192; ++i) memory[4096 + i] = (uint8_t)(i * 13 + 7);
    for (unsigned i = 0; i < 64; ++i) {
        uint32_t index = (i * 3 + 2) % 17;
        memcpy(GPTR(2049 + i * width), &index, width);
    }
}
static void reset_check(unsigned count, int indexed)
{
    assert(device.st.stream_freq[0] == 1);
    assert(device.st.streams[0] == (count ? NULL : &buffers[0]));
    assert(device.st.stream_offset[0] == (count ? 0 : 17));
    assert(device.st.stream_stride[0] == (count ? 0 : 91));
    assert(device.st.indices == (count && indexed ? NULL : &buffers[2]));
    if (count) assert(!bound_stream[0] && !rhi_producer.streams[0]);
    if (count && indexed) assert(!bound_indices && !rhi_producer.indices);
}
static void call(unsigned type, unsigned count, int indexed, unsigned stride, unsigned width)
{
    g_esp = 16; MEM32(20) = type;
    if (indexed) {
        MEM32(24) = indexed_min_index; MEM32(28) = indexed_num_vertices; MEM32(32) = count;
        MEM32(36) = 2049; MEM32(40) = width; MEM32(44) = 4096; MEM32(48) = stride;
        rhi_draw_indexed_primitive_up(); assert(g_esp == 52);
    } else {
        MEM32(24) = count; MEM32(28) = 4096; MEM32(32) = stride;
        rhi_draw_primitive_up(); assert(g_esp == 36);
    }
    assert(g_eax == D3D_OK); reset_check(count, indexed);
}
static void ring_store_expected(const void *vertices, uint32_t vertex_bytes, const void *indices, uint32_t index_bytes)
{
    assert(ring_expected_count < 256);
    unsigned slot = ring_expected_count++;
    ring_expected_vbytes[slot] = vertex_bytes;
    ring_expected_ibytes[slot] = index_bytes;
    ring_expected_vertices[slot] = malloc(vertex_bytes ? vertex_bytes : 1u);
    ring_expected_indices[slot] = malloc(index_bytes ? index_bytes : 1u);
    assert(ring_expected_vertices[slot] && ring_expected_indices[slot]);
    if (vertex_bytes) memcpy(ring_expected_vertices[slot], vertices, vertex_bytes);
    if (index_bytes) memcpy(ring_expected_indices[slot], indices, index_bytes);
}
static void ring_clear_expected(void)
{
    for (unsigned i = 0; i < ring_expected_count; ++i) {
        free(ring_expected_vertices[i]); free(ring_expected_indices[i]);
        ring_expected_vertices[i] = ring_expected_indices[i] = NULL;
    }
    ring_expected_count = ring_seen = 0;
}
static void ring_expect_call(unsigned count, int indexed, unsigned stride, unsigned width,
    uint32_t min_index, uint32_t num_vertices)
{
    const uint32_t elements = count * 3u;
    for (uint32_t i = 0; i < elements * stride; ++i) GPTR(4096)[i] = (uint8_t)(i * 29u + count);
    uint32_t first = 0, largest = 0;
    uint8_t packed[6000];
    uint32_t index_bytes = indexed ? elements * width : 0;
    assert(index_bytes <= sizeof packed);
    if (indexed) {
        first = UINT32_MAX;
        for (uint32_t i = 0; i < elements; ++i) {
            uint32_t value = (min_index == 7 && width == 2) ? (i % 2 ? 11u : 7u) :
                min_index + (i * 5u + count) % num_vertices;
            assert(value >= min_index && value < min_index + num_vertices);
            memcpy(packed + (size_t)i * width, &value, width);
            memcpy(GPTR(2049) + (size_t)i * width, &value, width);
            if (value < first) first = value;
            if (value > largest) largest = value;
        }
        uint32_t vertex_bytes = (largest - first + 1u) * stride;
        uint8_t rebased[6000];
        memcpy(rebased, packed, index_bytes);
        for (uint32_t i = 0; i < elements; ++i) {
            uint32_t value = 0;
            memcpy(&value, rebased + (size_t)i * width, width);
            value -= first;
            memcpy(rebased + (size_t)i * width, &value, width);
        }
        ring_store_expected(GPTR(4096) + (size_t)first * stride, vertex_bytes, rebased, index_bytes);
    } else {
        ring_store_expected(GPTR(4096), elements * stride, NULL, 0);
    }
    bindings();
    indexed_min_index = min_index; indexed_num_vertices = num_vertices;
    call(0, count, indexed, stride, width);
    indexed_min_index = 0; indexed_num_vertices = 17;
    memset(GPTR(4096), 0xA5, elements * stride);
    if (indexed) memset(GPTR(2049), 0x5A, elements * width);
}
static void test_up_ring_stress(void)
{
    for (d3d_vk_active = 0; d3d_vk_active < 2; ++d3d_vk_active) {
    device.com.guest = 0x200; rhi_mode = 1; inline_mode = 0;
    ring_compare = 1; ring_clear_expected();
    test_ring_cursor = 0; test_ring_wraps = test_big_records = 0; queued = 0;
    memset(&device, 0, sizeof device); device.com.guest = 0x200;
    memset(buffers, 0, sizeof buffers);
    buffers[1].read_at = 0x12345678;
    for (unsigned i = 0; i < 16; ++i)
        ring_expect_call(500, (i & 1u) != 0, 13u + (i % 4u) * 6u, (i & 2u) ? 4u : 2u, 0, 17);
    /* INDEX16 must accept a nonzero MinVertexIndex and both inclusive window edges. */
    ring_expect_call(2, 1, 19, 2, 7, 5);
    assert(test_ring_wraps > 0);
    drain();
    assert(ring_seen == ring_expected_count);
    ring_clear_expected();
    assert(buffers[1].read_at == position);

    /* Both routes exceed d3d9_thread.c's 4 MiB small-record limit. */
    const uint32_t nonindexed_bytes = 10500u * 512u;
    for (uint32_t i = 0; i < nonindexed_bytes; ++i) GPTR(4096)[i] = (uint8_t)(i * 7u + 3u);
    ring_store_expected(GPTR(4096), nonindexed_bytes, NULL, 0);
    bindings(); g_esp = 16; MEM32(20) = 0; MEM32(24) = 3500; MEM32(28) = 4096; MEM32(32) = 512;
    rhi_draw_primitive_up(); memset(GPTR(4096), 0xD3, nonindexed_bytes);
    const uint32_t indexed_bytes = 6000u * 800u;
    for (uint32_t i = 0; i < indexed_bytes; ++i) GPTR(4096)[i] = (uint8_t)(i * 11u + 9u);
    for (uint32_t i = 0; i < 6000; ++i) { uint32_t value = i; memcpy(GPTR(12u << 20) + (size_t)i * 4u, &value, 4); }
    ring_store_expected(GPTR(4096), indexed_bytes, GPTR(12u << 20), 6000u * 4u);
    bindings(); g_esp = 16; MEM32(20) = 0; MEM32(24) = 0; MEM32(28) = 6000; MEM32(32) = 2000;
    MEM32(36) = 12u << 20; MEM32(40) = 4; MEM32(44) = 4096; MEM32(48) = 800;
    rhi_draw_indexed_primitive_up();
    memset(GPTR(4096), 0xE4, indexed_bytes); memset(GPTR(12u << 20), 0x3C, 6000u * 4u);
    assert(test_big_records >= 2);
    drain(); assert(ring_seen == ring_expected_count);
    ring_clear_expected(); ring_compare = 0;
    printf("PASS UP ring stress: %s 16 varied + INDEX16 edge-window draws, wrap, >4 MiB, exact source-to-consumer bytes\n",
        d3d_vk_active ? "Vulkan" : "GLES");
    }
}
static void test_fr8_up(unsigned finding)
{
    device.com.guest = 0x200; rhi_mode = 1; inline_mode = 0;
    fill(4); bindings();
    if (finding == 1) {
        unsetenv("UT3_FSR1"); unsetenv("UT3_ANTIALIAS");
        uint64_t before = events[RHI_UP_COMPAT];
        unsigned adapters = compat_calls;
        call(0, 2, 0, 17, 4); drain();
        assert(events[RHI_UP_COMPAT] == before && compat_calls == adapters);
        setenv("UT3_FSR1", "1", 1); bindings();
        call(0, 2, 0, 17, 4); drain(); /* HUD: fails real resolve gate. */
        assert(events[RHI_UP_COMPAT] == before && compat_calls == adapters);
        unsigned calls = backend_calls;
        assert(api_draw_primitive_up(&device, 0x200, 4, UINT32_MAX, 4096, UINT32_MAX) == D3D_OK);
        assert(api_draw_indexed_primitive_up(&device, 0x200, 4, 0, 17, 2,
            UINT32_MAX - 2, 102, 4096, 17) == D3D_OK);
        drain(); assert(backend_calls == calls && compat_calls == adapters);
        d3d_surface bb = {128,128};
        d3d_texture tex = {3,1,128,128};
        d3d_decl decl = {.count=2,.elements={{0,0,2,0,0,0},{0,12,1,0,5,0}}};
        device.backbuffer = device.rt[0] = &bb;
        device.st.viewport[2] = device.st.viewport[3] = 128;
        device.st.textures[0] = &tex; device.st.decl = &decl;
        float resolve[] = {-1,-1,0,0,0, 1,-1,0,1,0, -1,1,0,0,1, 1,1,0,1,1};
        memcpy(GPTR(4096),resolve,sizeof resolve); bindings();
        call(1,2,0,20,4); drain();
        assert(events[RHI_UP_COMPAT] == before && compat_calls == adapters && backend_calls == calls+1);
        compat_handled = 1; bindings();
        call(1,2,0,20,4); drain();
        assert(events[RHI_UP_COMPAT] == before && compat_calls == adapters && backend_calls == calls+2);
        unsetenv("UT3_FSR1");
    } else if (finding == 2) {
        RhiDrawRecord a = {4, 1, 0, 3, 0, 3, RHI_DRAW_INDEXED_BIT, 0};
        uint32_t values[] = {3,5,4}; memcpy(GPTR(2049), values, sizeof values);
        unreadable_lo = 4096; unreadable_hi = 4096 + 3*17;
        assert(rhi_up_submit(&device, &a, 4096, 17, 2049, 1)); drain();
        assert(last.vb == 3*17 && last.min_index == 0);
        uint32_t rebased[] = {0,2,1};
        assert(last.ib == sizeof rebased && !memcmp(captured_indices, rebased, sizeof rebased));
        assert(last.vb == 3*17 && !memcmp(captured_vertices, GPTR(4096+3*17), 3*17));
        unsigned calls = backend_calls;
        assert(api_draw_indexed_primitive_up(&device, 0x200, 4, 3, 3, 1, 2049, 102, 4096, 17) == D3D_OK);
        drain(); assert(backend_calls == calls + 1 && last.vb == 3*17);
        values[1] = 6; memcpy(GPTR(2049), values, sizeof values);
        assert(!rhi_up_submit(&device, &a, 4096, 17, 2049, 1));
        calls = backend_calls;
        api_draw_indexed_primitive_up(&device, 0x200, 4, 3, 3, 1, 2049, 102, 4096, 17);
        drain(); assert(backend_calls == calls);
        bindings(); g_esp = 16;
        MEM32(20) = 0; MEM32(24) = 3; MEM32(28) = 3; MEM32(32) = 1;
        MEM32(36) = 2049; MEM32(40) = 4; MEM32(44) = 4096; MEM32(48) = 17;
        rhi_draw_indexed_primitive_up(); drain();
        assert(g_eax == D3D_OK && backend_calls == calls);
        unreadable_hi = 0;
    } else if (finding == 5) {
        uint64_t previous = mismatches;
        corrupt_pack = 2; rhi_mode = 2;
        call(2, 3, 0, 17, 4); drain();
        corrupt_pack = 0; assert(mismatches == previous + 1);
        previous = mismatches; corrupt_reset = 1; bindings();
        call(2, 3, 0, 17, 4); drain();
        corrupt_reset = 0; assert(mismatches == previous + 1);
    } else abort();
    printf("PASS FR8.%u UP regression\n", finding);
}
static void test_invalid_decl_up_cleanup(void)
{
    bindings();
    rhi_mode = 1;
    rhi_native_skip_invalid_decl = 1;
    g_ecx = 0x100;
    g_esp = 16; MEM32(20) = 0; MEM32(24) = 1; MEM32(28) = 4096; MEM32(32) = 32;
    rhi_draw_primitive_up();
    assert(g_eax == D3D_OK && g_esp == 36 && !rhi_native_skip_invalid_decl);
    assert(device.st.stream_freq[0] == 1);
    assert(device.st.streams[0] == NULL && device.st.stream_offset[0] == 0 && device.st.stream_stride[0] == 0);
    assert(device.st.indices == &buffers[2]);
    g_esp = 16; MEM32(20) = 0; MEM32(24) = 1; MEM32(28) = 4096; MEM32(32) = 32;
    rhi_draw_primitive_up();
    assert(g_eax == D3D_OK && g_esp == 36);
    assert(device.st.stream_freq[0] == 1 && device.st.streams[0] == NULL);
    assert(device.st.stream_offset[0] == 0 && device.st.stream_stride[0] == 0);

    bindings();
    rhi_native_skip_invalid_decl = 1;
    g_esp = 16; MEM32(20) = 0; MEM32(24) = 0; MEM32(28) = 17; MEM32(32) = 1;
    MEM32(36) = 2049; MEM32(40) = 4; MEM32(44) = 4096; MEM32(48) = 16;
    rhi_draw_indexed_primitive_up();
    assert(g_eax == D3D_OK && g_esp == 52 && !rhi_native_skip_invalid_decl);
    assert(device.st.stream_freq[0] == 1 && device.st.streams[0] == NULL && device.st.indices == NULL);
    assert(device.st.stream_offset[0] == 0 && device.st.stream_stride[0] == 0);
    g_esp = 16; MEM32(20) = 0; MEM32(24) = 0; MEM32(28) = 17; MEM32(32) = 1;
    MEM32(36) = 2049; MEM32(40) = 4; MEM32(44) = 4096; MEM32(48) = 16;
    rhi_draw_indexed_primitive_up();
    assert(g_eax == D3D_OK && g_esp == 52);
    assert(device.st.stream_freq[0] == 1 && device.st.streams[0] == NULL && device.st.indices == NULL);
    drain();
    puts("PASS invalid-declaration UP draw clears stream state before the next draw");
}
int main(void)
{
    if (getenv("UP_RING_TEST")) { test_up_ring_stress(); return 0; }
    if (getenv("FR8_CASE")) { test_fr8_up((unsigned)atoi(getenv("FR8_CASE"))); return 0; }
    device.com.guest = 0x200;
    test_invalid_decl_up_cleanup();
    for (inline_mode = 0; inline_mode < 2; ++inline_mode)
    for (d3d_vk_active = 0; d3d_vk_active < 2; ++d3d_vk_active)
    for (unsigned indexed = 0; indexed < 2; ++indexed)
    for (unsigned width = 2; width <= 4; width += 2)
    for (unsigned type = 0; type < 3; ++type)
    for (unsigned stride = 13; stride <= 37; stride += 12)
    for (unsigned count = 0; count <= 3; ++count) {
        unsigned calls_before = backend_calls;
        uint64_t stats_before = stats_calls;
        uint64_t triangles_before=stats_triangles,lines_before=stats_lines;
        fill(width); bindings(); rhi_mode = 0;
        call(type, count, indexed, stride, width); drain();
        unsigned char reference[sizeof last]; memcpy(reference, &last, sizeof last);
        uint8_t *reference_vertices = count ? malloc(last.vb) : NULL;
        uint8_t *reference_indices = count && last.ib ? malloc(last.ib) : NULL;
        if (count) { assert(reference_vertices); memcpy(reference_vertices, captured_vertices, last.vb); }
        if (count && last.ib) { assert(reference_indices); memcpy(reference_indices, captured_indices, last.ib); }
        unsigned compat_before = compat_calls;
        fill(width); bindings(); rhi_mode = 1;
        call(type, count, indexed, stride, width);
        memset(GPTR(4096), 0xEE, 8192); memset(GPTR(2049), 0xDD, 256); drain();
        if (count) {
            assert(!memcmp(reference, &last, sizeof last));
            assert(!memcmp(reference_vertices, captured_vertices, last.vb));
            assert(last.ib == (reference_indices ? last.ib : 0));
            if (reference_indices) assert(!memcmp(reference_indices, captured_indices, last.ib));
        }
        free(reference_vertices); free(reference_indices);
        assert(compat_calls == compat_before);
        fill(width); bindings(); rhi_mode = 2;
        call(type, count, indexed, stride, width); drain();
        assert(stats_calls == stats_before + 3);
        assert(stats_triangles==triangles_before+(type==2?0:count*3));
        assert(stats_lines==lines_before+(type==2?count*3:0));
        assert(backend_calls == calls_before + (count ? 3 : 0));
    }
    assert(!mismatches && compares && gl_direct_routes && vk_direct_routes[1]);
    /* Every D3D topology (including ones the UE ABI cannot express) shares spans. */
    inline_mode = 0;
    for (unsigned primitive = 1; primitive <= 6; ++primitive)
    for (unsigned indexed = 0; indexed < 2; ++indexed)
    for (unsigned width = 2; width <= 4; width += 2) {
        RhiDrawRecord a = {primitive, 3, 0, 0, 0, 17, indexed ? RHI_DRAW_INDEXED_BIT : 0, 0};
        fill(width); bindings(); device.st.stream_freq[0] = 1;
        uint32_t n = vertex_count_for(primitive, 3);
        d3d_gl_draw(&device, primitive, 0, n, 3, indexed, 0, 0, 0, GPTR(4096), 17,
            indexed ? GPTR(2049) : NULL, indexed && width == 4); drain();
        unsigned char reference[sizeof last]; memcpy(reference, &last, sizeof last);
        uint8_t *reference_vertices = malloc(last.vb);
        uint8_t *reference_indices = last.ib ? malloc(last.ib) : NULL;
        assert(reference_vertices && (!last.ib || reference_indices));
        memcpy(reference_vertices, captured_vertices, last.vb);
        if (last.ib) memcpy(reference_indices, captured_indices, last.ib);
        assert(rhi_up_submit(&device, &a, 4096, 17, indexed ? 2049 : 0, indexed && width == 4));
        memset(GPTR(4096), 0, 8192); memset(GPTR(2049), 0, 256); drain();
        assert(!memcmp(reference, &last, sizeof last));
        assert(!memcmp(reference_vertices, captured_vertices, last.vb));
        assert(last.ib == (reference_indices ? last.ib : 0));
        if (reference_indices) assert(!memcmp(reference_indices, captured_indices, last.ib));
        free(reference_vertices); free(reference_indices);
    }
    RhiDrawRecord a = {4, 3, 0, 0, 0, 17, RHI_DRAW_INDEXED_BIT, 0};
    fill(4); bindings(); simulate_stall = 1;
    uint64_t bytes_before=events[RHI_UP_BYTES],copies_before=events[RHI_UP_COPIES],stalls_before=events[RHI_UP_STALLS];
    assert(rhi_up_submit(&device, &a, 4096, 17, 2049, 1)); drain(); simulate_stall = 0;
    assert(events[RHI_UP_BYTES]==bytes_before+15*17+9*4);
    assert(events[RHI_UP_COPIES]==copies_before+2&&events[RHI_UP_STALLS]==stalls_before+2);
    assert(events[RHI_UP_BYTES] && events[RHI_UP_COPIES] && events[RHI_UP_STALLS]);
    uint64_t previous = mismatches;
    for (unsigned fault = 0; fault < 6; ++fault) {
        fill(4); rhi_up_compare_begin(&a, 4096, 17, 2049, 1);
        if (fault == 0) memory[4100] ^= 1;
        if (fault == 1) memory[2049] ^= 1;
        if (fault != 5) rhi_up_compare_observe(fault == 2 ? 2 : 4, 3, 0, 1, GPTR(4096), fault == 3 ? 19 : 17, GPTR(2049), 1, 15*17, 9*4);
        rhi_up_compare_end(fault != 4);
    }
    assert(mismatches == previous + 6);
    RhiUPSpan span;
    a.primitives = UINT32_MAX; assert(!rhi_up_guest_span(&a, 4096, 17, 2049, 1, &span));
    a.primitives = 3; assert(!rhi_up_guest_span(&a, (uint32_t)sizeof memory - 2u, 17, 2049, 1, &span));
    assert(!rhi_up_guest_span(&a, 4096, UINT32_MAX, 2049, 1, &span));
    assert(!rhi_up_guest_span(&a, 4096, 17, UINT32_MAX - 2, 1, &span));
    fill(4);bindings();bound_indices=0;rhi_mode=1;
    call(0,3,1,17,4);drain();
    a.primitives=0;
    assert(rhi_up_guest_span(&a, UINT32_MAX, 0, UINT32_MAX, 1, &span));
    a.primitives=3;assert(!rhi_up_guest_span(&a,4096,0,2049,1,&span));
    /* A defect in the actual native record packer must fail mode 2, while the
     * original executes once. This fault never touches the legacy producer. */
    previous=mismatches;corrupt_pack=1;rhi_mode=2;
    for (unsigned indexed=0;indexed<2;++indexed) {
        fill(4);bindings();call(2,3,indexed,17,4);drain();
    }
    corrupt_pack=0;assert(mismatches==previous+2);
    /* Actual lifted pending allocation reuse -> actual End vcall -> native UP. */
    guest_rhi_global=0x100;MEM32(0x100)=0x300;
    MEM32(0x430)=0x01597B50;MEM32(0x43C)=0x01597CD0;
    for (inline_mode=0;inline_mode<2;++inline_mode)
    for (d3d_vk_active=0;d3d_vk_active<2;++d3d_vk_active)
    for (unsigned indexed=0;indexed<2;++indexed)
    for (unsigned width=2;width<=4;width+=2) {
        fill(width);bindings();rhi_mode=1;g_esp=16000;g_ecx=0x100;
        MEM32(0x170)=0;MEM32(0x174)=4096;MEM32(0x178)=8192;
        MEM32(0x188)=2049;MEM32(0x18C)=256;
        MEM32(g_esp+4)=0;MEM32(g_esp+8)=3;MEM32(g_esp+12)=17;
        MEM32(g_esp+16)=17;MEM32(g_esp+20)=0x600;
        if (indexed) {
            MEM32(g_esp+24)=0;MEM32(g_esp+28)=9;
            MEM32(g_esp+32)=width;MEM32(g_esp+36)=0x604;
            sub_01597440();assert(g_esp==16040&&MEM32(0x604)==2049);
        } else {sub_01597320();assert(g_esp==16024);}
        assert(MEM32(0x600)==4096&&MEM32(0x170)==1);
        unsigned before_calls=backend_calls;uint64_t before_stats=stats_calls;
        g_esp=16000;g_ecx=0x100;
        if (indexed) sub_01597550();else sub_015973B0();
        assert(g_esp==16004&&!MEM32(0x170));reset_check(3,indexed);
        memset(GPTR(4096),0xBB,8192);memset(GPTR(2049),0xCC,256);drain();
        assert(backend_calls==before_calls+1&&stats_calls==before_stats+1);
    }
    /* Mode 1 direct device callers also enter the native postfx consumer. */
    rhi_postfx_native_active=1;
    unsigned legacy_before=compat_calls,native_before=backend_calls;
    memset(GPTR(4096),0,128);bindings();
    assert(api_draw_primitive_up(&device,0x200,4,1,4096,24)==D3D_OK);
    drain();assert(compat_calls==legacy_before && backend_calls==native_before+1);
    rhi_postfx_native_active=0;
    puts("PASS UP: direct/legacy GLES/Vulkan, all topology/width/odd stride, zero/reset/stats, queue lag, mode2 packer faults, postfx, overflow/stalls, lifted Begin/End");
    return 0;
}
