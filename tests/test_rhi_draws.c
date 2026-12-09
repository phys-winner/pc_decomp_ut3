void rhi_postfx_configure(int mode) { (void)mode; }
#include "rhi_constants.inc"
#include "rhi_commands.h"
#define D3DERR_INVALIDCALL 0x8876086cu
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <time.h>

int rhi_trace_enabled = 1;
typedef struct { uint32_t guest, refs; uint64_t read_at; } d3d_buffer;
typedef unsigned d3d_surface;
typedef struct { unsigned stream; } d3d_vertex_element;
typedef struct { int count; d3d_vertex_element elements[16]; } d3d_decl;
/* STATE */
typedef struct d3d_device {
    d3d_state st;
    RhiConstants *constants;
    d3d_surface *rt[4], *ds, *backbuffer;
    uint32_t pp[14], frame;
    int fbo_dirty;
} d3d_device;
int rhi_buffer_bindings_unlocked(const d3d_device *d, int indexed)
{ (void)d; (void)indexed; return 1; } /* Lock rejection is covered by FR10. */
#define BUF_RT(b) ((d3d_buffer *)(b))
/* DIRTY */

typedef void (*d3d_rt_fn)(void *);
/* REAL_RING */
static struct { d3d_rt_fn fn; void *data; uint32_t size; } records[128];
static unsigned record_count, inline_mode, state_check = 1, bench_mode;
static uint64_t position, measured_records, measured_bytes;
static uint8_t scratch[200000];
static uint32_t active_size;
static void *d3d_rt_begin(d3d_rt_fn fn, uint32_t size)
{
    assert(size <= sizeof scratch);
    active_size = size;
    if (bench_mode == 2) return bench_d3d_rt_begin(fn, size);
    if (bench_mode) return scratch;
    assert(record_count < 128);
    records[record_count].fn = fn;
    return records[record_count].data = malloc(size);
}
static void d3d_rt_commit_size(uint32_t size)
{
    assert(size <= active_size);
    ++measured_records; measured_bytes += (size + 31u) & ~15u;
    if (bench_mode == 2) { bench_d3d_rt_commit_size(size); return; }
    if (bench_mode) return;
    records[record_count].size = size;
    if (inline_mode) {
        records[record_count].fn(records[record_count].data);
        free(records[record_count].data);
    } else { ++record_count; ++position; }
}
static void d3d_rt_commit(void) { d3d_rt_commit_size(active_size); }
static void d3d_rt_call(d3d_rt_fn fn, const void *args, uint32_t size)
{ void *p = d3d_rt_begin(fn, size); if (size) memcpy(p, args, size); d3d_rt_commit_size(size); }
static uint64_t d3d_rt_position(void) { return bench_mode == 2 ? written : inline_mode ? 0 : position; }
static int d3d_rt_executing(void) { return bench_mode == 2 ? on_render : 0; }
static void drain(void)
{
    for (unsigned i = 0; i < record_count; ++i) { records[i].fn(records[i].data); free(records[i].data); }
    record_count = 0;
}
static void void_log(const char *format, ...)
{
    /* A deliberate compare mismatch is tested below. Mirror errors are fatal. */
    assert(strstr(format, "mismatch backend draw hash"));
}
void d3d_bound_check(d3d_device *d) { (void)d; }
void rhi_gles_state_changed(uint32_t off, uint32_t len) { (void)off; (void)len; }
/* QUEUE */
#define RDEV d3d_rt_device()

