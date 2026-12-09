#define _POSIX_C_SOURCE 200809L
#include "rhi_constants.inc"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

int rhi_trace_enabled;
typedef struct { RhiConstantData constants; } bench_state;
typedef struct {
    bench_state state;
    uint8_t rec_vs_f[256], rec_vs_i[16], rec_vs_b[16];
    uint8_t rec_ps_f[224], rec_ps_i[16], rec_ps_b[16];
} d3d_stateblock;
typedef struct d3d_device {
    d3d_stateblock *recording;
    RhiConstants *constants;
    int constants_dirty;
} d3d_device;
#define D3DERR_INVALIDCALL 0x8876086cu
#define D3D_OK 0
/* SETTER */
enum { MOJOSHADER_UNIFORM_FLOAT, MOJOSHADER_UNIFORM_INT, MOJOSHADER_UNIFORM_BOOL };
typedef struct { int type, index, count; } umap_t;
/* PACK */

static volatile uintptr_t sink;
static unsigned stride = 64;
static RhiQuery queries[4096];
static RhiHandle query_handles[4096], buffers[4096], states[2048];
static uint64_t ns(void)
{
    struct timespec t;
    assert(!clock_gettime(CLOCK_MONOTONIC, &t));
    return (uint64_t)t.tv_sec * 1000000000u + t.tv_nsec;
}
enum { N = 2000000 };
static void measure(const char *name, void (*fn)(void))
{
    double samples[5];
    fn();
    for (unsigned i = 0; i < 5; ++i) {
        uint64_t start = ns(); fn(); samples[i] = (double)(ns() - start) / N;
    }
    for (unsigned i = 0; i < 5; ++i) for (unsigned j = i + 1; j < 5; ++j)
        if (samples[j] < samples[i]) { double t = samples[i]; samples[i] = samples[j]; samples[j] = t; }
    printf("%-28s %9.2f ns/call (range %.2f..%.2f)\n", name, samples[2], samples[0], samples[4]);
}
static void poll(void)
{
    uintptr_t sum = 0;
    for (unsigned i = 0; i < N; ++i)
        sum += (uintptr_t)rhi_query_borrow(0x10000004 + ((i / 1950) & 4095) * stride);
    sink = sum;
}
static void query_scan(void)
{
    uintptr_t sum = 0;
    for (unsigned i = 0; i < N; ++i) sum += (uintptr_t)rhi_query_borrow(0x10000004 + (i & 4095) * stride);
    sink = sum;
}
static void refs_scan(void)
{
    uintptr_t sum = 0;
    for (unsigned i = 0; i < N; ++i) sum += rhi_refs_lookup(0x20000004 + (i & 4095) * stride, RHI_REF_VERTEX);
    sink = sum;
}
static void state_scan(void)
{
    uintptr_t sum = 0;
    for (unsigned i = 0; i < N; ++i) sum += (uintptr_t)rhi_state_find(0x30000008 + (i & 2047) * stride, RHI_REF_SAMPLER);
    sink = sum;
}
static void borrowed_refs(void)
{
    uintptr_t sum = 0;
    for (unsigned i = 0; i < N; ++i) sum += rhi_refs_borrow(0x20000004 + (i & 4095) * stride, RHI_REF_VERTEX);
    sink = sum;
}
static void page_scan(void)
{
    uintptr_t sum = 0;
    for (unsigned i = 0; i < N; ++i) sum += (uintptr_t)rhi_query_borrow(0x10000004 + ((i * stride) & 4095) * stride);
    sink = sum;
}
static void context(void)
{
    uintptr_t sum = 0;
    for (unsigned i = 0; i < N; ++i) sum += (uintptr_t)rhi_context_legacy(0x400, 4, 4, queries);
    sink = sum;
}
static RhiConstantData data;
static RhiConstants constants = {.data = &data, .generation = 1, .stage = {1, 1}};
static d3d_device device = {.constants = &constants};
static uint32_t values[256];
static void equal_constants(void)
{
    for (unsigned i = 0; i < N; ++i) sink = d3d_set_constants(&device, 0, 0, 4, values);
}
static void dense_constants(void)
{
    for (unsigned i = 0; i < N; ++i) {
        for (unsigned k = 0; k < 256; ++k) values[k] = i;
        sink = d3d_set_constants(&device, 0, 0, 64, values);
    }
}
static void sparse_pack(void)
{
    umap_t map[64];
    for (unsigned i = 0; i < 64; ++i) map[i] = (umap_t){0, (int)i * 2, 1};
    float fresh[256], held[256] = {0};
    void *f[3] = {fresh, NULL, NULL}, *h[3] = {held, NULL, NULL};
    unsigned lo[3], hi[3];
    memset(constants.changed, 0, sizeof constants.changed);
    constants.generation = 2;
    constants.changed[0][60] = constants.generation;
    for (unsigned i = 0; i < N; ++i) {
        pack(map, 64, &constants, 0, constants.generation - 1, f, h, lo, hi);
        sink = hi[0];
    }
}
int main(int argc, char **argv)
{
    unsigned selected = argc > 1 ? (unsigned)atoi(argv[1]) : UINT32_MAX;
    if (argc > 2) stride = (unsigned)atoi(argv[2]);
    for (unsigned i = 0; i < 4096; ++i) {
        query_handles[i] = rhi_refs_create(RHI_REF_QUERY, 0x10000000 + i * stride, 0x10000004 + i * stride, &queries[i], 8);
        queries[i].handle = query_handles[i];
        buffers[i] = rhi_refs_create(RHI_REF_VERTEX, 0x20000000 + i * stride, 0x20000004 + i * stride, queries, 64);
    }
    uint32_t fields[7] = {0};
    for (unsigned i = 0; i < 2048; ++i) {
        rhi_state_create(RHI_REF_SAMPLER, 0x30000008 + i * stride, fields);
        states[i] = rhi_refs_lookup(0x30000008 + i * stride, RHI_REF_SAMPLER);
    }
    if (selected == UINT32_MAX) printf("4096 queries + 4096 buffers + 2048 states; %u-byte stride; 5 trials, median:\n", stride);
    unsigned test = 0;
#define MEASURE(name, fn) do { if (selected == UINT32_MAX || selected == test) measure(name, fn); ++test; } while (0)
    MEASURE("query repeated (1950 polls)", poll);
    MEASURE("query sequential", query_scan);
    MEASURE("query page stride", page_scan);
    MEASURE("refs sequential (locked)", refs_scan);
    MEASURE("refs sequential (borrowed)", borrowed_refs);
    MEASURE("state sequential", state_scan);
    MEASURE("context last hit", context);
    MEASURE("constants equal 4 regs", equal_constants);
    MEASURE("constants dense 64 regs", dense_constants);
    MEASURE("shader pack 64 maps/sparse", sparse_pack);
    for (unsigned i = 0; i < 4096; ++i) {
        assert(rhi_refs_retire(0x10000000 + i * stride, RHI_REF_QUERY) == query_handles[i]);
        rhi_refs_reclaim(query_handles[i]);
        assert(rhi_refs_retire(0x20000000 + i * stride, RHI_REF_VERTEX) == buffers[i]);
        rhi_refs_reclaim(buffers[i]);
    }
    for (unsigned i = 0; i < 2048; ++i) {
        assert(rhi_refs_retire(0x30000008 + i * stride, RHI_REF_SAMPLER) == states[i]);
        rhi_refs_reclaim(states[i]);
    }
    RhiRefCounters c; rhi_refs_counters(&c);
    assert(!c.live && !c.pending && !c.stale && !c.wrong_kind);
    if (selected == UINT32_MAX) puts("lifecycle: live=0 pending=0 stale=0 wrong-kind=0");
}
