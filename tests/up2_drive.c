#include "up2_fixture.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

uint8_t up2_mem[UP2_MEM_SIZE];
uint32_t up2_bad_lo, up2_bad_hi;
int up2_side;
uint64_t up2_events[2][8];
int rhi_trace_enabled;
int d3d_vk_active;
int rhi_postfx_lifecycle_active, rhi_postfx_compare_enabled, rhi_postfx_native_active, rhi_postfx_frame_pending;

int void_vm_readable(uint32_t address, uint32_t bytes)
{
    if (!address || (uint64_t)address + bytes > UP2_MEM_SIZE) return 0;
    if (up2_bad_hi && address < up2_bad_hi && (uint64_t)address + bytes > up2_bad_lo) return 0;
    return 1;
}
void d3d_rt_stats(d3d_rt_stats_t *out) { memset(out, 0, sizeof *out); }
void rhi_draw_count(uint32_t bytes, int compare, int mismatch)
{ (void)bytes; (void)compare; (void)mismatch; }
void void_log(const char *format, ...) { (void)format; }
void *void_com_host(uint32_t guest) { (void)guest; return NULL; }
unsigned rhi_postfx_choices(void) { return 0; }
int rhi_postfx_draw_record(d3d_device *d, const RhiUPRecord *up, uint32_t bytes, unsigned choices)
{ (void)d; (void)up; (void)bytes; (void)choices; return 0; }
int rhi_vk_draw_up_record(d3d_device *d, const RhiUPRecord *up, uint32_t bytes)
{ (void)d; (void)up; (void)bytes; return 0; }
void up2_begin_side(int side)
{
    up2_side = side;
    memset(up2_events[side], 0, sizeof up2_events[side]);
}
void rhi_up_event(unsigned event, uint64_t amount)
{
    if (event < 8) up2_events[up2_side][event] += amount;
}

enum { CAP_N = 4 };
typedef struct { uint32_t n, size[CAP_N]; uint8_t *data[CAP_N]; } Cap;
static Cap caps[2];
static int up2_bench;
static uint8_t ring[8u << 20];
static uint32_t ring_at;
static uint8_t *last_bytes;
static uint32_t last_size;

void *d3d_rt_begin(void (*fn)(void *), uint32_t size)
{
    (void)fn;
    if (up2_bench) {
        uint32_t step = (size + 15u) & ~15u;
        if (ring_at + step > sizeof ring) ring_at = 0;
        last_bytes = ring + ring_at;
        last_size = size;
        ring_at += step;
        return last_bytes;
    }
    uint8_t *p = calloc(1, size ? size : 1);
    if (!p) abort();
    Cap *c = &caps[up2_side];
    if (c->n >= CAP_N) abort();
    c->size[c->n] = size;
    c->data[c->n] = p;
    c->n++;
    return p;
}
void d3d_rt_commit(void) {}
uint64_t d3d_rt_position(void) { return 1; }
void d3d_rt_sync_state(d3d_device *device)
{
    /* The timed path isolates the producer. Equality still records the sync. */
    if (up2_bench) return;
    void *p = d3d_rt_begin(NULL, (uint32_t)sizeof *device);
    memcpy(p, device, sizeof *device);
    d3d_rt_commit();
}

void up2_old_reset_bytes(void);
void up2_new_reset_bytes(void);
void up2_old_read_bytes(uint64_t *all, uint64_t *bulk);
void up2_new_read_bytes(uint64_t *all, uint64_t *bulk);
int up2_old_submit(d3d_device *, const RhiDrawRecord *, uint32_t, uint32_t, uint32_t, int);
int up2_new_submit(d3d_device *, const RhiDrawRecord *, uint32_t, uint32_t, uint32_t, int);

static d3d_device device;
static uint32_t rng = 20261202u;
static unsigned cases, ok_draws, failures;
static uint64_t sum_bulk[2], sum_all[2], work_bulk[2], work_all[2];
static unsigned work_draws;
static uint64_t canon_bulk[2], canon_all[2];
static uint32_t canon_vb, canon_ib;

