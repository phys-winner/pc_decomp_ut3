/* Shared decode and producer-side publication into the existing GLES/Vulkan
 * shadow. The ordered draw patches snapshot these bytes, never block pointers. */
#ifndef UT3_RHI_STATE_DECODE
#define UT3_RHI_STATE_DECODE
#include "rhi_context.h"
#include <string.h>
static inline void rhi_state_decode(RhiStateBlock *b, RhiRefKind kind, const uint32_t *fields)
{
    static const uint8_t states[5][13] = {
        {27,171,19,20,206,209,207,208,15,25,24},
        {52,185,56,53,54,55,189,186,187,188,58,59,57},
        {7,14,23}, {8,22,195,175}, {5,6,7,1,2,3,8}
    };
    static const uint8_t counts[5] = {11,13,3,4,7};
    unsigned group = kind - RHI_REF_BLEND;
    b->kind = kind;
    b->count = counts[group];
    memcpy(b->state, states[group], b->count);
    memcpy(b->value, fields, b->count * sizeof *fields);
}
/* Which immutable render block a legacy write invalidates (zero: independent
 * state, e.g. sRGB write, scissor, clip planes and point sprite enable). */
static inline unsigned rhi_state_group(unsigned rs)
{
    static const uint8_t group[256] = {
        [27]=1,[171]=1,[19]=1,[20]=1,[206]=1,[209]=1,[207]=1,[208]=1,[15]=1,[25]=1,[24]=1,
        [52]=2,[185]=2,[56]=2,[53]=2,[54]=2,[55]=2,[189]=2,[186]=2,[187]=2,[188]=2,[58]=2,[59]=2,[57]=2,
        [7]=3,[14]=3,[23]=3,[8]=4,[22]=4,[195]=4,[175]=4
    };
    return rs < 256 ? group[rs] : 0;
}
#endif

#ifdef RHI_STATE_DEVICE
static void *rhi_state_device;
static RhiStateCache *rhi_state_cache;
static inline RhiStateCache *rhi_states(d3d_device *d)
{
    if (rhi_state_device != d || !rhi_state_cache) {
        rhi_state_device = d;
        rhi_state_cache = rhi_context_states(d);
    }
    return rhi_state_cache;
}
static void rhi_states_reset(void)
{
    if (rhi_state_cache) memset(rhi_state_cache, 0, sizeof *rhi_state_cache);
    rhi_state_device = NULL;
    rhi_state_cache = NULL;
}
static inline void rhi_state_event(unsigned counter)
{
    if (__builtin_expect(rhi_trace_enabled, 0)) rhi_state_count(counter);
}
static inline void rhi_states_invalidate(d3d_device *d, unsigned state)
{
    unsigned group = rhi_state_group(state);
    if (group) rhi_states(d)->render[group - 1] = (RhiBinding){0};
}
/* This is the backend's canonical shadow, also written by the legacy adapter.
 * One dirty publication per changed value; no COM setter or guest enum decode. */
static void rhi_state_publish(d3d_device *d, const RhiStateBlock *b, uint32_t bias)
{
    for (unsigned i = 0; i < b->count; ++i) {
        unsigned state = b->state[i];
        uint32_t value = b->kind == RHI_REF_RASTER && i == 2 ? bias : b->value[i];
        if (d->st.rs[state] != value) {
            d->st.rs[state] = value;
            DIRTY(d, d->st.rs[state]);
        }
    }
}
static int rhi_state_bias(const RhiStateBlock *b, uint32_t offset, uint32_t *bias)
{
    float a, add, sum;
    memcpy(&a, &b->value[2], 4); memcpy(&add, &offset, 4);
    sum = a + add;
    if (!isfinite(a) || !isfinite(add) || !isfinite(sum)) return 0;
    memcpy(bias, &sum, 4);
    return 1;
}
static int rhi_state_apply(d3d_device *d, uint32_t guest, RhiRefKind kind, uint32_t offset)
{
    RhiStateCache *cache = rhi_states(d);
    RhiBinding *last = &cache->render[kind - RHI_REF_BLEND];
    if (last->guest == guest && (kind != RHI_REF_RASTER || cache->bias_offset == offset)) {
        rhi_state_event(RHI_STATE_SKIP);
        return 1;
    }
    rhi_state_event(RHI_STATE_LOOKUP);
    RhiStateBlock *b = rhi_state_find(guest, kind);
    if (!b) return 0;
    uint32_t bias = 0;
    if (kind == RHI_REF_RASTER) {
        if (!rhi_state_bias(b, offset, &bias)) return 0;
        cache->bias_offset = offset;
    }
    rhi_state_publish(d, b, bias);
    *last = (RhiBinding){guest, b->handle};
    rhi_state_event(RHI_STATE_APPLY);
    return 1;
}
#endif
