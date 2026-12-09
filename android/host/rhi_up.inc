/* Shared checked producer spans. Indexed loads permit unaligned guest arrays.
 * Begin/End retains UE's pending guest allocation and forwards to these hooks. */
#include <stddef.h>
#ifndef UT3_RHI_UP_SPANS
#define UT3_RHI_UP_SPANS
static int rhi_up_elements(uint32_t primitive, uint32_t count, uint32_t *elements)
{
    uint64_t n = count;
    switch (primitive) {
    case 1: break;
    case 2: n *= 2; break;
    case 3: n += count != 0; break;
    case 4: n *= 3; break;
    case 5: case 6: n += count ? 2 : 0; break;
    default: return 0;
    }
    if (n > UINT32_MAX) return 0;
    *elements = (uint32_t)n;
    return 1;
}
static int rhi_up_span(const RhiDrawRecord *a, uint32_t stride, const void *indices,
    int index32, RhiUPSpan *out)
{
    uint32_t elements;
    if (!rhi_up_elements(a->primitive, a->primitives, &elements)) return 0;
    if (elements && !stride) return 0;
    uint64_t vertices = elements, ib = 0;
    uint32_t first = 0;
    if ((a->flags & RHI_DRAW_INDEXED_BIT) && elements) {
        if (!indices) return 0;
        ib = (uint64_t)elements * (index32 ? 4u : 2u);
        if (ib > UINT32_MAX) return 0;
        uint32_t largest = 0; first = UINT32_MAX;
        uint64_t window_end = (uint64_t)a->min_index + a->num_vertices;
        if (!a->num_vertices || window_end > UINT64_C(0x100000000)) return 0;
        for (uint32_t i = 0; i < elements; ++i) {
            uint32_t index = 0;
            memcpy(&index, (const uint8_t *)indices + (size_t)i * (index32 ? 4u : 2u), index32 ? 4u : 2u);
            if (index < a->min_index || index >= window_end) return 0;
            if (index < first) first = index;
            if (index > largest) largest = index;
        }
        vertices = (uint64_t)largest - first + 1;
    }
    uint64_t vb = vertices * stride, offset = (vb + 15u) & ~UINT64_C(15);
    uint64_t bytes = sizeof(RhiUPRecord) + offset + ib;
    /* Leave room for the queue's framing/alignment arithmetic. */
    if (bytes > UINT32_MAX - 128u) return 0;
    *out = (RhiUPSpan){elements, (uint32_t)vb, (uint32_t)ib, (uint32_t)offset, (uint32_t)bytes, first};
    return 1;
}
static int rhi_up_guest_span(const RhiDrawRecord *a, uint32_t data, uint32_t stride,
    uint32_t indices, int index32, RhiUPSpan *out)
{
    uint32_t elements;
    if (!rhi_up_elements(a->primitive, a->primitives, &elements)) return 0;
    uint64_t ib = (a->flags & RHI_DRAW_INDEXED_BIT) ? (uint64_t)elements * (index32 ? 4u : 2u) : 0;
    if (ib && (ib > UINT32_MAX || !indices || ib > UINT32_MAX - indices ||
        !void_vm_readable(indices, (uint32_t)ib))) return 0;
    if (!rhi_up_span(a, stride, ib ? GPTR(indices) : NULL, index32, out)) return 0;
    uint64_t begin = (uint64_t)data + (uint64_t)out->first_vertex * stride;
    return !out->vertex_bytes || (data && begin <= UINT32_MAX &&
        out->vertex_bytes <= UINT32_MAX - begin && void_vm_readable((uint32_t)begin, out->vertex_bytes));
}
#endif

#ifdef RHI_UP_IMPLEMENTATION
static int rhi_legacy_up_draw(d3d_device *d, const RhiDrawRecord *draw,
    const void *vertices, uint32_t stride, const void *indices, int index32, const RhiUPSpan *span);
static struct { uint64_t hash; int armed, observed, mismatch, expected, postfx; } rhi_up_qa;
static unsigned rhi_up_postfx_compare_depth;
/* Mode 1 only. Indexed UP keeps the raw guest indices from the single
 * validation walk so pack does not read them again. Null on every mode 0/2
 * path and on non-indexed draws, which keep the original pack. */
