#include "rhi_context.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include "rhi_state.inc"

static _Atomic uint64_t draw_records, draw_bytes, draw_compares, draw_mismatches;
void rhi_draw_count(uint32_t bytes, int compare, int mismatch)
{
    if (bytes) {
        atomic_fetch_add_explicit(&draw_records, 1, memory_order_relaxed);
        atomic_fetch_add_explicit(&draw_bytes, bytes, memory_order_relaxed);
    }
    if (compare) atomic_fetch_add_explicit(&draw_compares, 1, memory_order_relaxed);
    if (mismatch) atomic_fetch_add_explicit(&draw_mismatches, 1, memory_order_relaxed);
}
void rhi_draw_counters(RhiDrawCounters *out)
{
    *out = (RhiDrawCounters){atomic_load_explicit(&draw_records, memory_order_relaxed),
        atomic_load_explicit(&draw_bytes, memory_order_relaxed),
        atomic_load_explicit(&draw_compares, memory_order_relaxed),
        atomic_load_explicit(&draw_mismatches, memory_order_relaxed)};
}

typedef struct {
    void *legacy;
    uint32_t guest, ref, bytes, generation, next;
    RhiRefKind kind;
    int state; /* 0 free, 1 live, 2 awaiting ordered CPU retirement, 3 exhausted */
    uint32_t aliases[4], alias_count;
    RhiStateBlock block;
    RhiBuffer *buffer;
} RhiSlot;
typedef struct { uint32_t guest; RhiHandle handle; } RhiAlias;
struct RhiContext {
    uint32_t guest, device;
    uint32_t generation;
    int live_instance; /* registered by guest RHI address; legacy rows stay 0 */
    int assoc_mode; /* -1 none; 0 or 2 remember com.guest. Mode 1 never sets this. */
    void *legacy;
    RhiConstants constants;
    RhiStateCache states;
    struct RhiContext *next;
};
static pthread_mutex_t refs_lock = PTHREAD_MUTEX_INITIALIZER;
static RhiSlot *slots;
static uint32_t capacity, used, free_slot;
static RhiAlias *aliases;
static uint32_t alias_capacity, alias_used, tombstones;
enum { RHI_ALIAS_CACHE_SIZE = 2048 };
/* Store handles, never slab pointers: allocations may relocate slots. Every
 * alias is evicted before retirement; generation is still checked on hits. */
static RhiAlias alias_cache[RHI_ALIAS_CACHE_SIZE];
RhiQueryBinding rhi_query_binding;
RhiQueryCacheSlot rhi_query_cache[RHI_QUERY_CACHE_SIZE];
uint32_t rhi_query_cache_epoch = 1;
/* Serialized producer only; retired render payloads no longer have aliases. */
static uint32_t live_queries;
static uint32_t live_buffers;
static struct { uint32_t guest; RhiBuffer *buffer; } buffer_binding;
static struct { uint32_t guest; RhiHandle handle; RhiBuffer *buffer; } stream_buffer_binding[16];
static RhiRefCounters counters;
static RhiContext *contexts, *last_context;
/* Producer-only last hit. The render thread never reads it. A hit does not lock. */
typedef struct { uint32_t rhi, generation; RhiContext *ctx; } RhiInstanceCache;
static RhiInstanceCache rhi_instance_cache;
static uint32_t rhi_instance_epoch;
RhiProducer rhi_producer;
RhiContextBinding rhi_context_binding;
static _Atomic uint64_t constant_counts[5];
static _Atomic uint64_t query_counts[RHI_QUERY_COUNTERS];
static _Atomic uint64_t state_counts[RHI_STATE_COUNTERS];
void rhi_state_count(unsigned counter)
{ atomic_fetch_add_explicit(&state_counts[counter], 1, memory_order_relaxed); }
void rhi_state_counters(uint64_t out[RHI_STATE_COUNTERS])
{
    for (unsigned i = 0; i < RHI_STATE_COUNTERS; ++i)
        out[i] = atomic_load_explicit(&state_counts[i], memory_order_relaxed);
}
void rhi_query_count(unsigned counter)
{ atomic_fetch_add_explicit(&query_counts[counter], 1, memory_order_relaxed); }
void rhi_query_counters(uint64_t out[RHI_QUERY_COUNTERS])
{
    for (unsigned i = 0; i < RHI_QUERY_COUNTERS; ++i)
        out[i] = atomic_load_explicit(&query_counts[i], memory_order_relaxed);
}
void rhi_constants_count_set(uint64_t bytes, uint64_t changed)
{
    atomic_fetch_add_explicit(&constant_counts[0], 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&constant_counts[1], bytes, memory_order_relaxed);
    atomic_fetch_add_explicit(&constant_counts[2], changed, memory_order_relaxed);
}
void rhi_constants_count_upload(uint64_t bytes)
{ atomic_fetch_add_explicit(&constant_counts[bytes ? 3 : 4], bytes ? bytes : 1, memory_order_relaxed); }
void rhi_constants_count_changed(uint64_t changed)
{ atomic_fetch_add_explicit(&constant_counts[2], changed, memory_order_relaxed); }
void rhi_constants_counters(RhiConstantCounters *out)
{
    *out = (RhiConstantCounters){atomic_load(&constant_counts[0]), atomic_load(&constant_counts[1]),
        atomic_load(&constant_counts[2]), atomic_load(&constant_counts[3]), atomic_load(&constant_counts[4])};
}

