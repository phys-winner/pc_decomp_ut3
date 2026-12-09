/* Shared producer/consumer span tracking. No allocation, locks or guest access. */
#ifndef UT3_RHI_CONSTANTS_INC
#define UT3_RHI_CONSTANTS_INC
#include "rhi_context.h"
#include <string.h>
extern int rhi_trace_enabled;
enum { RHI_CONSTANT_MIRROR, RHI_CONSTANT_SET, RHI_CONSTANT_CHANGE };
static inline unsigned rhi_constant_limit(unsigned bank)
{ return bank % 3 ? 16u : bank ? 224u : 256u; }
static inline unsigned rhi_constant_width(unsigned bank) { return bank % 3 == 2 ? 4u : 16u; }
static inline unsigned rhi_constant_slot(unsigned bank)
{ return bank % 3 == 0 ? 0u : bank % 3 == 1 ? 256u : 272u; }
static inline size_t rhi_constant_offset(unsigned bank)
{
    static const size_t offsets[] = {offsetof(RhiConstantData, vs_f), offsetof(RhiConstantData, vs_i),
        offsetof(RhiConstantData, vs_b), offsetof(RhiConstantData, ps_f),
        offsetof(RhiConstantData, ps_i), offsetof(RhiConstantData, ps_b)};
    return offsets[bank];
}
static inline void *rhi_constant_bytes(RhiConstants *c, unsigned bank, unsigned first)
{ return (uint8_t *)c->data + rhi_constant_offset(bank) + first * rhi_constant_width(bank); }
static inline void rhi_constants_invalidate(RhiConstants *c)
{
    ++c->generation;
    c->pending_summary = 1;
    for (unsigned bank = 0; bank < 6; ++bank)
        for (unsigned i = 0; i < rhi_constant_limit(bank); ++i) {
            unsigned stage = bank / 3, slot = rhi_constant_slot(bank) + i;
            c->changed[stage][slot] = c->stage[stage] = c->generation;
            c->pending[stage][slot / 32] |= 1u << (slot % 32);
        }
}
/* Width is the actual D3D register width, including all 16 bytes of a rounded
 * final float vector. Compare bytes (NaN payloads and signed zero matter). */
static inline int rhi_constants_write(RhiConstants *c, unsigned bank, unsigned first,
    unsigned count, const void *source, int accounting)
{
    if (bank >= 6 || first > rhi_constant_limit(bank) || count > rhi_constant_limit(bank) - first) return 0;
    unsigned width = rhi_constant_width(bank), stage = bank / 3, slot = rhi_constant_slot(bank) + first;
    uint8_t *dst = rhi_constant_bytes(c, bank, first);
    const uint8_t *src = source;
    size_t bytes = (size_t)count * width, changed = 0;
    if (bytes && memcmp(dst, src, bytes)) {
        c->pending_summary = 1;
        uint64_t generation = ++c->generation;
        /* Fixed widths let the compiler inline register comparisons/copies;
         * a runtime-sized memcmp/memcpy here calls libc for every register. */
        for (unsigned i = 0; i < count; ++i) {
            uint8_t *d = dst + i * width;
            const uint8_t *s = src + i * width;
            int equal = width == 16 ? !memcmp(d, s, 16) : !memcmp(d, s, 4);
            if (!equal) {
                if (width == 16) memcpy(d, s, 16); else memcpy(d, s, 4);
                c->changed[stage][slot + i] = generation;
                c->pending[stage][(slot + i) / 32] |= 1u << ((slot + i) % 32);
                changed += width;
            }
        }
        c->stage[stage] = generation;
    }
    if (__builtin_expect(rhi_trace_enabled, 0)) {
        if (accounting == RHI_CONSTANT_SET) rhi_constants_count_set(bytes, changed);
        else if (accounting == RHI_CONSTANT_CHANGE && changed) rhi_constants_count_changed(changed);
    }
    return changed != 0;
}
/* A last-seen generation belongs to one program and stage. A program first
 * sees every declared register, even initial zeroes; dormant programs retain
 * history without a bounded dirty-log that could lose old writes. */
static inline int rhi_constants_span(const RhiConstants *c, unsigned bank, unsigned first,
    unsigned count, uint64_t seen, unsigned *lo, unsigned *hi)
{
    const uint64_t *versions = c->changed[bank / 3] + rhi_constant_slot(bank) + first;
    unsigned a = 0, b = count;
    if (seen) {
        while (a < b && versions[a] <= seen) ++a;
        while (b > a && versions[b - 1] <= seen) --b;
    }
    *lo = first + a; *hi = first + b;
    return a < b;
}
static inline int rhi_constants_pending(const RhiConstants *c)
{
    return c->pending_summary != 0;
}
static inline void rhi_constants_uploaded(size_t bytes)
{ if (__builtin_expect(rhi_trace_enabled, 0)) rhi_constants_count_upload(bytes); }
#endif