static int d3d_vk_active;
static int rhi_gles_compare_pending;
static unsigned backend_draws, gl_draws, vk_draws;
static struct { uint32_t primitive, start, vertices, base, index, min, instances; int indexed; } last_draw;
static uint32_t backend_vs, backend_freq;
static void capture(d3d_device *d, uint32_t primitive, uint32_t start, uint32_t vertices,
    int indexed, uint32_t base, uint32_t index, uint32_t min)
{
    ++backend_draws;
    last_draw.primitive = primitive; last_draw.start = start; last_draw.vertices = vertices;
    last_draw.indexed = indexed; last_draw.base = base; last_draw.index = index; last_draw.min = min;
    uint32_t f = d->st.stream_freq[0];
    last_draw.instances = (f & 0x40000000u) ? f & 0x3FFFFFFFu : 1;
    backend_freq = d->st.stream_freq[1];
    memcpy(&backend_vs, d->st.vs_f[31], 4);
}
static int gl_draw(d3d_device *d, uint32_t primitive, uint32_t start, uint32_t vertices,
    uint32_t primitives, int indexed, uint32_t base, uint32_t index, uint32_t min,
    const void *up, uint32_t stride, uint32_t bytes, const void *indices, int index32)
{
    (void)primitives; (void)stride; (void)bytes; (void)index32;
    assert(!up && !indices); ++gl_draws; rhi_gles_compare_pending = 0;
    capture(d, primitive, start, vertices, indexed, base, index, min);
    return 1;
}
static int d3d_vk_draw(d3d_device *d, uint32_t primitive, uint32_t start, uint32_t vertices,
    int indexed, int32_t base, uint32_t index, const void *up, uint32_t stride,
    uint32_t bytes, const void *indices, int index32)
{
    (void)stride; (void)bytes; (void)index32;
    assert(!up && !indices); ++vk_draws;
    capture(d, primitive, start, vertices, indexed, (uint32_t)base, index, 0);
    return 1;
}
/* The full Vulkan kernel/command equality is tested by test_rhi_vk_direct.py.
 * This queue fixture mocks only its typed backend boundary. */
typedef struct { d3d_device *shared; } RhiVkResources;
static uint64_t vk_direct_routes[2];
static RhiVkResources rhi_vk_resources(d3d_device *d) { return (RhiVkResources){d}; }
static const RhiVkResources *rhi_vk_bound_resources(d3d_device *d)
{ static RhiVkResources view; view = rhi_vk_resources(d); return &view; }
static int vk_draw_record_kernel(const RhiDrawRecord *a, const RhiVkResources *v,
    const void *up, uint32_t count, int shadow)
{
    assert(!up && !shadow);
    int indexed = !!(a->flags & RHI_DRAW_INDEXED_BIT);
    return d3d_vk_draw(v->shared, a->primitive, indexed ? 0 : a->start, count,
        indexed, (int32_t)a->base_vertex, indexed ? a->start : 0, NULL, 0, 0, NULL, 0);
}
/* VULKAN */
static void rhi_vk_compare_record(d3d_device *d, const RhiDrawRecord *a)
{ (void)d; (void)a; assert(d3d_vk_active); }
static void rhi_vk_compare_finish(void) { assert(d3d_vk_active); }
static uint32_t up_draw_vertex_bytes(uint32_t count, int indexed, const void *indices, int index32, uint32_t stride)
{ (void)count; (void)indexed; (void)indices; (void)index32; (void)stride; abort(); }
/* Typed backend boundary mocks; real GLES calls have a separate fixture. */

static RhiDrawRecord rhi_gles_compare_record;
static RhiGlesResources rhi_gles_compare_resources;
static unsigned rhi_gles_compare_raster;
static RhiGlesResources rhi_gles_resources(d3d_device *d) { return (RhiGlesResources){.shared=d}; }
static const RhiGlesResources *rhi_gles_bound_resources(d3d_device *d)
{ static RhiGlesResources v; v=rhi_gles_resources(d); return &v; }
static unsigned rhi_gles_capture_state(const RhiGlesResources *v) { (void)v; return 0; }
static void rhi_gles_route_count(int direct) { (void)direct; }
static int rhi_gles_draw_kernel(const RhiDrawRecord *a, const RhiGlesResources *v, const void *up, uint32_t count)
{
    (void)up;
    int indexed = !!(a->flags & RHI_DRAW_INDEXED_BIT);
    return gl_draw(v->shared, a->primitive, indexed ? 0 : a->start, count, a->primitives,
        indexed, a->base_vertex, indexed ? a->start : 0, a->min_index, NULL, 0, 0, NULL, 0);
}
/* DRAWS */