static void *checked_calloc(size_t count, size_t size)
{
    void *p = calloc(count, size);
    if (!p) abort();
    return p;
}
static uint32_t alias_index(uint32_t guest, uint32_t cap)
{
    /* Multiplication followed by a low-bit mask preserves allocator alignment
     * and forms long probe chains. Fold high bits before the final mask. */
    guest ^= guest >> 16;
    guest *= 0x7feb352du;
    guest ^= guest >> 15;
    return guest & (cap - 1);
}
static RhiAlias *alias_find(uint32_t guest)
{
    if (!alias_capacity || !guest || guest == UINT32_MAX) return NULL;
    uint32_t at = alias_index(guest, alias_capacity);
    while (aliases[at].guest) {
        if (aliases[at].guest == guest) return &aliases[at];
        at = (at + 1) & (alias_capacity - 1);
    }
    return NULL;
}
static RhiHandle alias_borrow(uint32_t guest)
{
    if (!guest || guest == UINT32_MAX) return 0;
    RhiAlias *cached = &alias_cache[alias_index(guest, RHI_ALIAS_CACHE_SIZE)];
    if (cached->guest == guest) return cached->handle;
    RhiAlias *a = alias_find(guest);
    if (!a) return 0;
    *cached = *a;
    return a->handle;
}
static void rhi_query_cache_drop(uint32_t key)
{
    if (!key) return;
    uint32_t i = rhi_query_cache_index(key);
    for (uint32_t n = 0; n < 2u; ++n) {
        RhiQueryCacheSlot *s = &rhi_query_cache[(i + n) & (RHI_QUERY_CACHE_SIZE - 1u)];
        if (s->guest == key) *s = (RhiQueryCacheSlot){0};
    }
    if (rhi_query_binding.guest == key) rhi_query_binding = (RhiQueryBinding){0};
}
static void rhi_query_cache_store(uint32_t guest, RhiHandle handle, RhiQuery *query)
{
    RhiQueryCacheSlot slot = {guest, rhi_query_cache_epoch, handle, query};
    uint32_t i = rhi_query_cache_index(guest);
    RhiQueryCacheSlot *empty = NULL;
    for (uint32_t n = 0; n < 2u; ++n) {
        RhiQueryCacheSlot *s = &rhi_query_cache[(i + n) & (RHI_QUERY_CACHE_SIZE - 1u)];
        if (s->guest == guest && s->epoch == rhi_query_cache_epoch) { *s = slot; return; }
        if (!empty && (!s->guest || s->epoch != rhi_query_cache_epoch)) empty = s;
    }
    *(empty ? empty : &rhi_query_cache[i]) = slot;
}
void rhi_query_cache_invalidate(void)
{
    uint32_t next = rhi_query_cache_epoch + 1u;
    if (!next) {
        memset(rhi_query_cache, 0, sizeof rhi_query_cache);
        next = 1;
    }
    rhi_query_cache_epoch = next;
    rhi_query_binding = (RhiQueryBinding){0};
}
RhiQuery *rhi_query_find(uint32_t guest)
{
    /* Only the serialized guest producer changes aliases, allocates slabs or
     * reads live query slots. Reclamation changes retired slots only, under
     * refs_lock. The inline borrow hits the binding or the query map first;
     * this is the miss path and must not scan. */
    if (!guest || !live_queries) return NULL;
    RhiHandle handle = alias_borrow(guest);
    if (!handle) return NULL;
    RhiSlot *s = &slots[(uint32_t)handle];
    if (s->kind != RHI_REF_QUERY || s->state != 1 || !s->legacy ||
        s->generation != (uint32_t)(handle >> 32)) return NULL;
    rhi_query_binding = (RhiQueryBinding){guest, handle, s->legacy};
    rhi_query_cache_store(guest, handle, s->legacy);
    return s->legacy;
}
RhiStateBlock *rhi_state_find(uint32_t guest, RhiRefKind kind)
{
    /* Serialized producer, like queries. Retired slots alone are reclaimed by
     * the render thread; never retain this pointer across a registry allocation. */
    RhiHandle handle = alias_borrow(guest);
    if (!handle) return NULL;
    RhiSlot *s = &slots[(uint32_t)handle];
    return s->state == 1 && s->kind == kind &&
        s->generation == (uint32_t)(handle >> 32) ? &s->block : NULL;
}
RhiBuffer *rhi_buffer_find(uint32_t guest)
{
    if (!guest || !live_buffers) return NULL;
    if (buffer_binding.guest == guest) return buffer_binding.buffer;
    RhiHandle handle = alias_borrow(guest);
    if (!handle) return NULL;
    RhiSlot *s = &slots[(uint32_t)handle];
    if (s->state != 1 || s->generation != (uint32_t)(handle >> 32) || !s->buffer) return NULL;
    buffer_binding.guest = guest; buffer_binding.buffer = s->buffer;
    return s->buffer;
}
RhiBuffer *rhi_buffer_find_slot(unsigned slot, uint32_t guest)
{
    if (slot >= 16 || !guest) return NULL;
    typeof(stream_buffer_binding[0]) *cached = &stream_buffer_binding[slot];
    if (cached->guest == guest && cached->buffer && cached->buffer->handle == cached->handle)
        return cached->buffer;
    RhiBuffer *buffer = rhi_buffer_find(guest);
    *cached = (typeof(*cached)){guest, buffer ? buffer->handle : 0, buffer};
    return buffer;
}
void rhi_buffer_register(RhiBuffer *buffer)
{
    RhiRefKind kind = buffer->index_width ? RHI_REF_INDEX : RHI_REF_VERTEX;
    buffer->handle = rhi_refs_create(kind, buffer->guest, buffer->guest + 4,
        buffer->backend, buffer->size);
    /* A serialized producer is the only observer of live buffer pointers. */
    slots[(uint32_t)buffer->handle].buffer = buffer;
    ++live_buffers;
}
void rhi_state_create(RhiRefKind kind, uint32_t ref, const uint32_t *fields)
{
    unsigned counts[] = {11,13,3,4,7};
    RhiHandle handle = rhi_refs_create(kind, ref - 8, ref, NULL,
        8 + 4 * counts[kind - RHI_REF_BLEND]);
    RhiStateBlock *b = &slots[(uint32_t)handle].block;
    rhi_state_decode(b, kind, fields);
    b->handle = handle;
}
static void alias_insert(uint32_t guest, RhiHandle handle)
{
    uint32_t at = alias_index(guest, alias_capacity);
    while (aliases[at].guest && aliases[at].guest != UINT32_MAX)
        at = (at + 1) & (alias_capacity - 1);
    if (aliases[at].guest) --tombstones;
    aliases[at] = (RhiAlias){ guest, handle };
    alias_cache[alias_index(guest, RHI_ALIAS_CACHE_SIZE)] = aliases[at];
    ++alias_used;
}
static void alias_reserve(void)
{
    if (alias_capacity && (alias_used + tombstones + 1) * 2 < alias_capacity) return;
    uint32_t old_capacity = alias_capacity;
    RhiAlias *old = aliases;
    if (!alias_capacity) alias_capacity = 256;
    else if ((alias_used + 1) * 4 >= alias_capacity) alias_capacity *= 2;
    aliases = checked_calloc(alias_capacity, sizeof *aliases);
    alias_used = tombstones = 0;
    for (uint32_t i = 0; i < old_capacity; ++i)
        if (old[i].guest && old[i].guest != UINT32_MAX) alias_insert(old[i].guest, old[i].handle);
    free(old);
}
static RhiHandle slot_handle(uint32_t i)
{
    return (uint64_t)slots[i].generation << 32 | i;
}
static RhiSlot *slot_check(RhiHandle handle, RhiRefKind kind)
{
    uint32_t i = (uint32_t)handle;
    if (!i || i > used || slots[i].state != 1 || slots[i].generation != (uint32_t)(handle >> 32)) {
        ++counters.stale;
        return NULL;
    }
    if (slots[i].kind != kind) { ++counters.wrong_kind; return NULL; }
    return &slots[i];
}
static int alias_add(RhiHandle handle, uint32_t guest)
{
    if (!guest || guest == UINT32_MAX) return 0;
    RhiAlias *found = alias_find(guest);
    if (found) return found->handle == handle;
    RhiSlot *s = &slots[(uint32_t)handle];
    if (s->alias_count == 4) return 0;
    alias_reserve();
    alias_insert(guest, handle);
    s->aliases[s->alias_count++] = guest;
    return 1;
}
RhiHandle rhi_refs_create(RhiRefKind kind, uint32_t guest, uint32_t ref, void *legacy, uint32_t bytes)
{
    pthread_mutex_lock(&refs_lock);
    /* A duplicate live address is an integration error, never a second identity. */
    if (!guest || !ref || guest == UINT32_MAX || ref == UINT32_MAX || alias_find(guest) || alias_find(ref)) abort();
    uint32_t i = free_slot;
    if (i) free_slot = slots[i].next;
    else {
        if (used + 1 >= capacity) {
            uint32_t next = capacity ? capacity * 2 : 256;
            RhiSlot *p = checked_calloc(next, sizeof *p);
            if (slots) memcpy(p, slots, capacity * sizeof *p);
            free(slots); slots = p; capacity = next;
        }
        i = ++used;
        slots[i].generation = 1;
    }
    uint32_t generation = slots[i].generation;
    slots[i] = (RhiSlot){ .legacy = legacy, .guest = guest, .ref = ref,
        .bytes = bytes, .generation = generation, .kind = kind, .state = 1 };
    RhiHandle handle = slot_handle(i);
    if (!alias_add(handle, guest) || !alias_add(handle, ref)) abort();
    ++counters.live;
    if (kind == RHI_REF_QUERY) ++live_queries;
    pthread_mutex_unlock(&refs_lock);
    return handle;
}
int rhi_refs_alias(RhiHandle handle, uint32_t guest)
{
    pthread_mutex_lock(&refs_lock);
    uint32_t i = (uint32_t)handle;
    int ok = i && i <= used && slots[i].state == 1 && slot_handle(i) == handle;
    if (ok) ok = alias_add(handle, guest);
    else ++counters.stale;
    pthread_mutex_unlock(&refs_lock);
    return ok;
}
RhiHandle rhi_refs_lookup(uint32_t guest, RhiRefKind kind)
{
    if (!guest) return 0;
    pthread_mutex_lock(&refs_lock);
    RhiAlias *a = alias_find(guest);
    RhiHandle handle = 0;
    if (!a) ++counters.stale;
    else if (slot_check(a->handle, kind)) handle = a->handle;
    pthread_mutex_unlock(&refs_lock);
    return handle;
}
RhiHandle rhi_refs_borrow(uint32_t guest, RhiRefKind kind)
{
    /* Producer allocates/retires; consumer only reclaims already unaliased
     * slots under refs_lock. A live slot cannot change during this borrow. */
    if (!guest) return 0;
    RhiHandle handle = alias_borrow(guest);
    if (handle) {
        RhiSlot *s = &slots[(uint32_t)handle];
        if (s->state == 1 && s->kind == kind && s->generation == (uint32_t)(handle >> 32)) return handle;
    }
    return rhi_refs_lookup(guest, kind);
}
void *rhi_refs_legacy(RhiHandle handle, RhiRefKind kind)
{
    if (!handle) return NULL;
    pthread_mutex_lock(&refs_lock);
    RhiSlot *s = slot_check(handle, kind);
    void *legacy = s ? s->legacy : NULL;
    pthread_mutex_unlock(&refs_lock);
    return legacy;
}
int rhi_refs_range(RhiHandle handle, RhiRefKind kind, uint32_t offset, uint32_t bytes)
{
    pthread_mutex_lock(&refs_lock);
    RhiSlot *s = slot_check(handle, kind);
    int valid = s && offset <= s->bytes && bytes <= s->bytes - offset;
    pthread_mutex_unlock(&refs_lock);
    return valid;
}
RhiHandle rhi_refs_retire(uint32_t guest, RhiRefKind kind)
{
    pthread_mutex_lock(&refs_lock);
    RhiAlias *a = alias_find(guest);
    RhiHandle handle = a ? a->handle : 0;
    RhiSlot *s = a ? slot_check(handle, kind) : NULL;
    if (!a) ++counters.stale;
    if (s) {
        /* Remove every registered interior alias before guest allocator reuse. */
        for (uint32_t i = 0; i < s->alias_count; ++i) {
            uint32_t key = s->aliases[i];
            RhiAlias *cached = &alias_cache[alias_index(key, RHI_ALIAS_CACHE_SIZE)];
            if (cached->guest == key) *cached = (RhiAlias){0};
            if (kind == RHI_REF_QUERY) rhi_query_cache_drop(key);
            for (unsigned j = 0; j < 16; ++j)
                if (stream_buffer_binding[j].guest == key) stream_buffer_binding[j] = (typeof(stream_buffer_binding[j])){0};
            if (buffer_binding.guest == key) {
                buffer_binding.guest = 0; buffer_binding.buffer = NULL;
            }
            RhiAlias *alias = alias_find(s->aliases[i]);
            alias->guest = UINT32_MAX; --alias_used; ++tombstones;
        }
        s->state = 2;
        if (s->buffer) --live_buffers;
        if (kind == RHI_REF_QUERY) --live_queries;
        --counters.live; ++counters.pending;
        for (unsigned i = 0; i < 16; ++i)
            if (rhi_producer.streams[i] == handle) rhi_producer.streams[i] = 0;
        if (rhi_producer.indices == handle) rhi_producer.indices = 0;
        if (rhi_producer.bss.handle == handle) rhi_producer.bss = (RhiBinding){0};
        if (s->kind == RHI_REF_BSS || s->kind >= RHI_REF_BLEND) {
            for (RhiContext *c = contexts; c; c = c->next) {
                if (s->kind >= RHI_REF_BLEND && s->kind <= RHI_REF_RASTER &&
                    c->states.render[s->kind - RHI_REF_BLEND].handle == handle)
                    c->states.render[s->kind - RHI_REF_BLEND] = (RhiBinding){0};
                if (s->kind == RHI_REF_SAMPLER) for (unsigned i = 0; i < 20; ++i)
                    if (c->states.sampler[i].handle == handle) c->states.sampler[i] = (RhiBinding){0};
                if (s->kind == RHI_REF_BSS && c->states.bss == s->ref) c->states.bss = 0;
            }
        }
    } else handle = 0;
    pthread_mutex_unlock(&refs_lock);
    return handle;
}
void rhi_refs_reclaim(RhiHandle handle)
{
    pthread_mutex_lock(&refs_lock);
    uint32_t i = (uint32_t)handle;
    if (!i || i > used || slots[i].state != 2 || slot_handle(i) != handle) ++counters.stale;
    else {
        RhiSlot *s = &slots[i];
        s->legacy = NULL;
        --counters.pending;
        /* Never wrap a generation and make an ancient handle valid again. */
        if (s->generation == UINT32_MAX) s->state = 3;
        else { ++s->generation; s->state = 0; s->next = free_slot; free_slot = i; }
    }
    pthread_mutex_unlock(&refs_lock);
}
void rhi_refs_counters(RhiRefCounters *out)
{
    pthread_mutex_lock(&refs_lock); *out = counters; pthread_mutex_unlock(&refs_lock);
}
void rhi_refs_bind_changed(RhiBinding *binding, uint32_t guest, RhiRefKind kind)
{
    binding->guest = guest;
    binding->handle = rhi_refs_borrow(guest, kind);
}
void *rhi_context_legacy(uint32_t rhi, uint32_t device, uint32_t legacy_guest, void *legacy)
{
    if (!legacy || device != legacy_guest) return NULL;
    if (last_context && last_context->guest == rhi && last_context->legacy == legacy && last_context->device == device)
        return last_context->legacy;
    pthread_mutex_lock(&refs_lock);
    RhiContext *c;
    for (c = contexts; c && !(c->guest == rhi || (!c->guest && c->legacy == legacy)); c = c->next) {}
    if (!c) { c = checked_calloc(1, sizeof *c); c->guest = rhi; c->next = contexts; contexts = c; }
    c->guest = rhi; c->device = device; c->legacy = legacy; last_context = c;
    rhi_context_binding = (RhiContextBinding){rhi, device, legacy};
    pthread_mutex_unlock(&refs_lock);
    return c->legacy;
}
static RhiContext *rhi_instance_find(uint32_t rhi)
{
    RhiContext *c;
    for (c = contexts; c; c = c->next)
        if (c->live_instance && c->guest == rhi) return c;
    return NULL;
}
static void rhi_instance_cache_store(RhiContext *c)
{
    if (c) rhi_instance_cache = (RhiInstanceCache){c->guest, c->generation, c};
}
RhiContext *rhi_context_lookup(uint32_t rhi)
{
    /* Same shape as the legacy hit: the serialized producer reads the cache
     * with no lock. A miss is cold and takes refs_lock to walk the list. */
    RhiContext *hit = rhi_instance_cache.ctx;
    if (rhi && hit && rhi_instance_cache.rhi == rhi && hit->live_instance &&
        hit->guest == rhi && hit->generation == rhi_instance_cache.generation) return hit;
    if (!rhi) return NULL;
    pthread_mutex_lock(&refs_lock);
    RhiContext *c = rhi_instance_find(rhi);
    rhi_instance_cache_store(c);
    pthread_mutex_unlock(&refs_lock);
    return c;
}
RhiContext *rhi_context_register(uint32_t rhi, void *legacy)
{
    if (!rhi || rhi == UINT32_MAX) return NULL;
    pthread_mutex_lock(&refs_lock);
    if (rhi_instance_find(rhi)) abort();
    RhiContext *c = checked_calloc(1, sizeof *c);
    c->guest = rhi;
    c->legacy = legacy;
    c->assoc_mode = -1;
    c->generation = ++rhi_instance_epoch;
    c->live_instance = 1;
    c->next = contexts;
    contexts = c;
    rhi_instance_cache_store(c);
    pthread_mutex_unlock(&refs_lock);
    return c;
}
void rhi_context_unregister(uint32_t rhi)
{
    pthread_mutex_lock(&refs_lock);
    RhiContext **at = &contexts;
    while (*at) {
        RhiContext *c = *at;
        if (!c->live_instance || c->guest != rhi) { at = &c->next; continue; }
        *at = c->next;
        c->live_instance = 0;
        c->generation = 0;
        if (last_context == c) last_context = NULL;
        if (rhi_instance_cache.ctx == c) rhi_instance_cache = (RhiInstanceCache){0};
        if (rhi_context_binding.legacy == c->legacy && rhi_context_binding.guest == rhi)
            rhi_context_binding = (RhiContextBinding){0};
        free(c);
        break;
    }
    pthread_mutex_unlock(&refs_lock);
}
void rhi_context_associate(uint32_t rhi, uint32_t com_guest, int mode)
{
    /* Mode 1 keeps today's rhi_context_legacy gate. Do not record com.guest. */
    if (mode == 1) return;
    if (mode != 0 && mode != 2) return;
    pthread_mutex_lock(&refs_lock);
    RhiContext *c = rhi_instance_find(rhi);
    if (c) {
        c->device = com_guest;
        c->assoc_mode = mode;
    }
    pthread_mutex_unlock(&refs_lock);
}
void *rhi_context_accept(uint32_t rhi, uint32_t device, uint32_t com_guest, void *legacy, int mode)
{
    if (mode == 1) return rhi_context_legacy(rhi, device, com_guest, legacy);
    RhiContext *c = rhi_context_lookup(rhi);
    if (!c || !legacy || c->legacy != legacy || c->assoc_mode != mode) return NULL;
    /* rhi_native.inc:79: MEM32(rhi+0xC) must be this device's com.guest. */
    if (device != com_guest || c->device != com_guest) return NULL;
    return c->legacy;
}
uint32_t rhi_context_epoch(const RhiContext *context)
{ return context ? context->generation : 0; }
uint32_t rhi_context_com_guest(const RhiContext *context)
{ return context ? context->device : 0; }
int rhi_context_assoc_mode(const RhiContext *context)
{ return context ? context->assoc_mode : -1; }
RhiConstants *rhi_context_constants(void *legacy, RhiConstantData *data)
{
    pthread_mutex_lock(&refs_lock);
    RhiContext *c;
    for (c = contexts; c && c->legacy != legacy; c = c->next) {}
    if (!c) { c = checked_calloc(1, sizeof *c); c->legacy = legacy; c->next = contexts; contexts = c; }
    c->constants.data = data;
    if (!c->constants.generation) c->constants.generation = c->constants.stage[0] = c->constants.stage[1] = 1;
    pthread_mutex_unlock(&refs_lock);
    return &c->constants;
}
RhiStateCache *rhi_context_states(void *legacy)
{
    /* Cold association only: the producer caches the returned pointer. Mirror
     * initialization may add a context from the render thread concurrently. */
    pthread_mutex_lock(&refs_lock);
    RhiContext *c;
    for (c = contexts; c && c->legacy != legacy; c = c->next) {}
    if (!c) { c = checked_calloc(1, sizeof *c); c->legacy = legacy; c->next = contexts; contexts = c; }
    pthread_mutex_unlock(&refs_lock);
    return &c->states;
}
void rhi_context_forget(void *legacy)
{
    pthread_mutex_lock(&refs_lock);
    if (rhi_context_binding.legacy == legacy) rhi_context_binding = (RhiContextBinding){0};
    RhiContext **at = &contexts;
    while (*at) {
        RhiContext *c = *at;
        if (c->legacy != legacy) { at = &c->next; continue; }
        *at = c->next;
        if (last_context == c) last_context = NULL;
        if (rhi_instance_cache.ctx == c) rhi_instance_cache = (RhiInstanceCache){0};
        free(c);
    }
    memset(&rhi_producer, 0, sizeof rhi_producer);
    pthread_mutex_unlock(&refs_lock);
    /* Device teardown. Live queries are released first; drop anything left so
     * a reused guest address cannot hit the previous device's payload. */
    rhi_query_cache_invalidate();
}
