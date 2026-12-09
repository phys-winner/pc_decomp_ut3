/* Time rhi_query_borrow (GetData path) and rhi_query_find. Median of 9. */
#include "rhi_context.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static volatile uintptr_t sink;
enum { QCAP = 2048, NCALL = 2000000, RUNS = 9 };
static RhiQuery queries[QCAP];
static uint32_t guests[QCAP];
static volatile uint32_t *vguests = guests;

static uint64_t nsec(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) abort();
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
static double median(double *s)
{
    for (int i = 0; i < RUNS; ++i)
        for (int j = i + 1; j < RUNS; ++j)
            if (s[j] < s[i]) { double t = s[i]; s[i] = s[j]; s[j] = t; }
    return s[RUNS / 2];
}
static void setup(unsigned q)
{
    for (unsigned i = 0; i < q; ++i) {
        uint32_t base = 0x10000000u + i * 64u;
        RhiHandle handle = rhi_refs_create(RHI_REF_QUERY, base, base + 4u, &queries[i], 8);
        queries[i].handle = handle;
        queries[i].refs = 1;
        guests[i] = base + 4u;
    }
}
static void time_borrow(const char *name, unsigned q, int sticky)
{
    double samples[RUNS];
    for (unsigned i = 0; i < q; ++i) sink += (uintptr_t)rhi_query_borrow(vguests[i]);
    for (int r = 0; r < RUNS; ++r) {
        uint64_t t0 = nsec();
        if (sticky) {
            for (unsigned i = 0; i < NCALL; ++i) {
                unsigned slot = (i / 1950u) % q;
                asm volatile("" ::: "memory");
                sink += (uintptr_t)rhi_query_borrow(vguests[slot]);
            }
        } else {
            for (unsigned i = 0; i < NCALL; ++i) {
                asm volatile("" ::: "memory");
                sink += (uintptr_t)rhi_query_borrow(vguests[i % q]);
            }
        }
        samples[r] = (double)(nsec() - t0) / (double)NCALL;
    }
    printf("QUERY borrow %-22s %8.2f ns\n", name, median(samples));
}
static void time_find(const char *name, unsigned q)
{
    double samples[RUNS];
    for (unsigned i = 0; i < q; ++i) sink += (uintptr_t)rhi_query_find(vguests[i]);
    for (int r = 0; r < RUNS; ++r) {
        uint64_t t0 = nsec();
        for (unsigned i = 0; i < NCALL; ++i) {
            asm volatile("" ::: "memory");
            sink += (uintptr_t)rhi_query_find(vguests[i % q]);
        }
        samples[r] = (double)(nsec() - t0) / (double)NCALL;
    }
    printf("QUERY find   %-22s %8.2f ns\n", name, median(samples));
}
int main(void)
{
    setup(QCAP);
    time_borrow("rr8", 8, 0);
    time_borrow("rr64", 64, 0);
    time_borrow("rr256", 256, 0);
    time_borrow("rr2048", 2048, 0);
    time_borrow("sticky1950-q64", 64, 1);
    time_find("rr256", 256);
    time_find("rr2048", 2048);
    printf("QUERY sink %llu\n", (unsigned long long)sink);
    return 0;
}