static uint32_t memory[0x02000000 / 4], g_esp, g_ecx, g_eax;
#define MEM32(a) memory[(uint32_t)(a) / 4]
enum { RHI_DRAW_INDEXED, RHI_DRAW, RHI_COUNT };
static uint64_t rhi_calls[RHI_COUNT], rhi_native_calls[RHI_COUNT];
static int rhi_mode, originals;
static uint32_t original_hint = 91;
static d3d_device device;
static d3d_buffer buffers[3];
typedef struct { uint32_t guest; } void_com_object;
typedef struct { uint32_t primitive, base, min_index, start, count, indexed, hits; } rhi_draw_seen;
static rhi_draw_seen rhi_seen_draw;
static unsigned hook_mismatches;
static d3d_device *rhi_device(uint32_t guest) { return guest == 0x300 ? &device : NULL; }
static void *host_or_null(uint32_t guest) { assert(guest <= 2); return guest ? &buffers[guest] : NULL; }
static void api_set_indices(d3d_device *d, uint32_t guest)
{
    void *p = host_or_null(guest);
    if (d->st.indices != p) { d->st.indices = p; D3D_RT_DIRTY(d, d->st.indices); }
}
static void rhi_return(uint32_t sp, uint32_t bytes, uint32_t value)
{ g_eax = value; g_esp = sp + bytes + 4; }
static void rhi_mismatch(int which, const char *what, uint32_t i, uint32_t have, uint32_t want)
{ (void)which; (void)what; (void)i; (void)have; (void)want; ++hook_mismatches; }
static void rhi_check(int which, const char *what, uint32_t i, uint32_t have, uint32_t want)
{ if (have != want) rhi_mismatch(which, what, i, have, want); }
static const char *rhi_trace_device_reason(uint32_t guest) { (void)guest; return "fixture"; }
#define RHI_TRACE_FALLBACK(reason) ((void)(reason))
#define D3D_OK 0
static void sub_015979B0(void), sub_01597840(void);
/* HOOKS */