static uint32_t rnd(void) { rng = rng * 1664525u + 1013904223u; return rng; }
static void cap_free(void)
{
    for (int s = 0; s < 2; ++s) {
        for (uint32_t i = 0; i < caps[s].n; ++i) free(caps[s].data[i]);
        caps[s].n = 0;
    }
}
static void fail(const char *name, const char *why)
{
    fprintf(stderr, "FAIL %s: %s\n", name, why);
    ++failures;
}
enum { VBASE = 0x10000u, IBASE = 0x800000u };

static void put_index(uint32_t addr, uint32_t i, int index32, uint32_t value)
{
    memcpy(up2_mem + addr + (size_t)i * (index32 ? 4u : 2u), &value, index32 ? 4u : 2u);
}
static void fill_indices(uint32_t addr, int index32, uint32_t count, uint32_t lo, uint32_t n, int edges)
{
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t v = n ? lo + rnd() % n : lo;
        if (edges && i == 0) v = lo;
        if (edges && count && i + 1 == count) v = lo + n - 1;
        put_index(addr, i, index32, v);
    }
}
static RhiDrawRecord draw_of(uint32_t prim, uint32_t prims, uint32_t min, uint32_t nvert, int indexed)
{
    RhiDrawRecord a;
    memset(&a, 0, sizeof a);
    a.primitive = prim;
    a.primitives = prims;
    a.min_index = min;
    a.num_vertices = nvert;
    a.flags = indexed ? RHI_DRAW_INDEXED_BIT : 0;
    return a;
}

static int check(const char *name, int trace, RhiDrawRecord a, uint32_t data,
    uint32_t stride, uint32_t indices, int index32)
{
    char buf[160];
    rhi_trace_enabled = trace;
    cap_free();
    up2_old_reset_bytes();
    int ro = up2_old_submit(&device, &a, data, stride, indices, index32);
    uint64_t oa, ob;
    up2_old_read_bytes(&oa, &ob);
    uint64_t ev0[8];
    memcpy(ev0, up2_events[0], sizeof ev0);
    uint32_t n0 = caps[0].n;
    uint32_t sz0[CAP_N];
    uint8_t *keep0[CAP_N];
    for (uint32_t i = 0; i < n0; ++i) { sz0[i] = caps[0].size[i]; keep0[i] = caps[0].data[i]; caps[0].data[i] = NULL; }
    caps[0].n = 0;
    up2_new_reset_bytes();
    int rn = up2_new_submit(&device, &a, data, stride, indices, index32);
    uint64_t na, nb;
    up2_new_read_bytes(&na, &nb);
    if (ro != rn) {
        snprintf(buf, sizeof buf, "return old=%d new=%d trace=%d", ro, rn, trace);
        fail(name, buf);
    }
    if (n0 != caps[1].n) {
        snprintf(buf, sizeof buf, "records old=%u new=%u trace=%d", n0, caps[1].n, trace);
        fail(name, buf);
    }
    uint32_t n = n0 < caps[1].n ? n0 : caps[1].n;
    for (uint32_t i = 0; i < n; ++i) {
        if (sz0[i] != caps[1].size[i] || memcmp(keep0[i], caps[1].data[i], sz0[i] < caps[1].size[i] ? sz0[i] : caps[1].size[i])) {
            uint32_t m = sz0[i] < caps[1].size[i] ? sz0[i] : caps[1].size[i];
            uint32_t at = 0;
            while (at < m && keep0[i][at] == caps[1].data[i][at]) ++at;
            snprintf(buf, sizeof buf, "record %u size %u/%u first %u trace=%d", i, sz0[i], caps[1].size[i], at, trace);
            fail(name, buf);
            break;
        }
    }
    if (memcmp(ev0, up2_events[1], sizeof ev0)) {
        snprintf(buf, sizeof buf, "trace counters trace=%d", trace);
        fail(name, buf);
    }
    if (ro == 1 && rn == 1 && n0 >= 2 && caps[1].n >= 2) {
        const Up2QueueRecord *q = (const Up2QueueRecord *)keep0[n0 - 1];
        uint32_t vb = q->up.vertex_bytes, ib = q->up.index_bytes;
        int indexed = (q->up.draw.flags & RHI_DRAW_INDEXED_BIT) != 0;
        int fallback = ib > (8u << 20);
        if (trace == 0) {
            sum_bulk[0] += ob; sum_bulk[1] += nb; sum_all[0] += oa; sum_all[1] += na; ++ok_draws;
            if (!strcmp(name, "canon")) {
                canon_bulk[0] = ob; canon_bulk[1] = nb; canon_all[0] = oa; canon_all[1] = na;
                canon_vb = vb; canon_ib = ib;
            }
            if (!strncmp(name, "work", 4)) {
                work_bulk[0] += ob; work_bulk[1] += nb; work_all[0] += oa; work_all[1] += na; ++work_draws;
            }
        }
        if (indexed && !fallback && ib > 8 && vb > 8) {
            if (ob != (uint64_t)vb + ib || nb != vb) {
                snprintf(buf, sizeof buf, "bulk old=%llu new=%llu vb=%u ib=%u",
                    (unsigned long long)ob, (unsigned long long)nb, vb, ib);
                fail(name, buf);
            }
        } else if (ob != nb) {
            snprintf(buf, sizeof buf, "bulk mismatch old=%llu new=%llu vb=%u ib=%u",
                (unsigned long long)ob, (unsigned long long)nb, vb, ib);
            fail(name, buf);
        }
    } else if (ro == 0 && rn == 0 && (n0 || caps[1].n)) {
        fail(name, "rejected draw still published a record");
    }
    for (uint32_t i = 0; i < n0; ++i) free(keep0[i]);
    cap_free();
    return failures ? 1 : 0;
}
static void both(const char *name, RhiDrawRecord a, uint32_t data, uint32_t stride,
    uint32_t indices, int index32)
{
    ++cases;
    check(name, 0, a, data, stride, indices, index32);
    check(name, 1, a, data, stride, indices, index32);
}