static const uint8_t *rhi_up_index_scratch;
static uint8_t *rhi_up_index_retain;
static uint32_t rhi_up_index_retain_cap;

static int rhi_up_compat(d3d_device *d, const RhiDrawRecord *a, uint32_t data,
    uint32_t stride, const RhiUPSpan *span)
{
    if (!((a->primitive == 4 || a->primitive == 5) && a->primitives == 2)) return 0;
    const d3d_state *s = &d->st;
    d3d_surface *bb = d->backbuffer;
    d3d_texture *tex = s->textures[0];
    const d3d_decl *decl = s->decl;
    if (s->rs[7] || s->rs[27] || !bb || d->rt[0] != bb ||
        s->viewport[0] || s->viewport[1] || s->viewport[2] != bb->width || s->viewport[3] != bb->height ||
        !tex || tex->rtype != 3 || !(tex->usage & 1) || !decl) return 0;
    const char *fsr = getenv("UT3_FSR1"), *aa = getenv("UT3_ANTIALIAS");
    if (!(fsr && atoi(fsr)) && !(aa && atoi(aa))) return 0;
    uint32_t uv = UINT32_MAX, pos = UINT32_MAX;
    for (int i = 0; i < decl->count; ++i) {
        const d3d_vertex_element *e = &decl->elements[i];
        if (!e->stream && e->type == 1 && e->usage == 5 && !e->usage_index) uv = e->offset;
        if (!e->stream && e->type <= 3 && !e->usage && !e->usage_index) pos = e->offset;
    }
    uint32_t count = (a->flags & RHI_DRAW_INDEXED_BIT) ? a->num_vertices : span->elements;
    /* postfx probes a prefix, unlike the indexed UP consumer. Only admit that
     * probe if its entire span is part of the checked referenced slice. */
    if (count < 4 || count > 6 || span->first_vertex ||
        (uint64_t)count * stride > span->vertex_bytes ||
        !rhi_up_fetch_valid(stride, span->vertex_bytes, uv, 8, count - 1) ||
        !rhi_up_fetch_valid(stride, span->vertex_bytes, pos, 8, count - 1)) return 0;
    float lo[2] = {1.e10f,1.e10f}, hi[2] = {-1.e10f,-1.e10f};
    float pmin[2] = {1.e10f,1.e10f}, pmax[2] = {-1.e10f,-1.e10f};
    for (uint32_t i = 0; i < count; ++i) {
        float p[2], t[2];
        memcpy(p, (const uint8_t *)GPTR(data) + (size_t)i * stride + pos, 8);
        memcpy(t, (const uint8_t *)GPTR(data) + (size_t)i * stride + uv, 8);
        for (unsigned j = 0; j < 2; ++j) {
            if (!isfinite(p[j]) || !isfinite(t[j])) return 0;
            pmin[j] = fminf(pmin[j], p[j]); pmax[j] = fmaxf(pmax[j], p[j]);
            lo[j] = fminf(lo[j], t[j]); hi[j] = fmaxf(hi[j], t[j]);
        }
    }
    float x = pmax[0] - pmin[0], y = pmax[1] - pmin[1];
    if (!((fabsf(x-2)<.02f && fabsf(y-2)<.02f) ||
        (fabsf(x-bb->width)<2 && fabsf(y-bb->height)<2))) return 0;
    float iw = (hi[0]-lo[0]) * tex->width, ih = (hi[1]-lo[1]) * tex->height;
    if (!isfinite(iw) || !isfinite(ih) || iw < 0 || ih < 0 ||
        (double)iw > UINT32_MAX || (double)ih > UINT32_MAX) return 0;
    uint32_t w = (uint32_t)lroundf(iw), h = (uint32_t)lroundf(ih);
    return w >= bb->width/4 && h >= bb->height/4 && w <= bb->width && h <= bb->height &&
        lo[0] >= -.01f && lo[1] >= -.01f && hi[0] <= 1.01f && hi[1] <= 1.01f;
}
static int rhi_up_submit_checked(d3d_device *, const RhiDrawRecord *, uint32_t, uint32_t, uint32_t, int, const RhiUPSpan *);
int rhi_up_legacy_dispatch(uint32_t device, unsigned slot, const uint32_t *args, uint32_t *result)
{
    d3d_device *d = void_com_host(device);
    int indexed = slot == 84;
    RhiDrawRecord a = {args[0], args[indexed ? 3 : 1], 0,
        indexed ? args[1] : 0, 0, indexed ? args[2] : 0, indexed ? RHI_DRAW_INDEXED_BIT : 0, 0};
    uint32_t data = args[indexed ? 6 : 2], stride = args[indexed ? 7 : 3];
    uint32_t indices = indexed ? args[4] : 0;
    int index32 = indexed && args[5] == 102;
    RhiUPSpan span;
    *result = 0x8876086cu;
    if (!d || !rhi_up_guest_span(&a, data, stride, indices, index32, &span)) return 1;
    if (rhi_postfx_native_active) {
        *result = rhi_up_submit_checked(d, &a, data, stride, indices, index32, &span) ? 0 : 0x8876086cu;
        return 1;
    }
    extern int void_postfx_draw(uint32_t, unsigned, const uint32_t *, uint32_t *);
    /* Direct COM callers have no enclosing RHI hook. Compare their checked,
     * rebased producer slice as well; the postfx comparison owns only its chain. */
    int own_compare = rhi_postfx_compare_enabled && !rhi_up_qa.armed && !rhi_up_postfx_compare_depth;
    if (own_compare) rhi_up_compare_begin(&a,data,stride,indices,index32);
    int armed = rhi_up_qa.armed;
    rhi_up_qa.armed = 0;
    int handled = 0;
    if (rhi_up_compat(d, &a, data, stride, &span)) {
        if (rhi_postfx_compare_enabled) ++rhi_up_postfx_compare_depth;
        handled = void_postfx_draw(device, slot, args, result);
        if (rhi_postfx_compare_enabled) --rhi_up_postfx_compare_depth;
    }
    rhi_up_qa.armed = armed;
    if (handled) {
        if (armed) rhi_up_qa.postfx = 1;
        if (own_compare) rhi_up_compare_end(1);
        return 1;
    }
    int ok = rhi_legacy_up_draw(d, &a, GPTR(data), stride,
        indices ? GPTR(indices) : NULL, index32, &span);
    *result = ok ? 0 : 0x8876086cu;
    if (own_compare) rhi_up_compare_end(1);
    return 1;
}
static void rhi_up_pack(RhiUPRecord *up, const RhiDrawRecord *a, uint32_t data,
    uint32_t stride, uint32_t indices, int index32, const RhiUPSpan *span)
{
    *up = (RhiUPRecord){*a, stride, span->vertex_bytes, span->index_bytes, !!index32};
    up->draw.flags |= RHI_DRAW_UP_BIT;
    uint8_t *bytes = (uint8_t *)(up + 1);
    up->draw.min_index = 0;
    up->draw.num_vertices = stride ? span->vertex_bytes / stride : 0;
    if (span->vertex_bytes) memcpy(bytes, GPTR(data + (uint64_t)span->first_vertex * stride), span->vertex_bytes);
    if (span->index_bytes) {
        const uint32_t unit = index32 ? 4u : 2u;
        uint8_t *packed_indices = bytes + span->index_offset;
        if (rhi_up_index_scratch) {
            /* Retained by the mode-1 walk. Rebase from that buffer into the
             * final index slot: one store, no guest read, no bulk memmove.
             * unit is specialized so the copies inline to halfword/word ops. */
            uint32_t base = span->first_vertex;
            if (index32) {
                for (uint32_t i = 0; i < span->elements; ++i) {
                    uint32_t value;
                    memcpy(&value, rhi_up_index_scratch + (size_t)i * 4u, 4u);
                    value -= base;
                    memcpy(packed_indices + (size_t)i * 4u, &value, 4u);
                }
            } else {
                for (uint32_t i = 0; i < span->elements; ++i) {
                    uint16_t value;
                    memcpy(&value, rhi_up_index_scratch + (size_t)i * 2u, 2u);
                    value = (uint16_t)(value - base);
                    memcpy(packed_indices + (size_t)i * 2u, &value, 2u);
                }
            }
        } else {
            /* Mode 0/2 and the non-indexed/fallback path. One bulk copy, then
             * rebase in place. Identical to the previous producer. */
            memcpy(packed_indices, GPTR(indices), span->index_bytes);
            for (uint32_t i = 0; i < span->elements; ++i) {
                uint32_t value = 0;
                memcpy(&value, packed_indices + (size_t)i * unit, unit);
                value -= span->first_vertex;
                memcpy(packed_indices + (size_t)i * unit, &value, unit);
            }
        }
    }
}
typedef struct {
    uint32_t record_bytes, postfx_choices;
    RhiUPRecord up;
} RhiUPQueueRecord;
static void rhi_up_pack_queue(RhiUPQueueRecord *queue, const RhiDrawRecord *a, uint32_t data,
    uint32_t stride, uint32_t indices, int index32, const RhiUPSpan *span)
{
    queue->record_bytes = span->bytes;
    queue->postfx_choices = (a->primitive == 4 || a->primitive == 5) && a->primitives == 2 ? rhi_postfx_choices() : 0;
    rhi_up_pack(&queue->up, a, data, stride, indices, index32, span);
}
static void run_rhi_up(void *payload)
{
    const RhiUPQueueRecord *queue = payload;
    if (queue->postfx_choices && rhi_postfx_draw_record(RDEV, &queue->up, queue->record_bytes, queue->postfx_choices)) return;
    int ok = d3d_vk_active ? rhi_vk_draw_up_record(RDEV, &queue->up, queue->record_bytes) :
        rhi_gles_draw_up_record(RDEV, &queue->up, queue->record_bytes);
    if (!ok) rhi_slice_draw_failure(RDEV, &queue->up.draw, "run_rhi_up");
}
/* One guest walk for a mode-1 indexed UP draw. Index bytes are bounded by
 * PrimitiveCount before the walk (exact, and the upper bound). The compact
 * vertex slice is <= NumVertices*stride, the upper bound from MinVertexIndex
 * and NumVertices. Returns 1 with *out filled and the raw indices retained,
 * 0 when the draw is rejected the same way as rhi_up_guest_span, and -1 when
 * the retain buffer cannot be used so the caller must take that original path.
 * State sync and the ring are not touched here: a rejected index must not
 * publish a state record. */