static void original_draw(int indexed)
{
    ++originals;
    uint32_t sp = g_esp, type = MEM32(sp + (indexed ? 8 : 4));
    uint32_t count = MEM32(sp + (indexed ? 28 : 12));
    for (unsigned i = 0; i < 3; ++i)
        MEM32(0x2000 + i * 32 + 12) += i == 0 ? 1 : (i == 1) == (type != 2) ? count : 0;
    uint32_t primitive = rhi_primitive_type(type), base = indexed ? MEM32(sp + 12) : 0;
    uint32_t min = indexed ? MEM32(sp + 16) : 0, start = MEM32(sp + (indexed ? 24 : 8));
    if (indexed) api_set_indices(&device, MEM32(sp + 4) ? MEM32(sp + 4) - 4 : 0);
    rhi_seen_draw = (rhi_draw_seen){primitive, base, min, start, count, indexed, rhi_seen_draw.hits + 1};
    if (indexed) rhi_draw_compare_vertices(original_hint);
    if (count) d3d_gl_draw(&device, primitive, indexed ? 0 : start,
        type == 1 ? count + 2 : count * (type == 2 ? 2 : 3), count,
        indexed, base, indexed ? start : 0, min, NULL, 0, NULL, 0);
    rhi_return(sp, indexed ? 28 : 12, 0);
}
static void sub_015979B0(void) { original_draw(1); }
static void sub_01597840(void) { original_draw(0); }
static void stats_init(void)
{
    MEM32(RHI_STATS_MAP) = 0x1000; MEM32(RHI_STATS_MAP + 4) = 3;
    MEM32(RHI_STATS_MAP + 12) = 0x1800; MEM32(RHI_STATS_MAP + 16) = 8;
    for (unsigned i = 0; i < 8; ++i) MEM32(0x1800 + 4 * i) = UINT32_MAX;
    for (unsigned i = 0; i < 3; ++i) {
        MEM32(0x1000 + 12 * i) = UINT32_MAX;
        MEM32(0x1000 + 12 * i + 4) = 0x579 + i;
        MEM32(0x1000 + 12 * i + 8) = 0x2000 + i * 32;
        MEM32(0x1800 + 4 * ((0x579 + i) & 7)) = i;
    }
}
static void invoke(int indexed, uint32_t type, uint32_t base, uint32_t min, uint32_t count)
{
    uint32_t calls = MEM32(0x2000 + 12), triangles = MEM32(0x2020 + 12), lines = MEM32(0x2040 + 12);
    g_esp = 0x4000; g_ecx = 0x300; g_eax = ~0u;
    if (indexed) {
        const uint32_t args[] = {5, type, base, min, 91, 23, count};
        memcpy(memory + (g_esp + 4) / 4, args, sizeof args);
        rhi_draw_indexed_primitive();
    } else {
        MEM32(g_esp + 4) = type; MEM32(g_esp + 8) = base; MEM32(g_esp + 12) = count;
        rhi_draw_primitive();
    }
    assert(!g_eax && g_esp == 0x4000 + 4 + (indexed ? 28 : 12));
    assert(MEM32(0x2000 + 12) == calls + 1);
    assert(MEM32(0x2020 + 12) == triangles + (type != 2 ? count : 0));
    assert(MEM32(0x2040 + 12) == lines + (type == 2 ? count : 0));
}
static void check_single_span(uint32_t offset, uint32_t bytes)
{
    assert(record_count == 1);
    const RhiDrawRecord *a = records[0].data;
    assert(a->state_bytes == bytes + 8 && records[0].size == sizeof *a + a->state_bytes);
    uint16_t span[2]; memcpy(span, a + 1, 4);
    assert(span[0] * 4u == offset && span[1] * 4u == bytes);
    memcpy(span, (const uint8_t *)(a + 1) + 4 + bytes, 4); assert(!span[1]);
}
static void test_exact_deltas(void)
{
    inline_mode = 0; rhi_mode = 1;
    d3d_rt_sync_state(&device); drain();
    for (unsigned bank = 0; bank < 6; ++bank) {
        uint32_t v[4] = {0x80000000u + bank, 12, 0x7fc05678, 14};
        unsigned reg = rhi_constant_limit(bank) - 1;
        assert(rhi_constants_write(device.constants, bank, reg, 1, v, RHI_CONSTANT_CHANGE));
        invoke(0, 0, 0, 0, 1);
        check_single_span(CONSTANTS_LO + rhi_constant_offset(bank) + reg * rhi_constant_width(bank), rhi_constant_width(bank));
        drain(); assert(!memcmp(&mirror.st, &device.st, sizeof device.st));
        assert(!rhi_constants_write(device.constants, bank, reg, 1, v, RHI_CONSTANT_CHANGE));
        invoke(0, 0, 0, 0, 1);
        assert(records[0].size == 36 && active_size == 36); drain();
    }
    device.st.stream_stride[3] = 92; D3D_RT_DIRTY(&device, device.st.stream_stride[3]);
    invoke(0, 0, 0, 0, 1); check_single_span(offsetof(d3d_state, stream_stride[3]), 4); drain();
    device.st.textures[19] = &buffers[2]; D3D_RT_DIRTY(&device, device.st.textures[19]);
    invoke(0, 0, 0, 0, 1); check_single_span(offsetof(d3d_state, textures[19]), sizeof(void *)); drain();
    device.st.rs[15] = 17; device.st.rs[16] = 18;
    d3d_rt_dirty(&device, &device.st.rs[15], 8);
    invoke(0, 0, 0, 0, 1); check_single_span(offsetof(d3d_state, rs[15]), 8); drain();
    /* Viewport lies on a piece shared with the tail of the constant banks. */
    device.st.viewport[0] = 23; D3D_RT_DIRTY(&device, device.st.viewport[0]);
    invoke(0, 0, 0, 0, 1); check_single_span(offsetof(d3d_state, viewport[0]), 4); drain();
    /* Queued target/binding changes cannot leak back into an earlier record. */
    device.rt[0] = (d3d_surface *)&buffers[1];
    invoke(0, 0, 0, 0, 1);
    device.rt[0] = (d3d_surface *)&buffers[2];
    invoke(0, 0, 0, 0, 1);
    assert(record_count == 2);
    records[0].fn(records[0].data); assert(mirror.rt[0] == (d3d_surface *)&buffers[1]);
    records[1].fn(records[1].data); assert(mirror.rt[0] == device.rt[0]);
    for (unsigned i = 0; i < record_count; ++i) free(records[i].data);
    record_count = 0;
}
static void test_draws(void)
{
    stats_init(); device.constants = rhi_context_constants(&device, &device.st.constants);
    buffers[1].guest = 1; buffers[2].guest = 2;
    d3d_rt_device_reset(&device); rhi_mode = 1;
    invoke(0, 0, 0, 0, 1);
    assert(record_count == 2); /* mirror initialization, then one full initial draw */
    drain(); assert(!memcmp(&mirror.st, &device.st, sizeof device.st));
    for (inline_mode = 0; inline_mode < 2; ++inline_mode) {
        for (d3d_vk_active = 0; d3d_vk_active < 2; ++d3d_vk_active) {
            d3d_rt_device_reset(&device); d3d_rt_sync_state(&device); drain();
            device.st.streams[0] = &buffers[2]; D3D_RT_DIRTY(&device, device.st.streams[0]);
            device.st.stream_freq[0] = 0x40000007; D3D_RT_DIRTY(&device, device.st.stream_freq[0]);
            device.st.stream_freq[1] = 0x80000001; D3D_RT_DIRTY(&device, device.st.stream_freq[1]);
            uint32_t value[4] = {0x7fc01234, 0x80000000, 13, 14};
            rhi_constants_write(device.constants, 0, 31, 1, value, RHI_CONSTANT_CHANGE);
            unsigned before = backend_draws;
            rhi_mode = 1; invoke(1, 0, (uint32_t)-5, 11, 4);
            if (!inline_mode) {
                assert(record_count == 1 && buffers[1].read_at == position && buffers[2].read_at == position);
                RhiDrawRecord *a = records[0].data;
                assert(a->num_vertices == 91 && a->base_vertex == (uint32_t)-5 && a->min_index == 11);
                memset(value, 0xCC, sizeof value); /* Reused guest source is harmless. */
            }
            drain(); assert(backend_draws == before + 1);
            assert(last_draw.base == (uint32_t)-5 && last_draw.index == 23 && last_draw.indexed);
            assert(last_draw.vertices == 12 && last_draw.instances == 7 && backend_freq == 0x80000001);
            if (!d3d_vk_active) assert(last_draw.min == 11);
            assert(backend_vs == 0x7fc01234);
            assert(!memcmp(&mirror.st, &device.st, sizeof device.st));
            invoke(0, 2, 17, 0, 3);
            if (!inline_mode) assert(record_count == 1 && records[0].size == 36);
            drain(); assert(last_draw.start == 17 && !last_draw.indexed && last_draw.vertices == 6);
            invoke(0, 1, 21, 0, 4); drain();
            assert(last_draw.primitive == 5 && last_draw.vertices == 6 && last_draw.start == 21);
            invoke(1, 1, 3, 5, 4); drain();
            assert(last_draw.primitive == 5 && last_draw.vertices == 6 && last_draw.base == 3);
            device.st.rs[19]++; D3D_RT_DIRTY(&device, device.st.rs[19]);
            invoke(0, 0, 0, 1, 2);
            if (!inline_mode) assert(record_count == 1 && records[0].size == 44);
            drain(); assert(mirror.st.rs[19] == device.st.rs[19]);
            /* Legacy state readers consume pending changes; native then emits no duplicate spans. */
            device.st.rs[20]++; D3D_RT_DIRTY(&device, device.st.rs[20]);
            d3d_rt_sync_state(&device); drain();
            api_set_indices(&device, 2);
            uint64_t read_at = buffers[1].read_at;
            invoke(1, 0, 0, 0, 0);
            assert(!record_count && device.st.indices == &buffers[1] && buffers[1].read_at == read_at);
            for (rhi_mode = 0; rhi_mode < 3; rhi_mode += 2) {
                RhiDrawCounters counts, after; rhi_draw_counters(&counts);
                invoke(0, 0, 13, 0, 3); invoke(1, 0, (uint32_t)-3, 10, 2);
                invoke(0, 0, 0, 0, 0); api_set_indices(&device, 2); invoke(1, 0, 0, 0, 0);
                drain(); rhi_draw_counters(&after);
                assert(after.compares == counts.compares + (rhi_mode == 2 ? 4 : 0));
                assert(after.mismatches == counts.mismatches);
            }
        }
    }
    assert(gl_draws && vk_draws && !hook_mismatches);
    test_exact_deltas();
    /* Hash negative control detects changed constants/bindings/instancing at consumer. */
    RhiDrawRecord draw = {4, 2, 0, 0, 0, 0, 0, 0};
    inline_mode = 0; d3d_rt_sync_state(&device); drain();
    RhiDrawCounters before, after; rhi_draw_counters(&before);
    rhi_draw_compare_begin(&device, &draw, device.st.indices);
    d3d_gl_draw(&device, 4, 0, 6, 2, 0, 0, 0, 0, NULL, 0, NULL, 0);
    rhi_draw_compare_end(&device);
    records[0].fn(records[0].data);
    mirror.st.stream_freq[0] ^= 1;
    for (unsigned i = 1; i < record_count; ++i) records[i].fn(records[i].data);
    for (unsigned i = 0; i < record_count; ++i) free(records[i].data);
    record_count = 0;
    rhi_draw_counters(&after); assert(after.mismatches == before.mismatches + 1);
    mirror.st.stream_freq[0] = device.st.stream_freq[0];
}
static void test_fv5_draws(void)
{
    inline_mode = 0; rhi_mode = 2;
    d3d_rt_sync_state(&device); drain();
    RhiDrawRecord draw = {4, 2, 0, 0, 0, 0, 0, 0};
    RhiDrawCounters before, after;
    unsigned draws = backend_draws;
    rhi_draw_counters(&before);
    /* Negative control: remove the compact RS19 span, while the independent
     * coarse original retains it. Mode 2 must reject this encoder output. */
    device.st.rs[19]++; D3D_RT_DIRTY(&device, device.st.rs[19]);
    rhi_draw_compare_begin(&device, &draw, device.st.indices);
    assert(record_count == 1);
    RhiDrawRecord *candidate = records[0].data;
    uint8_t *p = (uint8_t *)(candidate + 1);
    uint16_t span[2]; memcpy(span, p, 4);
    assert(span[0] * 4u == offsetof(d3d_state, rs[19]) && span[1] == 1);
    memmove(p, p + 8, candidate->state_bytes - 8);
    candidate->state_bytes -= 8;
    d3d_gl_draw(&device, 4, 0, 6, 2, 0, 0, 0, 0, NULL, 0, NULL, 0);
    rhi_draw_compare_end(&device); drain();
    rhi_draw_counters(&after);
    assert(after.mismatches == before.mismatches + 1 && backend_draws == draws + 1);

    /* The original COM NumVertices hint and actual expanded count both matter. */
    before = after; original_hint = 999;
    invoke(1, 0, 0, 0, 2); drain(); original_hint = 91;
    rhi_draw_counters(&after); assert(after.mismatches == before.mismatches + 1);
    before = after;
    rhi_draw_compare_begin(&device, &draw, device.st.indices);
    d3d_gl_draw(&device, 4, 0, 5, 2, 0, 0, 0, 0, NULL, 0, NULL, 0);
    rhi_draw_compare_end(&device); drain();
    rhi_draw_counters(&after); assert(after.mismatches == before.mismatches + 1);

    /* A COM hit without a submission cannot earn a successful comparison. */
    before = after; draws = backend_draws;
    rhi_draw_compare_begin(&device, &draw, device.st.indices);
    assert(active_size == sizeof draw + 4);
    rhi_draw_compare_end(&device); drain();
    rhi_draw_counters(&after);
    assert(after.compares == before.compares + 1 && after.mismatches == before.mismatches + 1);
    assert(backend_draws == draws);
    before = after;
    rhi_draw_compare_begin(&device, &draw, device.st.indices);
    for (unsigned i = 0; i < 2; ++i)
        d3d_gl_draw(&device, 4, 0, 6, 2, 0, 0, 0, 0, NULL, 0, NULL, 0);
    rhi_draw_compare_end(&device); drain();
    rhi_draw_counters(&after);
    assert(after.mismatches == before.mismatches + 1 && backend_draws == draws + 2);

    draw.primitives = 0; before = after; draws = backend_draws;
    rhi_draw_compare_begin(&device, &draw, device.st.indices);
    rhi_draw_compare_end(&device); drain();
    rhi_draw_counters(&after);
    assert(after.mismatches == before.mismatches && after.compares == before.compares + 1);
    assert(backend_draws == draws);
    before = after;
    rhi_draw_compare_begin(&device, &draw, device.st.indices);
    d3d_gl_draw(&device, 4, 0, 0, 0, 0, 0, 0, 0, NULL, 0, NULL, 0);
    rhi_draw_compare_end(&device); drain();
    rhi_draw_counters(&after); assert(after.mismatches == before.mismatches + 1);
    assert(backend_draws == draws);

    /* Leaving an IB bound must not delay its reuse on either submission path. */
    draw.primitives = 2;
    d3d_buffer *ib = device.st.indices;
    uint64_t read_at = ib->read_at;
    rhi_draw_submit(&device, &draw); rhi_draw_submit(&device, &draw);
    assert(ib->read_at == read_at); drain();
    d3d_gl_draw(&device, 4, 0, 6, 2, 0, 0, 0, 0, NULL, 0, NULL, 0);
    assert(ib->read_at == read_at); drain();
}
static double now(void)
{ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void submission_bench(void)
{
    RhiDrawRecord draw = {4, 2, 0, 0, 0, 0, 0, 0};
    bench_mode = 2; state_check = 0; rhi_trace_enabled = 0; threaded = 1;
    RhiDrawCounters before, after; rhi_draw_counters(&before);
    ring = calloc(1, RING_BYTES); assert(ring);
    for (unsigned i = 0; i < RING_BYTES; i += 4096) ((volatile uint8_t *)ring)[i] = 0;
    /* Only 256 bytes remain: a clean draw fits without wrap or a 50 KiB wait. */
    written = RING_BYTES - 256;
    tail_seen = written; atomic_store(&tail, written);
    uint64_t start_at = written;
    rhi_draw_submit(&device, &draw);
    assert(active_size == sizeof draw + 4 && written == start_at + 64);
    assert(open_at == start_at && open_size == 64 && !stats.ring_waits);
    /* With only 128 bytes retired/free, a full-state reserve would park even
     * though the unchanged command needs just one 64-byte framed record. */
    written += RING_BYTES;
    tail_seen = written - RING_BYTES + 128; atomic_store(&tail, tail_seen);
    start_at = written;
    rhi_draw_submit(&device, &draw);
    assert(written == start_at + 64 && open_at == start_at && !stats.ring_waits);
    for (unsigned sample = 0; sample < 6; ++sample) {
        unsigned native = sample & 1;
        measured_records = measured_bytes = 0;
        memset(&stats, 0, sizeof stats);
        double start = now();
        for (unsigned i = 0; i < 200000; ++i) {
            atomic_store_explicit(&tail, written, memory_order_release); tail_seen = written;
            device.st.rs[19]++; D3D_RT_DIRTY(&device, device.st.rs[19]);
            if (native) rhi_draw_submit(&device, &draw);
            else d3d_gl_draw(&device, 4, 0, 6, 2, 0, 0, 0, 0, NULL, 0, NULL, 0);
        }
        printf("production-ring submission %s: %.1f ns/draw, %.0f records/draw, %.0f bytes/draw\n",
            native ? "RH5" : "legacy", (now() - start) * 1e9 / 200000,
            measured_records / 200000.0, measured_bytes / 200000.0);
        assert(measured_records == 200000u * (native ? 1u : 2u));
        assert(measured_bytes == 200000u * (native ? 64u : 176u));
        assert(stats.records == measured_records && stats.bytes == measured_bytes && !stats.ring_waits);
    }
    bench_mode = 0; free(ring);
    rhi_draw_counters(&after); assert(!memcmp(&before, &after, sizeof before));
}
int main(void)
{
    test_draws(); test_fv5_draws(); submission_bench();
    puts("PASS draw records: deltas, snapshots, stats, base/min, instances, zero, mode 0/1/2, GLES/Vulkan, queue/inline");
    return 0;
}