static void indexed_case(const char *name, int index32, uint32_t stride, uint32_t nvert,
    uint32_t min, uint32_t prim, uint32_t prims, int edges, int non_tight)
{
    uint32_t elements = prims;
    if (prim == 2) elements = prims * 2;
    else if (prim == 3) elements = prims + (prims != 0);
    else if (prim == 4) elements = prims * 3;
    else if (prim == 5 || prim == 6) elements = prims + (prims ? 2 : 0);
    uint32_t lo = min, span = nvert;
    if (non_tight && nvert > 8) { lo = min + 3; span = nvert - 6; }
    fill_indices(IBASE, index32, elements, lo, span ? span : 1, edges && span);
    RhiDrawRecord a = draw_of(prim, prims, min, nvert, 1);
    both(name, a, VBASE, stride, IBASE, index32);
}

enum { W = 64, WREP = 400 };
static RhiDrawRecord work[W];
static uint32_t work_stride[W], work_index[W], work_data[W];
static int work_index32[W];

static void build_workload(void)
{
    rng = 20261202u;
    for (unsigned i = 0; i < W; ++i) {
        int index32 = (i % 5) == 0;
        int indexed = (i % 8) != 7;
        uint32_t stride = 12u + (i % 14) * 4u;
        uint32_t nvert = 4u + (i % 17) * 3u;
        uint32_t min = (i % 4) == 0 ? 5u : 0u;
        uint32_t prims = 8u + (i % 9);
        uint32_t prim = indexed ? 4u : 1u;
        uint32_t elements = indexed ? prims * 3u : 0u;
        uint32_t addr = IBASE + i * 512u;
        if (indexed) {
            uint32_t lo = min, span = nvert;
            if ((i % 6) == 0 && nvert > 8) { lo = min + 2; span = nvert / 2; }
            fill_indices(addr, index32, elements, lo, span, 1);
        }
        work[i] = draw_of(prim, indexed ? prims : nvert, indexed ? min : 0, indexed ? nvert : 0, indexed);
        if (!indexed) work[i].num_vertices = 0;
        work_stride[i] = stride;
        work_index[i] = indexed ? addr : 0;
        work_index32[i] = indexed && index32;
        work_data[i] = VBASE;
    }
}
static void run_workload(int newer)
{
    for (unsigned i = 0; i < W; ++i) {
        int rc = newer
            ? up2_new_submit(&device, &work[i], work_data[i], work_stride[i], work_index[i], work_index32[i])
            : up2_old_submit(&device, &work[i], work_data[i], work_stride[i], work_index[i], work_index32[i]);
        if (!rc) abort();
    }
}
static uint64_t nsec(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) abort();
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
static void sort9(double *s)
{
    for (int i = 0; i < 9; ++i)
        for (int j = i + 1; j < 9; ++j)
            if (s[j] < s[i]) { double t = s[i]; s[i] = s[j]; s[j] = t; }
}
static void time_draws(const char *label, void (*fn)(int), int draws_per_call, int reps)
{
    double samples[2][9];
    volatile uint8_t sink = 0;
    fn(0); fn(1);
    for (int side = 0; side < 2; ++side) {
        for (int r = 0; r < 9; ++r) {
            uint64_t t0 = nsec();
            for (int rep = 0; rep < reps; ++rep) fn(side);
            samples[side][r] = (double)(nsec() - t0) / (double)(reps * draws_per_call);
            sink += last_bytes[last_size ? last_size - 1 : 0];
        }
        sort9(samples[side]);
    }
    printf("UP %-10s old %8.2f ns (range %.2f..%.2f) new %8.2f ns (range %.2f..%.2f) draws=%d\n",
        label, samples[0][4], samples[0][0], samples[0][8],
        samples[1][4], samples[1][0], samples[1][8], reps * draws_per_call);
    printf("UP sink %u\n", sink);
}
static int fat_rc;
static void run_fat(int newer)
{
    RhiDrawRecord a = draw_of(4, 400, 0, 240, 1);
    fat_rc = newer
        ? up2_new_submit(&device, &a, VBASE, 32, IBASE + 64u * 512u, 0)
        : up2_old_submit(&device, &a, VBASE, 32, IBASE + 64u * 512u, 0);
}
static void bench(void)
{
    up2_bench = 1;
    up2_bad_lo = up2_bad_hi = 0;
    rhi_trace_enabled = 0;
    build_workload();
    time_draws("mix", run_workload, W, WREP);
    fill_indices(IBASE + 64u * 512u, 0, 1200, 0, 240, 1);
    time_draws("fat", run_fat, 1, 20000);
    if (!fat_rc) abort();
}