static int rhi_up_prepare_indexed(const RhiDrawRecord *a, uint32_t data, uint32_t stride,
    uint32_t indices, int index32, RhiUPSpan *out)
{
    uint32_t elements;
    if (!rhi_up_elements(a->primitive, a->primitives, &elements)) return 0;
    uint64_t ib64 = (uint64_t)elements * (index32 ? 4u : 2u);
    if (!ib64 || ib64 > UINT32_MAX || !indices || ib64 > UINT32_MAX - indices ||
        !void_vm_readable(indices, (uint32_t)ib64)) return 0;
    if (!stride) return 0;
    uint64_t window_end = (uint64_t)a->min_index + a->num_vertices;
    if (!a->num_vertices || window_end > UINT64_C(0x100000000)) return 0;
    uint32_t ib = (uint32_t)ib64;
    /* Above this, keep the no-allocation producer. UP draws in the traced
     * scene are far smaller; the fallback is byte-identical. */
    if (ib > rhi_up_index_retain_cap) {
        if (ib > (8u << 20)) return -1;
        void *grown = realloc(rhi_up_index_retain, ib);
        if (!grown) return -1;
        rhi_up_index_retain = grown;
        rhi_up_index_retain_cap = ib;
    }
    const uint8_t *src = (const uint8_t *)GPTR(indices);
    uint32_t largest = 0, first = UINT32_MAX;
    if (index32) {
        for (uint32_t i = 0; i < elements; ++i) {
            uint32_t index;
            memcpy(&index, src + (size_t)i * 4u, 4u);
            memcpy(rhi_up_index_retain + (size_t)i * 4u, &index, 4u);
            if (index < a->min_index || index >= window_end) return 0;
            if (index < first) first = index;
            if (index > largest) largest = index;
        }
    } else {
        for (uint32_t i = 0; i < elements; ++i) {
            uint16_t half;
            memcpy(&half, src + (size_t)i * 2u, 2u);
            memcpy(rhi_up_index_retain + (size_t)i * 2u, &half, 2u);
            uint32_t index = half;
            if (index < a->min_index || index >= window_end) return 0;
            if (index < first) first = index;
            if (index > largest) largest = index;
        }
    }
    uint64_t vertices = (uint64_t)largest - first + 1u;
    uint64_t vb = vertices * stride, offset = (vb + 15u) & ~UINT64_C(15);
    uint64_t bytes = sizeof(RhiUPRecord) + offset + ib;
    if (bytes > UINT32_MAX - 128u) return 0;
    *out = (RhiUPSpan){elements, (uint32_t)vb, ib, (uint32_t)offset, (uint32_t)bytes, first};
    uint64_t begin = (uint64_t)data + (uint64_t)out->first_vertex * stride;
    return !out->vertex_bytes || (data && begin <= UINT32_MAX &&
        out->vertex_bytes <= UINT32_MAX - begin && void_vm_readable((uint32_t)begin, out->vertex_bytes));
}
int rhi_up_submit(d3d_device *d, const RhiDrawRecord *a, uint32_t data,
    uint32_t stride, uint32_t indices, int index32)
{
    /* Indexed mode 1: one validation walk, then the existing submit. Vertex
     * bytes are still copied once, from the guest into the final ring record,
     * inside rhi_up_pack. Non-indexed DrawPrimitiveUP and the huge-index
     * fallback keep rhi_up_guest_span + rhi_up_span unchanged. */
    if ((a->flags & RHI_DRAW_INDEXED_BIT) && a->primitives) {
        RhiUPSpan span;
        int prepared = rhi_up_prepare_indexed(a, data, stride, indices, index32, &span);
        if (!prepared) return 0;
        if (prepared > 0) {
            rhi_up_index_scratch = rhi_up_index_retain;
            int ok = rhi_up_submit_checked(d, a, data, stride, indices, index32, &span);
            rhi_up_index_scratch = NULL;
            return ok;
        }
    }
    RhiUPSpan span;
    if (!rhi_up_guest_span(a, data, stride, indices, index32, &span)) return 0;
    return rhi_up_submit_checked(d,a,data,stride,indices,index32,&span);
}
static int rhi_up_submit_checked(d3d_device *d, const RhiDrawRecord *a, uint32_t data,
    uint32_t stride, uint32_t indices, int index32, const RhiUPSpan *checked)
{
    const RhiUPSpan span=*checked;
    if (!a->primitives) return 1;
    /* The existing state sync and ring preserve ordering, big-record ownership,
     * inline execution and back-pressure. Never retain a guest data pointer. */
    d3d_rt_stats_t before, after;
    const int trace = rhi_trace_enabled;
    if (__builtin_expect(trace, 0)) d3d_rt_stats(&before);
    d3d_rt_sync_state(d);
    RhiUPQueueRecord *queue = d3d_rt_begin(run_rhi_up, offsetof(RhiUPQueueRecord, up) + span.bytes);
    rhi_up_pack_queue(queue, a, data, stride, indices, index32, &span);
    d3d_rt_commit();
    /* Preserve lifetime for any stream/index references the backend consults
     * while recording this UP draw (including rejected nonzero streams). */
    uint64_t at = d3d_rt_position();
    if (at) for (unsigned i = 1; i < 16; ++i)
        if (d->st.streams[i]) BUF_RT((d3d_buffer *)d->st.streams[i])->read_at = at;
    if (__builtin_expect(trace, 0)) {
        d3d_rt_stats(&after);
        rhi_up_event(RHI_UP_BYTES, (uint64_t)span.vertex_bytes + span.index_bytes);
        rhi_up_event(RHI_UP_COPIES, !!span.vertex_bytes + !!span.index_bytes);
        rhi_up_event(RHI_UP_STALLS, after.ring_waits - before.ring_waits);
    }
    return 1;
}
static uint64_t rhi_up_hash(const RhiUPRecord *up, uint32_t available)
{
    const uint8_t *vertices;
    const void *indices;
    if (!rhi_up_decode(up, available, &vertices, &indices)) return 0;
    RhiUPSpan decoded;
    if (!rhi_up_span(&up->draw, up->stride, up->index_bytes ? indices : NULL, up->index32, &decoded) ||
        decoded.first_vertex || decoded.vertex_bytes != up->vertex_bytes) return 0;
    uint32_t words[] = {up->draw.primitive, up->draw.primitives, up->draw.min_index,
        up->draw.num_vertices, up->draw.base_vertex, up->draw.start, up->draw.state_bytes,
        !!(up->draw.flags & RHI_DRAW_INDEXED_BIT),
        up->stride, up->vertex_bytes, up->index_bytes, up->index32};
    uint64_t hash = draw_hash_bytes(UINT64_C(14695981039346656037), words, sizeof words);
    hash = draw_hash_bytes(hash, vertices, up->vertex_bytes);
    if (up->index_bytes) hash = draw_hash_bytes(hash, indices, up->index_bytes);
    return hash;
}
void rhi_up_compare_begin(const RhiDrawRecord *a, uint32_t data, uint32_t stride, uint32_t indices, int index32)
{
    /* QA exercises the actual production packer, including its payload copies.
     * Scratch and hashing exist only in mode 2; retain capacity across calls. */
    static RhiUPQueueRecord *candidate;
    static uint32_t capacity;
    RhiUPSpan span;
    rhi_up_qa.armed = 1;
    int valid = rhi_up_guest_span(a, data, stride, indices, index32, &span);
    rhi_up_qa.observed = rhi_up_qa.mismatch = rhi_up_qa.postfx = 0;
    rhi_up_qa.expected = valid && a->primitives != 0;
    rhi_up_qa.hash = 0;
    if (valid && a->primitives) {
        uint32_t bytes = offsetof(RhiUPQueueRecord, up) + span.bytes;
        if (bytes > capacity) {
            void *grown = realloc(candidate, bytes);
            if (!grown) { rhi_up_qa.mismatch = 1; return; }
            candidate = grown; capacity = bytes;
        }
        rhi_up_pack_queue(candidate, a, data, stride, indices, index32, &span);
        if (candidate->record_bytes == span.bytes)
            rhi_up_qa.hash = rhi_up_hash(&candidate->up, candidate->record_bytes);
        rhi_up_qa.mismatch |= !rhi_up_qa.hash;
    }
}
void rhi_up_compare_observe(uint32_t primitive, uint32_t primitives, uint32_t min_index,
    int indexed, const void *vertices, uint32_t stride, const void *indices, int index32,
    uint32_t vertex_bytes, uint32_t index_bytes)
{
    if (!rhi_up_qa.armed) return;
    /* Legacy draw_args has a different header; hash its published lengths and
     * payload with the same bounded decoder, without issuing a second GPU draw. */
    size_t size = sizeof(RhiUPRecord) + (((uint64_t)vertex_bytes + 15u) & ~UINT64_C(15)) + index_bytes;
    RhiUPRecord *record = malloc(size);
    ++rhi_up_qa.observed;
    if (!record) { rhi_up_qa.mismatch = 1; return; }
    *record = (RhiUPRecord){{primitive, primitives, 0, min_index, 0,
        stride ? vertex_bytes / stride : 0, indexed ? RHI_DRAW_INDEXED_BIT : 0, 0},
        stride, vertex_bytes, index_bytes, !!index32};
    uint8_t *bytes = (uint8_t *)(record + 1);
    memcpy(bytes, vertices, vertex_bytes);
    if (index_bytes) memcpy(bytes + ((vertex_bytes + 15u) & ~15u), indices, index_bytes);
    uint64_t hash = size <= UINT32_MAX ? rhi_up_hash(record, (uint32_t)size) : 0;
    rhi_up_qa.mismatch |= !hash || hash != rhi_up_qa.hash;
    free(record);
}
void rhi_up_compare_end(int reset_matches)
{
    if (!rhi_up_qa.armed) return;
    rhi_up_qa.armed = 0;
    if (rhi_up_qa.postfx && reset_matches) return;
    if (rhi_up_qa.postfx) rhi_up_qa.expected = 0;
    int mismatch = rhi_up_qa.mismatch || !reset_matches || rhi_up_qa.observed != rhi_up_qa.expected;
    rhi_draw_count(0, 1, mismatch);
    if (__builtin_expect(rhi_trace_enabled, 0)) {
        rhi_up_event(RHI_UP_COMPARES, 1);
        rhi_up_event(RHI_UP_MISMATCHES, mismatch);
    }
    static unsigned reports;
    if (mismatch && reports++ < 8) void_log("[rhi-up] mismatch payload/topology/stride/reset/submission");
}
#endif
