#define UP2_CAT(a, b) a##b
#define UP2_CAT2(a, b) UP2_CAT(a, b)
#define UP2_NM(name) UP2_CAT2(UP2_PFX, name)
#define rhi_up_submit UP2_NM(raw_submit)
#define rhi_up_legacy_dispatch UP2_NM(legacy)
#define rhi_up_compare_begin UP2_NM(cmp_begin)
#define rhi_up_compare_observe UP2_NM(cmp_observe)
#define rhi_up_compare_end UP2_NM(cmp_end)
#include "up2_fixture.h"

static int rhi_gles_draw_up_record(d3d_device *d, const RhiUPRecord *up, uint32_t available);

#if UP2_COUNT
static uint64_t up2_all_bytes, up2_bulk_bytes;
static void *up2_count_memcpy(void *dst, const void *src, size_t n)
{
    up2_all_bytes += n;
    if (n > 8) up2_bulk_bytes += n;
    return __builtin_memcpy(dst, src, n);
}
#define memcpy up2_count_memcpy
#endif

#define rhi_slice_draw_failure(...) ((void)0)
#define RHI_UP_IMPLEMENTATION
#include UP2_INC
#undef RHI_UP_IMPLEMENTATION
#undef memcpy

_Static_assert(offsetof(RhiUPQueueRecord, up) == offsetof(Up2QueueRecord, up), "queue header drifted");
_Static_assert(sizeof(RhiUPQueueRecord) == sizeof(Up2QueueRecord), "queue record drifted");

static int rhi_legacy_up_draw(d3d_device *d, const RhiDrawRecord *draw,
    const void *vertices, uint32_t stride, const void *indices, int index32, const RhiUPSpan *span)
{
    (void)d; (void)draw; (void)vertices; (void)stride; (void)indices; (void)index32; (void)span;
    return 0;
}
static int rhi_gles_draw_up_record(d3d_device *d, const RhiUPRecord *up, uint32_t available)
{
    (void)d; (void)up; (void)available;
    return 0;
}

void UP2_NM(reset_bytes)(void)
{
#if UP2_COUNT
    up2_all_bytes = up2_bulk_bytes = 0;
#endif
}
void UP2_NM(read_bytes)(uint64_t *all, uint64_t *bulk)
{
#if UP2_COUNT
    *all = up2_all_bytes;
    *bulk = up2_bulk_bytes;
#else
    *all = *bulk = 0;
#endif
}
int UP2_NM(submit)(d3d_device *d, const RhiDrawRecord *a, uint32_t data,
    uint32_t stride, uint32_t indices, int index32)
{
    up2_begin_side(UP2_SIDE);
#if UP2_REFERENCE
    /* Exercise the current no-retention path as the behavioral reference.
     * This preserves validation, queue ordering, tracing and bulk-copy checks
     * without relying on a historical source snapshot. */
    RhiUPSpan span;
    if (!rhi_up_guest_span(a, data, stride, indices, index32, &span)) return 0;
    return rhi_up_submit_checked(d, a, data, stride, indices, index32, &span);
#else
    return UP2_NM(raw_submit)(d, a, data, stride, indices, index32);
#endif
}
