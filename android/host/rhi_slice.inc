/* Slice-only observations. No switch reads or protocol registrations here. */
#ifndef UT3_RHI_SLICE_API
#define UT3_RHI_SLICE_API
int rhi_slice_active(void);
void rhi_slice_note(const char *routine, const char *reason, uint64_t a, uint64_t b, uint64_t c, uint64_t d);
void rhi_slice_gpu_draw(void);
uint64_t rhi_slice_gpu_draws(void);
void rhi_slice_log(void);
#endif
#ifdef RHI_SLICE_IMPLEMENTATION
/* Gate is the existing mode1 + boot + token predicate, captured at startup. */
extern int rhi_boot_native_enabled(void);
int rhi_slice_active(void) { return rhi_boot_native_enabled(); }
typedef struct { const char *routine, *reason; uint64_t count, last; } RhiSliceReason;
static RhiSliceReason rhi_slice_reasons[64];
static pthread_mutex_t rhi_slice_mutex = PTHREAD_MUTEX_INITIALIZER;
static uint64_t rhi_slice_issued;
void rhi_slice_gpu_draw(void)
{
    if (rhi_slice_active()) __atomic_fetch_add(&rhi_slice_issued, 1, __ATOMIC_RELAXED);
}
uint64_t rhi_slice_gpu_draws(void)
{ return __atomic_load_n(&rhi_slice_issued, __ATOMIC_RELAXED); }
void rhi_slice_note(const char *routine, const char *reason, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
    if (!rhi_slice_active()) return;
    pthread_mutex_lock(&rhi_slice_mutex);
    unsigned i;
    for (i = 0; i < 63 && rhi_slice_reasons[i].reason; ++i)
        if (!strcmp(rhi_slice_reasons[i].routine, routine) && !strcmp(rhi_slice_reasons[i].reason, reason)) break;
    RhiSliceReason *r = &rhi_slice_reasons[i];
    if (!r->reason) { r->routine = routine; r->reason = reason; }
    if (!r->count++)
        void_log("[rhi-slice] %s reason=%s args=%llX,%llX,%llX,%llX", routine, reason,
            (unsigned long long)a, (unsigned long long)b, (unsigned long long)c, (unsigned long long)d);
    pthread_mutex_unlock(&rhi_slice_mutex);
}
void rhi_slice_log(void)
{
    if (!rhi_slice_active()) return;
    static uint64_t last_draws;
    uint64_t draws = rhi_slice_gpu_draws(), delta[64];
    char line[768];
    size_t used = (size_t)snprintf(line, sizeof line, "[rhi-slice] gpu_draw_commands=%llu top-fallbacks:",
        (unsigned long long)(draws - last_draws));
    last_draws = draws;
    pthread_mutex_lock(&rhi_slice_mutex);
    for (unsigned i = 0; i < 64; ++i) {
        delta[i] = rhi_slice_reasons[i].count - rhi_slice_reasons[i].last;
        rhi_slice_reasons[i].last = rhi_slice_reasons[i].count;
    }
    for (unsigned n = 0; n < 4; ++n) {
        unsigned top = 0;
        for (unsigned i = 1; i < 64; ++i) if (delta[i] > delta[top]) top = i;
        if (!delta[top]) break;
        used += (size_t)snprintf(line + used, sizeof line - used, " %s/%s=%llu",
            rhi_slice_reasons[top].routine, rhi_slice_reasons[top].reason, (unsigned long long)delta[top]);
        delta[top] = 0;
        if (used >= sizeof line - 160) break;
    }
    pthread_mutex_unlock(&rhi_slice_mutex);
    void_log("%s", line);
}
#endif