int main(int argc, char **argv)
{
    int do_bench = argc > 1 && !strcmp(argv[1], "bench");
    memset(&device, 0, sizeof device);
    for (uint32_t i = 0; i < 65535u * 64u; ++i) up2_mem[VBASE + i] = (uint8_t)(i * 13u + 7u);
    if (do_bench) { bench(); return 0; }

    const uint32_t strides[] = {12, 16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60, 64};
    const uint32_t counts[] = {1, 2, 3, 17, 64, 100, 256, 1000};
    for (unsigned s = 0; s < sizeof strides / sizeof strides[0]; ++s)
        for (unsigned c = 0; c < sizeof counts / sizeof counts[0]; ++c) {
            uint32_t n = counts[c];
            indexed_case("i16", 0, strides[s], n, 0, 1, n, 1, 0);
            if ((s + c) % 3 == 0)
                indexed_case("i32", 1, strides[s], n, 0, 1, n, 1, 0);
        }
    indexed_case("min-edges", 0, 28, 40, 17, 4, 10, 1, 0);
    indexed_case("min-edges32", 1, 32, 40, 17, 4, 8, 1, 0);
    indexed_case("nontight", 0, 24, 80, 10, 4, 6, 1, 1);
    indexed_case("nontight32", 1, 36, 50, 4, 5, 12, 1, 1);
    indexed_case("strip", 0, 16, 30, 0, 5, 20, 1, 0);
    indexed_case("fan", 0, 20, 22, 1, 6, 15, 1, 0);
    indexed_case("linelist", 1, 12, 18, 0, 2, 9, 1, 0);
    indexed_case("linestrip", 0, 44, 15, 2, 3, 11, 1, 0);
    indexed_case("canon", 0, 32, 48, 0, 4, 32, 1, 0);

    RhiDrawRecord odd = draw_of(4, 4, 3, 20, 1);
    fill_indices(IBASE + 1, 0, 12, 3, 20, 1);
    both("unaligned-index", odd, VBASE + 1, 12, IBASE + 1, 0);
    both("unaligned-vert", odd, VBASE + 3, 16, IBASE, 0);

    RhiDrawRecord pass = draw_of(1, 9, 7, 9, 0);
    both("dpup", pass, VBASE, 12, 0, 0);
    both("dpup64", draw_of(4, 5, 0, 0, 0), VBASE, 64, 0, 0);
    both("dpup1", draw_of(1, 1, 0, 0, 0), VBASE, 16, 0, 0);

    RhiDrawRecord big = draw_of(4, 1, 0, 65535, 1);
    fill_indices(IBASE, 0, 3, 0, 1, 0);
    put_index(IBASE, 0, 0, 0);
    put_index(IBASE, 1, 0, 65534);
    put_index(IBASE, 2, 0, 1);
    both("v65535-s12", big, VBASE, 12, IBASE, 0);
    both("v65535-s64", big, VBASE, 64, IBASE, 0);

    RhiDrawRecord meta = draw_of(4, 3, 1, 12, 1);
    meta.base_vertex = 4;
    meta.start = 2;
    meta.state_bytes = 16;
    fill_indices(IBASE, 1, 9, 1, 12, 1);
    both("header-fields", meta, VBASE, 20, IBASE, 1);

    RhiDrawRecord oor = draw_of(4, 4, 5, 10, 1);
    fill_indices(IBASE, 0, 12, 5, 10, 1);
    put_index(IBASE, 6, 0, 15);
    both("oor-high", oor, VBASE, 16, IBASE, 0);
    put_index(IBASE, 6, 0, 4);
    both("oor-low", oor, VBASE, 16, IBASE, 0);
    both("no-index", oor, VBASE, 16, 0, 0);
    both("stride0", oor, VBASE, 0, IBASE, 0);
    both("nodata", oor, 0, 16, IBASE, 0);
    both("badprim", draw_of(0, 3, 0, 3, 1), VBASE, 12, IBASE, 0);
    both("badprim9", draw_of(9, 3, 0, 3, 1), VBASE, 12, IBASE, 0);
    both("zeroprim", draw_of(4, 0, 0, 3, 1), VBASE, 12, IBASE, 0);

    RhiDrawRecord partial = draw_of(1, 4, 0, 64, 1);
    fill_indices(IBASE, 0, 4, 0, 4, 1);
    up2_bad_lo = VBASE + 4u * 32u;
    up2_bad_hi = VBASE + 64u * 32u;
    both("unread-outside-compact", partial, VBASE, 32, IBASE, 0);
    up2_bad_lo = up2_bad_hi = 0;

    up2_bad_lo = IBASE;
    up2_bad_hi = IBASE + 8;
    both("unread-index", oor, VBASE, 16, IBASE, 0);
    up2_bad_lo = VBASE;
    up2_bad_hi = VBASE + 32;
    both("unread-vert", partial, VBASE, 32, IBASE, 0);
    up2_bad_lo = up2_bad_hi = 0;

    /* Index bytes above 8 MiB take the no-scratch producer on both sides. */
    enum { HUGE_ELEM = 4194306u };
    RhiDrawRecord huge = draw_of(4, HUGE_ELEM / 3u, 0, 1, 1);
    memset(up2_mem + IBASE, 0, (size_t)HUGE_ELEM * 2u);
    both("huge-fallback", huge, VBASE, 12, IBASE, 0);

    build_workload();
    for (unsigned i = 0; i < W; ++i) {
        char name[32];
        snprintf(name, sizeof name, "work%u", i);
        both(name, work[i], work_data[i], work_stride[i], work_index[i], work_index32[i]);
    }

    if (failures) {
        fprintf(stderr, "UP2 equality FAIL cases=%u failures=%u\n", cases, failures);
        return 1;
    }
    printf("UP2 equality PASS cases=%u ok_draws=%u\n", cases, ok_draws);
    printf("BYTES bulk_old=%llu bulk_new=%llu all_old=%llu all_new=%llu\n",
        (unsigned long long)sum_bulk[0], (unsigned long long)sum_bulk[1],
        (unsigned long long)sum_all[0], (unsigned long long)sum_all[1]);
    printf("CANON vb=%u ib=%u bulk_old=%llu bulk_new=%llu all_old=%llu all_new=%llu\n",
        canon_vb, canon_ib,
        (unsigned long long)canon_bulk[0], (unsigned long long)canon_bulk[1],
        (unsigned long long)canon_all[0], (unsigned long long)canon_all[1]);
    printf("WORK draws=%u bulk_old=%llu bulk_new=%llu all_old=%llu all_new=%llu\n",
        work_draws,
        (unsigned long long)work_bulk[0], (unsigned long long)work_bulk[1],
        (unsigned long long)work_all[0], (unsigned long long)work_all[1]);
    return 0;
}
