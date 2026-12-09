#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef void (*d3d_rt_fn)(void *);
typedef struct { uint64_t records, bytes, ring_waits, ring_wait_ns; } d3d_rt_stats_t;
/* GLOBALS */
static d3d_rt_stats_t stats;
static int inline_depth, executing, to_render;
#define INLINE_DEPTH 8
static uint8_t *inline_payload[INLINE_DEPTH];
static size_t inline_cap[INLINE_DEPTH];
static d3d_rt_fn inline_fn[INLINE_DEPTH];
#define on_render 0
#define RHI_TRACE_EVENT(...) ((void)0)
static void void_fatal(const char *fmt, ...) { (void)fmt; abort(); }
static void wake(_Atomic int *a, int *b) { (void)a; (void)b; }
static uint64_t game_wait(uint64_t position, int frames);
/* PUBLISH */
/* RECORDS */
static unsigned consumed, waits;
static void consume(void *p) { assert(*(uint32_t *)p == ++consumed); }
static uint64_t game_wait(uint64_t position, int frames)
{
    assert(frames == -1); ++waits; publish();
    uint64_t at = atomic_load(&tail);
    while (at < position) {
        rec_t *record = (rec_t *)(ring + at % RING_BYTES);
        if (record->wrap) at += RING_BYTES - at % RING_BYTES;
        else { record->fn((uint8_t *)record + sizeof *record); at += record->size; }
    }
    atomic_store(&tail, at);
    return 1;
}
int main(void)
{
    ring = malloc(RING_BYTES); assert(ring); threaded = 1;
    for (unsigned id = 1; id <= 3; ++id) {
        uint32_t *p = d3d_rt_begin(consume, 12u << 20); *p = id;
        d3d_rt_commit();
        assert(atomic_load(&head) == written); /* no 48-record batching for spills */
        if (id == 3) assert(waits && consumed == 2);
    }
    /* A request larger than the budget must progress after prior work retires. */
    uint32_t *p = d3d_rt_begin(consume, 40u << 20); *p = 4;
    assert(consumed == 3); d3d_rt_commit();
    p = d3d_rt_begin(consume, 8); *p = 5;
    assert(consumed == 4); d3d_rt_commit();
    game_wait(written, -1); assert(consumed == 5 && waits >= 3);
    free(ring); puts("PASS FR8.6 spill publication, shared byte budget, callback retirement, oversized progress");
    return 0;
}
