/* RH11. Include normally for the adapter API, with RHI_SHADER_IMPLEMENTATION
 * in d3d9_shader.c for storage and ABI entry points. Backend payloads reuse the
 * existing program/archive machinery and compatible COM payload ownership. */
#ifndef UT3_RHI_SHADER_API
#define UT3_RHI_SHADER_API
#define RHI_SHADER_DECL_KIND ((RhiRefKind)5)
#define RHI_SHADER_VS_KIND ((RhiRefKind)6)
#define RHI_SHADER_PS_KIND ((RhiRefKind)7)
enum { RHI_SHADER_CREATES, RHI_SHADER_ARCHIVE_HITS, RHI_SHADER_ARCHIVE_MISSES,
       RHI_SHADER_BINDS, RHI_SHADER_COMPILES, RHI_SHADER_COMPARES,
       RHI_SHADER_MISMATCHES, RHI_SHADER_COUNTERS };
void rhi_shader_count(unsigned counter);
void rhi_shader_counters(uint64_t out[RHI_SHADER_COUNTERS]);
void rhi_shader_log(void);
/* Call after the other RHI registrations, before trace wraps the slots.
 * invalidate clears bound_decl/bound_vs/bound_ps after native publication. */
void rhi_shader_init(int *mode, void (*invalidate)(void), void (*legacy_bind)(void));
/* userdata/rhi-shader-token, read once from rhi_shader_init. Absent stays off. */
void rhi_shader_read_token_switch(void);
int rhi_shader_token_on(void);
/* Unregistered mode-1 BSS binds that used to enter sub_01597E70. */
uint64_t rhi_shader_miss_binds(void);
int rhi_shader_qa_enabled(void);
void rhi_shader_compare(int match);
int rhi_shader_reflection_equal(const MOJOSHADER_parseData *a, const MOJOSHADER_parseData *b);
/* Optional O(1) fast retain/release for shader-only native publication.
 * Generic D3D refs/getters use the same compatible COM header directly. */
int rhi_shader_payload_ref(void *payload, int delta);
/* Native shader-only identity lookup; generic D3D lookup stays void_com_host. */
void *rhi_shader_payload(uint32_t guest);
void *rhi_shader_decl_payload(uint32_t guest);
int rhi_shader_decl_known(uint32_t guest);
void rhi_shader_forget_device(d3d_device *device);
/* Mode 1 + rhi-shader-token. Intern a D3DVERTEXELEMENT9 array or an FVF code in
 * the native declaration cache. The returned guest is the token base (the
 * published ref is base+4). Malformed, unreadable, or >16-element input
 * increments decl_reject and returns 0; nothing is wrapped. */
uint32_t rhi_shader_decl_intern_elements(d3d_device *device, uint32_t elements);
uint32_t rhi_shader_decl_intern_fvf(d3d_device *device, uint32_t fvf);
uint64_t rhi_shader_decl_rejects(void);
uint64_t rhi_shader_decl_offthread(void);
#endif

#ifdef RHI_SHADER_IMPLEMENTATION
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
struct RhiShaderResource;
typedef struct RhiShaderAlias {
    uint32_t guest;
    struct RhiShaderResource *resource;
    struct RhiShaderAlias *next;
} RhiShaderAlias;
typedef struct RhiShaderResource {
    union { d3d_shader *shader; d3d_decl *decl; void_com_object *object; } payload;
    RhiHandle handle;
    RhiRefKind kind;
    uint32_t guest;
    uint32_t strides[16];
    struct RhiShaderResource *children[3], *next_decl, *next_cache, *next_bss;
    void *child_payload[3];
    uint32_t child_guest[3];
    d3d_device *device;
    RhiShaderAlias aliases[2];
} RhiShaderResource;
/* Producer-only typed identity index, not a bytecode/program cache. Entries
 * are embedded in the resource and removed before guest address reuse.
 * The alias table, declaration cache, and refcounts are unsynchronized.
 * Declaration create/release must stay on the game thread; the final free
 * stays on the render queue (d3d_rt_call). The first declaration create
 * records that thread. A later create or release on a different thread
 * increments decl_offthread and does not abort. */
static RhiShaderAlias *rhi_shader_aliases[1024];
static _Atomic uint64_t rhi_shader_counts[RHI_SHADER_COUNTERS];
static RhiShaderResource *rhi_shader_decls, *rhi_shader_last_bss, *rhi_shader_bss_cache;
static RhiShaderResource *rhi_shader_decl_cache[256];
static d3d_device *rhi_shader_cached_device;
static RhiStateCache *rhi_shader_cached_states;
static int *rhi_shader_mode;
static void (*rhi_shader_invalidate)(void);
static void (*rhi_shader_legacy_bind)(void);
static int rhi_shader_token, rhi_shader_token_ready;
static _Atomic uint64_t rhi_shader_misses;
extern int rhi_trace_enabled;

void rhi_shader_read_token_switch(void)
{
    if (rhi_shader_token_ready) return;
    rhi_shader_token_ready = 1;
    const char *dir = void_data_dir();
    char path[1100];
    if (!dir || snprintf(path, sizeof path, "%s/rhi-shader-token", dir) >= (int)sizeof path) return;
    FILE *file = fopen(path, "rb");
    int value = file ? fgetc(file) : EOF;
    if (file) fclose(file);
    /* Only the digit 1 enables tokens. Absent, empty, 0 and 2 stay on today's path. */
    rhi_shader_token = value == '1';
}
int rhi_shader_token_on(void) { return rhi_shader_token; }
uint64_t rhi_shader_miss_binds(void)
{ return atomic_load_explicit(&rhi_shader_misses, memory_order_relaxed); }

void rhi_shader_count(unsigned counter)
{
    if (__builtin_expect(rhi_trace_enabled, 0) && counter < RHI_SHADER_COUNTERS)
        atomic_fetch_add_explicit(&rhi_shader_counts[counter], 1, memory_order_relaxed);
}
void rhi_shader_counters(uint64_t out[RHI_SHADER_COUNTERS])
{
    for (unsigned i = 0; i < RHI_SHADER_COUNTERS; ++i)
        out[i] = atomic_load_explicit(&rhi_shader_counts[i], memory_order_relaxed);
}
void rhi_shader_log(void)
{
    if (!rhi_trace_enabled) return;
    uint64_t c[RHI_SHADER_COUNTERS];
    rhi_shader_counters(c);
    void_log("[rhi-shader] creates=%llu archive-hits=%llu archive-misses=%llu BSS-binds=%llu compiles=%llu compares=%llu mismatches=%llu (cumulative; compiles=driver shader/module attempts)",
        (unsigned long long)c[0], (unsigned long long)c[1], (unsigned long long)c[2],
        (unsigned long long)c[3], (unsigned long long)c[4], (unsigned long long)c[5], (unsigned long long)c[6]);
}
void rhi_shader_compare(int match)
{
    rhi_shader_count(RHI_SHADER_COMPARES);
    if (!match) {
        uint64_t n = atomic_fetch_add_explicit(&rhi_shader_counts[RHI_SHADER_MISMATCHES], 1, memory_order_relaxed);
        if (n < 8) void_log("[rhi-shader] compare mismatch");
    }
}
static void rhi_shader_dispose(RhiShaderResource *r, int free_guest);
static void rhi_shader_marker(void_com_object *object)
{ rhi_shader_dispose(((RhiShaderResource **)object)[-1], 0); }
static uint32_t shader_native_wrap(void_com_object *object, RhiRefKind kind);
int rhi_shader_qa_enabled(void) { return rhi_shader_mode && *rhi_shader_mode == 2; }
static unsigned rhi_shader_alias_slot(uint32_t guest)
{ return ((guest >> 2) * 2654435761u) >> 22; }
static RhiShaderResource *rhi_shader_lookup(uint32_t guest)
{
    for (RhiShaderAlias *a = rhi_shader_aliases[rhi_shader_alias_slot(guest)]; guest && a; a = a->next)
        if (a->guest == guest) return a->resource;
    return NULL;
}
static RhiShaderResource *rhi_shader_find(uint32_t guest, RhiRefKind kind)
{
    RhiShaderResource *r = rhi_shader_lookup(guest);
    return r && r->kind == kind ? r : NULL;
}
void *rhi_shader_payload(uint32_t guest)
{
    RhiShaderResource *r = rhi_shader_lookup(guest);
    return r && r->kind != RHI_REF_BSS ? r->payload.object : NULL;
}
void *rhi_shader_decl_payload(uint32_t guest)
{
    RhiShaderResource *r = rhi_shader_find(guest, RHI_SHADER_DECL_KIND);
    return r ? r->payload.decl : NULL;
}
int rhi_shader_decl_known(uint32_t guest)
{ return rhi_shader_find(guest, RHI_SHADER_DECL_KIND) != NULL; }
static void rhi_shader_run_free(void *args)
{
    RhiShaderResource *r = *(RhiShaderResource **)args;
    rhi_refs_reclaim(r->handle);
    if (r->kind == RHI_SHADER_VS_KIND || r->kind == RHI_SHADER_PS_KIND) {
        d3d_shader *s = r->payload.shader;
        /* This is already ordered behind all records borrowing the payload. */
        shader_payload_destroy(s);
    }
    free(r);
}
static uint32_t rhi_shader_ref(RhiShaderResource *r, int delta);
static void rhi_shader_dispose(RhiShaderResource *r, int free_guest)
{
    if (rhi_shader_last_bss == r) rhi_shader_last_bss = NULL;
    if (r->kind == RHI_REF_BSS) {
        RhiShaderResource **link = &rhi_shader_bss_cache;
        while (*link && *link != r) link = &(*link)->next_bss;
        if (*link) *link = r->next_bss;
    }
    for (unsigned i = 0; i < 2; ++i) {
        RhiShaderAlias *a = &r->aliases[i];
        RhiShaderAlias **link = &rhi_shader_aliases[rhi_shader_alias_slot(a->guest)];
        while (*link && *link != a) link = &(*link)->next;
        if (*link) *link = a->next;
    }
    rhi_refs_retire(r->guest, r->kind);
    if (free_guest) void_gfree(r->guest);
    for (unsigned i = 0; i < 3; ++i) {
        if (r->children[i]) rhi_shader_ref(r->children[i], -1);
        else if (r->child_payload[i]) void_com_release(r->child_payload[i]);
    }
    d3d_rt_call(rhi_shader_run_free, &r, sizeof r);
}
#include <pthread.h>
/* Host fixtures that do not link threads.c keep this weak definition.
 * A strong void_thread_id from threads.c wins in the production link. */
__attribute__((weak)) uint32_t void_thread_id(void)
{
    return (uint32_t)(uintptr_t)pthread_self();
}
static uint64_t rhi_shader_decl_thread;
static int rhi_shader_decl_thread_set;
static _Atomic uint64_t rhi_shader_decl_reject_count;
static _Atomic uint64_t rhi_shader_decl_offthread_count;
static void rhi_shader_decl_thread_note(void)
{
    uint64_t id = (uint64_t)void_thread_id();
    if (!rhi_shader_decl_thread_set) {
        rhi_shader_decl_thread = id;
        rhi_shader_decl_thread_set = 1;
        return;
    }
    if (id != rhi_shader_decl_thread)
        atomic_fetch_add_explicit(&rhi_shader_decl_offthread_count, 1, memory_order_relaxed);
}
static void rhi_shader_note_decl_reject(void)
{
    atomic_fetch_add_explicit(&rhi_shader_decl_reject_count, 1, memory_order_relaxed);
}
uint64_t rhi_shader_decl_rejects(void)
{ return atomic_load_explicit(&rhi_shader_decl_reject_count, memory_order_relaxed); }
uint64_t rhi_shader_decl_offthread(void)
{ return atomic_load_explicit(&rhi_shader_decl_offthread_count, memory_order_relaxed); }
static uint32_t rhi_shader_ref(RhiShaderResource *r, int delta)
{
    uint32_t count;
    if (r->kind == RHI_SHADER_DECL_KIND && delta < 0) rhi_shader_decl_thread_note();
    if (r->kind == RHI_REF_BSS) {
        count = MEM32(r->guest + 4) + (uint32_t)delta;
        MEM32(r->guest + 4) = count;
    } else {
        /* Tokens and COM wraps share this path. guest+4 is the object-table index
         * (void_com_wrap, com.c), so the count lives only in object->refs.
         * Final release is void_com_release: it clears that slot and frees the guest. */
        if (delta < 0 && r->payload.object->refs == 1)
            return void_com_release(r->payload.object);
        r->payload.object->refs += delta;
        count = (uint32_t)r->payload.object->refs;
    }
    if (!count) rhi_shader_dispose(r, 1);
    return count;
}
int rhi_shader_payload_ref(void *payload, int delta)
{
    void_com_object *o = payload;
    if (!o || o->destroy != rhi_shader_marker) return 0;
    rhi_shader_ref(((RhiShaderResource **)payload)[-1], delta);
    return 1;
}
/* 16-byte guest header from void_com_wrap: a real object-table index at guest+4
 * (com.c), host pointer at guest+8. No vtable. The count stays in object->refs.
 * The published RHI ref is the address guest+4 (lea eax,[ecx+4] in the creators). */
static void rhi_shader_token_slot(void) {}
static uint32_t rhi_shader_token_guest(void_com_object *object)
{
    static const void_fn methods[] = { rhi_shader_token_slot };
    static void_com_class cls = { "rhi-shader-token", 1, methods, 0 };
    uint32_t guest = void_com_wrap(object, &cls, 0);
    object->cls = NULL;
    MEM32(guest) = 0;
    return guest;
}
static RhiShaderResource *rhi_shader_register(RhiShaderResource *r, d3d_device *device, RhiRefKind kind)
{
    int token = rhi_shader_token && (kind == RHI_SHADER_DECL_KIND || kind == RHI_SHADER_VS_KIND || kind == RHI_SHADER_PS_KIND);
    r->guest = kind == RHI_REF_BSS ? void_galloc(20) :
        token ? rhi_shader_token_guest(r->payload.object) : shader_native_wrap(r->payload.object, kind);
    if (!r->guest) void_fatal("Native shader resource exhausted guest memory");
    r->kind = kind;
    r->device = device;
    if (kind == RHI_REF_BSS) memset(GPTR(r->guest), 0, 20);
    r->payload.object->guest = r->guest;
    r->payload.object->refs = 1;
    r->payload.object->destroy = rhi_shader_marker;
    r->handle = rhi_refs_create(kind, r->guest, r->guest + (kind == RHI_REF_BSS ? 8 : 4), r,
                               kind == RHI_REF_BSS ? 20 : 8);
    for (unsigned i = 0; i < 2; ++i) {
        uint32_t guest = r->guest + (i ? kind == RHI_REF_BSS ? 8 : 4 : 0);
        unsigned slot = rhi_shader_alias_slot(guest);
        r->aliases[i] = (RhiShaderAlias){guest, r, rhi_shader_aliases[slot]};
        rhi_shader_aliases[slot] = &r->aliases[i];
    }
    rhi_shader_count(RHI_SHADER_CREATES);
    return r;
}
static RhiShaderResource *rhi_shader_allocate(RhiRefKind kind)
{
    /* One allocation with the exact backend type. A shader must not pay for
     * the 64-element declaration array. The owner word enables O(1) retains
     * from old state-block/backend APIs without an identity-table lookup. */
    size_t bytes = kind == RHI_SHADER_DECL_KIND ? sizeof(d3d_decl) :
        kind == RHI_REF_BSS ? sizeof(void_com_object) : sizeof(d3d_shader);
    RhiShaderResource *r = calloc(1, sizeof *r + sizeof(r) + bytes);
    if (!r) void_fatal("Native shader resource exhausted host memory");
    r->payload.object = (void *)((uint8_t *)r + sizeof *r + sizeof(r));
    ((RhiShaderResource **)r->payload.object)[-1] = r;
    return r;
}
static RhiShaderResource *rhi_shader_new(d3d_device *device, RhiRefKind kind)
{
    return rhi_shader_register(rhi_shader_allocate(kind), device, kind);
}
static int rhi_shader_element_key(const d3d_vertex_element *e)
{ return (int)e->stream * 65535 + e->offset; }
static void rhi_shader_sort_decl(d3d_vertex_element *elements, int first, int last)
{
    /* Match 01591F30's middle-pivot partition and small-range selection sort,
     * including its swaps of equal stream/offset keys. qsort/stable sort have
     * different observable order for declarations with overlapping elements. */
    if (last - first + 1 > 8) {
        int middle = first + (last - first + 1) / 2;
        d3d_vertex_element tmp = elements[first];
        elements[first] = elements[middle]; elements[middle] = tmp;
        int left = first, right = last + 1, pivot = rhi_shader_element_key(&elements[first]);
        for (;;) {
            do { ++left; } while (left <= last && rhi_shader_element_key(&elements[left]) <= pivot);
            do { --right; } while (right > first && rhi_shader_element_key(&elements[right]) >= pivot);
            if (left > right) break;
            tmp = elements[left]; elements[left] = elements[right]; elements[right] = tmp;
        }
        tmp = elements[first]; elements[first] = elements[right]; elements[right] = tmp;
        rhi_shader_sort_decl(elements, first, right - 1);
        rhi_shader_sort_decl(elements, left, last);
    } else for (int end = last; end > first; --end) {
        int largest = first;
        for (int i = first + 1; i <= end; ++i)
            if (rhi_shader_element_key(&elements[i]) > rhi_shader_element_key(&elements[largest])) largest = i;
        d3d_vertex_element tmp = elements[largest]; elements[largest] = elements[end]; elements[end] = tmp;
    }
}
/* Pure decode of 01592190/01591F30. UE's inline array has 16-byte entries,
 * byte stream/offset/type/usage/index, count at +100. Instancing is stream
 * frequency state, not part of this declaration; creation must leave it alone. */
static int rhi_shader_decode_decl(uint32_t input, d3d_decl *out, uint32_t strides[16])
{
    static const uint8_t types[] = {0,1,2,3,5,5,8,4,6,9,15};
    /* PE jump table 01592388, all eight targets checked against 01592190. */
    static const uint8_t usages[] = {0,5,1,2,3,6,7,10};
    static const uint8_t sizes[] = {4,8,12,16,4,4,4,8,4,4,8,4,8,4,4,4,8};
    memset(out, 0, sizeof *out);
    memset(strides, 0, 16 * sizeof *strides);
    if (!input || !void_vm_readable(input, 0x104)) return 0;
    uint32_t count = MEM32(input + 0x100);
    if (count > 16) return 0;
    for (unsigned i = 0; i < count; ++i) {
        uint32_t p = input + 16 * i;
        unsigned type = MEM8(p + 2), usage = MEM8(p + 3);
        if (!type || type > sizeof types || usage >= sizeof usages || MEM8(p) >= 16) return 0;
        d3d_vertex_element e = {MEM8(p), MEM8(p + 1), types[type - 1], 0, usages[usage], MEM8(p + 4)};
        out->elements[i] = e;
        uint32_t end = e.offset + sizes[e.type];
        if (strides[e.stream] < end) strides[e.stream] = end;
    }
    rhi_shader_sort_decl(out->elements, 0, (int)count - 1);
    out->count = (int)count;
    return 1;
}
static int rhi_shader_decl_equal(const d3d_decl *a, const uint32_t strides[16], const d3d_decl *b)
{
    if (!b || a->count != b->count || memcmp(a->elements, b->elements, (size_t)a->count * sizeof *a->elements)) return 0;
    static const uint8_t sizes[] = {4,8,12,16,4,4,4,8,4,4,8,4,8,4,4,4,8};
    uint32_t other[16] = {0};
    for (int i = 0; i < b->count; ++i) {
        const d3d_vertex_element *e = &b->elements[i];
        if (e->stream >= 16 || e->type >= sizeof sizes) return 0;
        uint32_t end = e->offset + sizes[e->type];
        if (other[e->stream] < end) other[e->stream] = end;
    }
    return !memcmp(strides, other, sizeof other);
}
static unsigned rhi_shader_decl_slot(d3d_device *d, const d3d_decl *decl)
{
    uint32_t h = 2166136261u ^ (uint32_t)((uintptr_t)d >> 4) ^ (uint32_t)decl->count;
    const uint8_t *bytes = (const uint8_t *)decl->elements;
    for (size_t i = 0; i < (size_t)decl->count * sizeof *decl->elements; ++i) h = (h ^ bytes[i]) * 16777619u;
    return h & 255u;
}
static RhiShaderResource *rhi_shader_decl_create(d3d_device *d, const d3d_decl *decl, const uint32_t strides[16])
{
    rhi_shader_decl_thread_note();
    unsigned slot = rhi_shader_decl_slot(d, decl);
    for (RhiShaderResource *r = rhi_shader_decl_cache[slot]; r; r = r->next_cache)
        if (r->device == d && rhi_shader_decl_equal(decl, strides, r->payload.decl)) {
            rhi_shader_ref(r, 1); return r;
        }
    RhiShaderResource *r = rhi_shader_new(d, RHI_SHADER_DECL_KIND);
    r->payload.decl->dev = d;
    r->payload.decl->count = decl->count;
    memcpy(r->payload.decl->elements, decl->elements, sizeof decl->elements);
    memcpy(r->strides, strides, sizeof r->strides);
    /* Match the original declaration cache's strong reference. */
    rhi_shader_ref(r, 1);
    r->next_cache = rhi_shader_decl_cache[slot]; rhi_shader_decl_cache[slot] = r;
    r->next_decl = rhi_shader_decls; rhi_shader_decls = r;
    return r;
}
void rhi_shader_forget_device(d3d_device *d)
{
    if (rhi_shader_cached_device == d) {
        rhi_shader_cached_device = NULL;
        rhi_shader_cached_states = NULL;
    }
    RhiShaderResource **link = &rhi_shader_decls;
    while (*link) {
        RhiShaderResource *r = *link;
        if (r->device == d) {
            *link = r->next_decl;
            RhiShaderResource **cache = &rhi_shader_decl_cache[rhi_shader_decl_slot(d, r->payload.decl)];
            while (*cache && *cache != r) cache = &(*cache)->next_cache;
            if (*cache) *cache = r->next_cache;
            rhi_shader_ref(r, -1);
        }
        else link = &r->next_decl;
    }
    rhi_shader_last_bss = NULL;
}
static int rhi_shader_name_equal(const char *a, const char *b)
{ return a == b || (a && b && !strcmp(a, b)); }
int rhi_shader_reflection_equal(const MOJOSHADER_parseData *a, const MOJOSHADER_parseData *b)
{
    if (!a || !b) return a == b;
    if (a->error_count || b->error_count || a->shader_type != b->shader_type || a->uniform_count != b->uniform_count ||
        a->constant_count != b->constant_count || a->sampler_count != b->sampler_count ||
        a->attribute_count != b->attribute_count) return 0;
    for (int i = 0; i < a->uniform_count; ++i) {
        const MOJOSHADER_uniform *x = &a->uniforms[i], *y = &b->uniforms[i];
        if (x->type != y->type || x->index != y->index || x->array_count != y->array_count ||
            x->constant != y->constant || !rhi_shader_name_equal(x->name, y->name)) return 0;
    }
    for (int i = 0; i < a->constant_count; ++i) {
        const MOJOSHADER_constant *x = &a->constants[i], *y = &b->constants[i];
        size_t bytes = x->type == MOJOSHADER_UNIFORM_BOOL ? sizeof x->value.b : sizeof x->value;
        if (x->type != y->type || x->index != y->index || memcmp(&x->value, &y->value, bytes)) return 0;
    }
    for (int i = 0; i < a->sampler_count; ++i)
        if (a->samplers[i].type != b->samplers[i].type || a->samplers[i].index != b->samplers[i].index ||
            a->samplers[i].texbem != b->samplers[i].texbem ||
            !rhi_shader_name_equal(a->samplers[i].name, b->samplers[i].name)) return 0;
    for (int i = 0; i < a->attribute_count; ++i)
        if (a->attributes[i].usage != b->attributes[i].usage || a->attributes[i].index != b->attributes[i].index ||
            !rhi_shader_name_equal(a->attributes[i].name, b->attributes[i].name)) return 0;
    return 1;
}
static const MOJOSHADER_parseData *rhi_shader_reflect(const d3d_shader *s)
{
    const MOJOSHADER_parseData *p = archive_shader_probe(s);
    if (p) return p;
    const uint8_t *code = s->parse_code ? s->parse_code : s->bytecode;
    uint32_t size = s->parse_code ? s->parse_size : s->size;
    p = MOJOSHADER_parse(MOJOSHADER_PROFILE_GLSLES3, "main", code, size, NULL, 0, NULL, 0, NULL, NULL, NULL);
    if (p && p->error_count && strstr(p->errors[0].error, "without a CTAB")) {
        MOJOSHADER_freeParseData(p);
        uint32_t patched_size;
        uint8_t *patched = d3d_shader_synthetic_ctab(code, size, s->pixel, &patched_size);
        p = MOJOSHADER_parse(MOJOSHADER_PROFILE_GLSLES3, "main", patched, patched_size, NULL, 0, NULL, 0, NULL, NULL, NULL);
        free(patched);
    }
    return p;
}
static void rhi_shader_free_reflection(const MOJOSHADER_parseData *p)
{
    if (p && p->profile == archive_profile) archive_metadata_free(p);
    else if (p) MOJOSHADER_freeParseData(p);
}
static int rhi_shader_payload_equal(uint32_t code, int pixel, const d3d_shader *legacy)
{
    uint32_t size = d3d_shader_bytecode_size(code);
    if (!legacy || legacy->pixel != pixel || legacy->size != size ||
        shader_code_hash(GPTR(code), size) != shader_code_hash(legacy->bytecode, legacy->size)) return 0;
    /* QA candidate uses the same reader/translator but never prelinks or
     * compiles a duplicate program. Vulkan metadata is read from the archive
     * here; its actual SPIR-V reflection is checked again by vk_load_source. */
    d3d_shader candidate = {.pixel = pixel, .bytecode = GPTR(code), .size = size};
    const MOJOSHADER_parseData *expected = rhi_shader_reflect(&candidate);
    const MOJOSHADER_parseData *actual = legacy->parse;
    if (!actual) actual = rhi_shader_reflect(legacy);
    int match = rhi_shader_reflection_equal(expected, actual);
    if (actual != legacy->parse) rhi_shader_free_reflection(actual);
    rhi_shader_free_reflection(expected);
    return match;
}
static RhiShaderResource *rhi_shader_create(d3d_device *d, int pixel, uint32_t code)
{
    RhiShaderResource *r = rhi_shader_allocate(pixel ? RHI_SHADER_PS_KIND : RHI_SHADER_VS_KIND);
    if (!shader_payload_create(d, pixel, code, 0, r->payload.shader)) { free(r); return NULL; }
    rhi_shader_register(r, d, pixel ? RHI_SHADER_PS_KIND : RHI_SHADER_VS_KIND);
    /* Prelink only the final address, after payload initialization and native
     * identity publication. No temporary shader allocation/copy or COM wrap. */
    d3d_shader *stable = r->payload.shader;
    d3d_rt_call(run_shader_created, &stable, sizeof stable);
    return r;
}
static RhiShaderResource *rhi_shader_bss_create(d3d_device *d, const uint32_t refs[3], int intern)
{
    static const RhiRefKind kinds[] = {RHI_SHADER_DECL_KIND, RHI_SHADER_VS_KIND, RHI_SHADER_PS_KIND};
    if (intern) for (RhiShaderResource *cached = rhi_shader_bss_cache; cached; cached = cached->next_bss) {
        int equal = 1;
        for (unsigned i = 0; i < 3; ++i)
            if (cached->child_guest[i] != (refs[i] ? refs[i] - 4 : 0)) { equal = 0; break; }
        if (equal) { ++MEM32(cached->guest + 4); return cached; }
    }
    RhiShaderResource *r = rhi_shader_new(d, RHI_REF_BSS);
    MEM32(r->guest) = 0x01BAA564u; /* original inlined W8 deleting-destructor route */
    MEM32(r->guest + 4) = 1;
    for (unsigned i = 0; i < 3; ++i) {
        r->child_guest[i] = refs[i] ? refs[i] - 4 : 0;
        MEM32(r->guest + 8 + 4 * i) = r->child_guest[i];
        if (!refs[i]) continue;
        r->children[i] = rhi_shader_find(refs[i], kinds[i]);
        if (r->children[i]) {
            rhi_shader_ref(r->children[i], 1);
            r->child_payload[i] = r->children[i]->payload.object;
        } else {
            if (rhi_shader_lookup(refs[i])) void_fatal("Native BSS child has the wrong resource kind");
            r->child_payload[i] = void_com_host(refs[i] - 4);
            void_com_addref(r->child_payload[i]);
        }
    }
    if (intern) { r->next_bss = rhi_shader_bss_cache; rhi_shader_bss_cache = r; }
    return r;
}
static int rhi_shader_bss_equal(uint32_t ref, const uint32_t refs[3])
{
    if (!ref) return 0;
    for (unsigned i = 0; i < 3; ++i)
        if (MEM32(ref + 4 * i) != (refs[i] ? refs[i] - 4 : 0)) return 0;
    return 1;
}
extern void sub_01592600(void), sub_015928F0(void), sub_015929C0(void), sub_01592A90(void), sub_01592BA0(void);
extern void sub_01597E70(void), sub_00C6BBB0(void), sub_01281FB0(void), sub_00C645D0(void);
static int rhi_shader_current_mode(void) { return rhi_shader_mode ? *rhi_shader_mode : 0; }
/* rhi_context.c RhiContext on LP64: guest, device, generation, live_instance, assoc_mode, pad, legacy.
 * port-SL2 publishes no legacy accessor. Offset 24 is that pointer. */
static void *rhi_shader_context_legacy(const RhiContext *context)
{
    void *legacy = NULL;
    if (context) memcpy(&legacy, (const char *)context + 24, sizeof legacy);
    return legacy;
}
static d3d_device *rhi_shader_device(uint32_t rhi)
{
    d3d_device *d = g_d3d_device;
    /* Switch absent: the port14 one-compare gate on every hooked entry. No lookup and no lock. */
    if (!rhi_shader_token)
        return d && MEM32(rhi + 12) == d->com.guest ? d : NULL;
    if (!d || !rhi) return NULL;
    int mode = rhi_shader_current_mode();
    uint32_t device = MEM32(rhi + 12);
    if (mode == 1) {
        /* Registered instance: lookup and legacy==d, including com.guest 0. Unregistered keeps the COM gate
         * so this slice still runs before slice 5 calls rhi_context_register. */
        RhiContext *c = rhi_context_lookup(rhi);
        if (c) return rhi_shader_context_legacy(c) == (void *)d ? d : NULL;
        return device == d->com.guest ? d : NULL;
    }
    if (mode == 0 || mode == 2) {
        if (rhi_context_accept(rhi, device, d->com.guest, d, mode) == (void *)d) return d;
        if (rhi_context_lookup(rhi)) return NULL;
        return device == d->com.guest ? d : NULL;
    }
    return device == d->com.guest ? d : NULL;
}
/* Host pointer stored at interface+8. Tokens and COM wraps share that slot, so the default PS
 * does not call void_com_host while the switch is on. */
static void *rhi_shader_embedded_host(uint32_t interface_guest)
{
    if (!interface_guest || !void_vm_readable(interface_guest, 16)) return NULL;
    void *object = NULL;
    memcpy(&object, GPTR(interface_guest + 8), sizeof object);
    if (!object || ((void_com_object *)object)->guest != interface_guest) return NULL;
    return object;
}
static void *rhi_shader_interface_payload(uint32_t interface_guest)
{
    if (!interface_guest) return NULL;
    void *native = rhi_shader_payload(interface_guest);
    if (native) return native;
    if (rhi_shader_token) return rhi_shader_embedded_host(interface_guest);
    return void_com_host(interface_guest);
}
static void rhi_shader_return(uint32_t sp, unsigned bytes, uint32_t result)
{ g_eax = result; g_esp = sp + bytes + 4; }
static const uint8_t rhi_shader_type_sizes[] = {4,8,12,16,4,4,4,8,4,4,8,4,8,4,4,4,8};
static int rhi_shader_fill_strides(const d3d_decl *decl, uint32_t strides[16])
{
    memset(strides, 0, 16 * sizeof *strides);
    for (int i = 0; i < decl->count; ++i) {
        const d3d_vertex_element *e = &decl->elements[i];
        if (e->stream >= 16 || e->type >= sizeof rhi_shader_type_sizes) return 0;
        uint32_t end = (uint32_t)e->offset + rhi_shader_type_sizes[e->type];
        if (strides[e->stream] < end) strides[e->stream] = end;
    }
    return 1;
}
/* D3DVERTEXELEMENT9, 8 bytes, terminator stream 0xFF. More than 16 elements,
 * an unreadable word, or a type/method/usage/stream outside the D3D9 enums
 * is a native reject. */
static int rhi_shader_parse_d3d_elements(uint32_t elements, d3d_decl *out)
{
    memset(out, 0, sizeof *out);
    if (!elements) return 0;
    for (unsigned n = 0; n <= 16; ++n) {
        uint32_t e = elements + n * 8u;
        if (!void_vm_readable(e, 8)) return 0;
        uint16_t stream = MEM16(e);
        if (stream == 0xFF) return 1;
        if (n == 16) return 0;
        uint8_t type = MEM8(e + 4), method = MEM8(e + 5), usage = MEM8(e + 6);
        if (stream >= 16 || type > 16 || method > 6 || usage > 13) return 0;
        out->elements[out->count++] = (d3d_vertex_element){stream, MEM16(e + 2), type, method, usage, MEM8(e + 7)};
    }
    return 0;
}
static int rhi_shader_push_element(d3d_decl *d, uint16_t stream, uint16_t offset, uint8_t type, uint8_t usage, uint8_t index)
{
    if (d->count >= 16) return 0;
    d->elements[d->count++] = (d3d_vertex_element){stream, offset, type, 0, usage, index};
    return 1;
}
/* Same FVF expansion as d3d_decl_create, without a COM wrap. */
static int rhi_shader_fill_fvf(uint32_t fvf, d3d_decl *d)
{
    memset(d, 0, sizeof *d);
    d->fvf = fvf;
    uint16_t off = 0;
    uint32_t pos = fvf & 0x400E;
    if (pos == 0x002) {
        if (!rhi_shader_push_element(d, 0, off, 2, 0, 0)) return 0;
        off = (uint16_t)(off + 12);
    } else if (pos == 0x004) {
        if (!rhi_shader_push_element(d, 0, off, 3, 9, 0)) return 0;
        off = (uint16_t)(off + 16);
    } else if (pos == 0x4002) {
        if (!rhi_shader_push_element(d, 0, off, 3, 0, 0)) return 0;
        off = (uint16_t)(off + 16);
    } else if (pos >= 0x006 && pos <= 0x00E) {
        int betas = (int)((pos - 0x004) / 2);
        if (!rhi_shader_push_element(d, 0, off, 2, 0, 0)) return 0;
        off = (uint16_t)(off + 12);
        int indexed = (fvf & 0x1000u) || (fvf & 0x8000u);
        int weights = betas - (indexed ? 1 : 0);
        if (weights > 0) {
            if (!rhi_shader_push_element(d, 0, off, (uint8_t)(weights - 1), 1, 0)) return 0;
            off = (uint16_t)(off + 4 * weights);
        }
        if (indexed) {
            if (!rhi_shader_push_element(d, 0, off, (fvf & 0x8000u) ? 4 : 5, 2, 0)) return 0;
            off = (uint16_t)(off + 4);
        }
    }
    if (fvf & 0x010) {
        if (!rhi_shader_push_element(d, 0, off, 2, 3, 0)) return 0;
        off = (uint16_t)(off + 12);
    }
    if (fvf & 0x020) {
        if (!rhi_shader_push_element(d, 0, off, 0, 4, 0)) return 0;
        off = (uint16_t)(off + 4);
    }
    if (fvf & 0x040) {
        if (!rhi_shader_push_element(d, 0, off, 4, 10, 0)) return 0;
        off = (uint16_t)(off + 4);
    }
    if (fvf & 0x080) {
        if (!rhi_shader_push_element(d, 0, off, 4, 10, 1)) return 0;
        off = (uint16_t)(off + 4);
    }
    uint32_t texcount = (fvf >> 8) & 15;
    for (uint32_t i = 0; i < texcount; ++i) {
        uint32_t fmt = (fvf >> (16 + 2 * i)) & 3;
        static const uint8_t types[4] = {1, 2, 3, 0};
        static const uint8_t sizes[4] = {8, 12, 16, 4};
        if (!rhi_shader_push_element(d, 0, off, types[fmt], 5, (uint8_t)i)) return 0;
        off = (uint16_t)(off + sizes[fmt]);
    }
    return d->count <= 16;
}
static uint32_t rhi_shader_decl_publish(d3d_device *d, const d3d_decl *decl)
{
    uint32_t strides[16];
    if (!d || !rhi_shader_fill_strides(decl, strides)) { rhi_shader_note_decl_reject(); return 0; }
    RhiShaderResource *r = rhi_shader_decl_create(d, decl, strides);
    return r ? r->guest : 0;
}
uint32_t rhi_shader_decl_intern_elements(d3d_device *d, uint32_t elements)
{
    d3d_decl decl;
    if (!rhi_shader_parse_d3d_elements(elements, &decl)) { rhi_shader_note_decl_reject(); return 0; }
    return rhi_shader_decl_publish(d, &decl);
}
uint32_t rhi_shader_decl_intern_fvf(d3d_device *d, uint32_t fvf)
{
    d3d_decl decl;
    if (!rhi_shader_fill_fvf(fvf, &decl)) { rhi_shader_note_decl_reject(); return 0; }
    return rhi_shader_decl_publish(d, &decl);
}
extern int rhi_boot_native_enabled(void);
static void rhi_shader_decl_entry(void)
{
    uint32_t sp = g_esp, out = ARG(0), input = ARG(1), strides[16];
    d3d_decl decl;
    d3d_device *d = rhi_shader_device(g_ecx);
    int mode = rhi_shader_current_mode();
    int decoded = mode && d && rhi_shader_decode_decl(input, &decl, strides);
    /* Token mode must not fall through to the lifted creator: a bad decode
     * used to wrap one IDirect3DVertexDeclaration9 per call. */
    if (mode == 1 && rhi_shader_token && d && !decoded) {
        rhi_shader_note_decl_reject();
        MEM32(out) = 0;
        rhi_shader_return(sp, 8, out);
        return;
    }
    if (mode != 1 || !decoded) {
        if (rhi_boot_native_enabled())
            void_fatal("[rhi-boot] CreateVertexDeclaration cannot use legacy device: rhi=%08X out=%08X input=%08X mode=%d bound=%u decoded=%u",
                g_ecx, out, input, mode, !!d, !!decoded);
        sub_01592600();
        if (mode == 2 && decoded) rhi_shader_compare(rhi_shader_decl_equal(&decl, strides,
            MEM32(out) ? void_com_host(MEM32(out) - 4) : NULL));
        return;
    }
    RhiShaderResource *r = rhi_shader_decl_create(d, &decl, strides);
    MEM32(out) = r->guest + 4;
    rhi_shader_return(sp, 8, out);
}
static void rhi_shader_stage_entry(int pixel, void_fn original)
{
    uint32_t sp = g_esp, out = ARG(0), code = MEM32(ARG(1));
    int mode = rhi_shader_current_mode();
    d3d_device *d = rhi_shader_device(g_ecx);
    if (mode != 1 || !d) {
        if (rhi_boot_native_enabled())
            void_fatal("[rhi-boot] Create%sShader cannot use legacy device: rhi=%08X out=%08X code=%08X mode=%d bound=%u",
                pixel ? "Pixel" : "Vertex", g_ecx, out, code, mode, !!d);
        original();
        if (mode == 2 && d) rhi_shader_compare(rhi_shader_payload_equal(code, pixel,
            MEM32(out) ? void_com_host(MEM32(out) - 4) : NULL));
        return;
    }
    RhiShaderResource *r = rhi_shader_create(d, pixel, code);
    /* The original reports invalid shader creation through VerifyD3DResult. */
    if (!r) void_fatal("Native %s shader creation failed", pixel ? "pixel" : "vertex");
    MEM32(out) = r->guest + 4;
    rhi_shader_return(sp, 8, out);
}
static void rhi_shader_vs_entry(void) { rhi_shader_stage_entry(0, sub_015928F0); }
static void rhi_shader_ps_entry(void) { rhi_shader_stage_entry(1, sub_015929C0); }
static void rhi_shader_bss_entry(void)
{
    uint32_t sp = g_esp, out = ARG(0), refs[] = {ARG(1), ARG(3), ARG(4)};
    int mode = rhi_shader_current_mode();
    d3d_device *d = rhi_shader_device(g_ecx);
    int native_child = 0;
    /* A valid mode-1 device already selects native creation; avoid three alias
     * probes immediately before the typed child lookups in bss_create. */
    if (mode != 1 || !d)
        native_child = rhi_shader_payload(refs[0] ? refs[0] - 4 : 0) ||
            rhi_shader_payload(refs[1] ? refs[1] - 4 : 0) ||
            rhi_shader_payload(refs[2] ? refs[2] - 4 : 0);
    if (!d && native_child) void_fatal("Native shader child used by a foreign device");
    if (!d || (mode != 1 && !native_child)) {
        sub_01592A90();
        /* Preserve port7's identity/lifetime cache for legacy objects created
         * before a mode flip; its mode-1 binder can then skip repeated binds. */
        if (MEM32(out)) rhi_refs_create(RHI_REF_BSS, MEM32(out) - 8, MEM32(out), NULL, 20);
        if (mode == 2 && d) rhi_shader_compare(rhi_shader_bss_equal(MEM32(out), refs));
        return;
    }
    RhiShaderResource *r = rhi_shader_bss_create(d, refs, mode == 1);
    MEM32(out) = r->guest + 8;
    rhi_shader_return(sp, 20, out);
}
static void rhi_shader_bss_destroy_entry(void)
{
    uint32_t sp = g_esp, base = g_ecx;
    RhiShaderResource *r = rhi_shader_find(base, RHI_REF_BSS);
    if (!r) {
        if (rhi_shader_lookup(base)) void_fatal("Native BSS destructor has the wrong resource kind");
        rhi_shadow_retire(base, RHI_REF_BSS);
        sub_01592BA0(); return;
    }
    rhi_shader_dispose(r, ARG(0) & 1);
    rhi_shader_return(sp, 4, base);
}
/* Exactly the original default PS lazy lookup/creation. Do not write it into
 * the BSS, retain a separate default, or compile one during BSS creation. */
static void *rhi_shader_default_ps(uint32_t output)
{
    uint32_t sp = g_esp;
    g_esp = sp - 16; MEM32(g_esp) = 0; MEM32(g_esp + 4) = MEM32(0x01DECB50u);
    sub_00C6BBB0();
    uint32_t map = g_eax;
    g_esp = sp - 16; MEM32(g_esp) = 0; MEM32(g_esp + 4) = map; g_ecx = output;
    sub_01281FB0();
    g_ecx = MEM32(g_eax); g_esp = sp - 16; MEM32(g_esp) = 0;
    sub_00C645D0();
    uint32_t ref = MEM32(g_eax);
    g_esp = sp;
    if (!ref) return NULL;
    void *native = rhi_shader_payload(ref - 4);
    if (native) return native;
    /* Mode 1 tokens must not enter void_com_host. The map's shader is the embedded payload. */
    if (rhi_shader_token && rhi_shader_current_mode() == 1) return rhi_shader_embedded_host(ref - 4);
    return void_com_host(ref - 4);
}
static void rhi_shader_publish(d3d_device *d, void **slot, void *payload);
/* Mode 2 sets this between the scratch decode and the one lifted call. NULL in production. */
static void (*rhi_shader_mode2_after_decode)(uint32_t object);
static uint32_t rhi_shader_scratch_ps_guest;
static void rhi_shader_bind_raw(d3d_device *d, uint32_t object, uint32_t sp, d3d_state *scratch)
{
    /* Guest BSS interior from sub_01597E70: decl at +0, vs at +4, ps at +8 (esi+8/+C/+10). */
    uint32_t decl_g = object ? MEM32(object) : 0;
    uint32_t vs_g = object ? MEM32(object + 4) : 0;
    uint32_t ps_g = object ? MEM32(object + 8) : 0;
    if (!decl_g) void_fatal("Native BSS has no vertex declaration");
    if (scratch) {
        /* Decode only. The lifted call is the one publisher, so this does not take refs
         * and does not run the default-PS chain. */
        rhi_shader_count(RHI_SHADER_BINDS);
        scratch->decl = rhi_shader_interface_payload(decl_g);
        scratch->vs = vs_g ? rhi_shader_interface_payload(vs_g) : NULL;
        scratch->ps = ps_g ? rhi_shader_interface_payload(ps_g) : NULL;
        rhi_shader_scratch_ps_guest = ps_g;
        return;
    }
    atomic_fetch_add_explicit(&rhi_shader_misses, 1, memory_order_relaxed);
    rhi_shader_count(RHI_SHADER_BINDS);
    void *ps = ps_g ? rhi_shader_interface_payload(ps_g) : rhi_shader_default_ps(sp + 4);
    d3d_state *s = d->recording ? &d->recording->state : &d->st;
    rhi_shader_publish(d, &s->decl, rhi_shader_interface_payload(decl_g));
    rhi_shader_publish(d, &s->vs, vs_g ? rhi_shader_interface_payload(vs_g) : NULL);
    rhi_shader_publish(d, &s->ps, ps);
    if (d->recording) {
        d->recording->rec_decl = d->recording->rec_vs = d->recording->rec_ps = 1;
    } else {
        if (s->fvf) { s->fvf = 0; D3D_RT_DIRTY(d, s->fvf); }
        if (rhi_shader_invalidate) rhi_shader_invalidate();
        /* Unregistered and missing-PS binds stay uncached, matching the lifted fallback. */
    }
    rhi_shader_return(sp, 4, 0);
}
static void rhi_shader_publish(d3d_device *d, void **slot, void *payload)
{
    if (*slot == payload) return;
    if (payload && !rhi_shader_payload_ref(payload, 1)) void_com_addref(payload);
    void *old = *slot;
    *slot = payload;
    D3D_RT_DIRTY(d, *slot);
    if (old && !rhi_shader_payload_ref(old, -1)) void_com_release(old);
}
static void rhi_shader_bind_entry(void)
{
    uint32_t sp = g_esp, object = ARG(0), rhi = g_ecx;
    RhiShaderResource *r = rhi_shader_last_bss;
    if (!r || r->guest + 8 != object) r = rhi_shader_find(object, RHI_REF_BSS);
    d3d_device *d = rhi_shader_device(rhi);
    if (!r) {
        if (rhi_shader_lookup(object)) void_fatal("Native BSS bind has the wrong resource kind");
        int mode = rhi_shader_current_mode();
        /* Mode 1 with the switch: native bind, never legacy_bind and never sub_01597E70.
         * Modes 0 and 2 keep the lifted call below. rhi_native.inc:522 stays for slice 6. */
        if (mode == 1 && rhi_shader_token) {
            if (!d) void_fatal("Native BSS used by a foreign device");
            rhi_shader_bind_raw(d, object, sp, NULL);
            return;
        }
        if (mode == 1 && rhi_shader_legacy_bind) {
            rhi_shader_legacy_bind();
            return;
        }
        int compare = rhi_shader_current_mode() == 2 && d && object;
        if (compare) {
            /* Decode with bind_raw into scratch, then one lifted publish. A hook may
             * corrupt the interior after the decode so a wrong read shows up here. */
            static d3d_state scratch;
            memset(&scratch, 0, sizeof scratch);
            rhi_shader_bind_raw(d, object, sp, &scratch);
            if (rhi_shader_mode2_after_decode) rhi_shader_mode2_after_decode(object);
            sub_01597E70();
            uint32_t result = g_eax, after_sp = g_esp;
            const d3d_state *s = d->recording ? &d->recording->state : &d->st;
            int match = s->decl == scratch.decl && s->vs == scratch.vs;
            if (rhi_shader_scratch_ps_guest) {
                match = match && s->ps == scratch.ps;
            } else {
                /* Missing PS: the lifted call owns the one default-PS chain.
                 * 01597EF3's TShaderMapRef stays at the popped argument; 00C645D0
                 * left the FShader RHI ref at +30. Do not run that chain again. */
                uint32_t shader = MEM32(sp + 4);
                uint32_t ref = shader ? MEM32(shader + 0x30) : 0;
                uint32_t pixel = ref ? ref - 4 : 0;
                void *ps = pixel ? rhi_shader_payload(pixel) : NULL;
                if (pixel && !ps) ps = rhi_shader_interface_payload(pixel);
                match = match && s->ps == ps;
            }
            rhi_shader_compare(match);
            g_eax = result; g_esp = after_sp;
            return;
        }
        sub_01597E70();
        return;
    }
    /* Native tokens cannot reach the lifted path during a diagnostic flip or
     * state block. Recording borrows the same payload and ownership adapter. */
    if (!d) void_fatal("Native BSS used by a foreign device");
    if (!r->child_payload[0]) {
        if (rhi_shader_token && rhi_shader_current_mode() == 1)
            void_log("[rhi-shader-slice] missing-decl bss=%08X rhi=%08X initialized=%u decl=%08X vs=%08X ps=%08X rejects=%llu",
                object, rhi, MEM32(0x1DF1340), r->child_guest[0], r->child_guest[1], r->child_guest[2],
                (unsigned long long)rhi_shader_decl_rejects());
        void_fatal("Native BSS has no vertex declaration");
    }
    rhi_shader_count(RHI_SHADER_BINDS);
    if (rhi_shader_cached_device != d || !rhi_shader_cached_states) {
        rhi_shader_cached_device = d;
        rhi_shader_cached_states = rhi_context_states(d);
    }
    RhiStateCache *cache = rhi_shader_cached_states;
    if (!d->recording && r->child_payload[2] && cache->bss == object) {
        rhi_shader_return(sp, 4, 0); return;
    }
    void *ps = r->child_payload[2] ? r->child_payload[2] : rhi_shader_default_ps(sp + 4);
    d3d_state *s = d->recording ? &d->recording->state : &d->st;
    rhi_shader_publish(d, &s->decl, r->child_payload[0]);
    rhi_shader_publish(d, &s->vs, r->child_payload[1]);
    rhi_shader_publish(d, &s->ps, ps);
    if (d->recording) {
        d->recording->rec_decl = d->recording->rec_vs = d->recording->rec_ps = 1;
    } else {
        if (s->fvf) { s->fvf = 0; D3D_RT_DIRTY(d, s->fvf); }
        rhi_shader_invalidate();
        cache->bss = r->child_payload[2] ? object : 0;
        rhi_shader_last_bss = r;
        rhi_producer.bss = (RhiBinding){object, r->handle};
    }
    rhi_shader_return(sp, 4, 0);
}
static void rhi_shader_ref_entry(RhiRefKind kind, int delta, void_fn original)
{
    uint32_t sp = g_esp, ref = ARG(0);
    RhiShaderResource *r = rhi_shader_find(ref, kind);
    if (!r) {
        if (rhi_shader_lookup(ref)) void_fatal("Native shader ref has the wrong resource kind");
        int compare = rhi_shader_current_mode() == 2 && ref;
        uint32_t before = 0;
        if (compare) before = kind == RHI_REF_BSS ? MEM32(ref - 4) :
            (uint32_t)((void_com_object *)void_com_host(ref - 4))->refs;
        original();
        if (compare) {
            uint32_t want = before + (uint32_t)delta;
            uint32_t after = !want ? 0 : kind == RHI_REF_BSS ? MEM32(ref - 4) :
                (uint32_t)((void_com_object *)void_com_host(ref - 4))->refs;
            rhi_shader_compare(after == want && (kind == RHI_REF_BSS || g_eax == want));
        }
        return;
    }
    uint32_t base = r->guest;
    uint32_t count = rhi_shader_ref(r, delta);
    uint32_t result = count;
    if (kind == RHI_REF_BSS) {
        result = !delta ? count : delta < 0 && !count ? base : ref;
        if (delta < 0 && !count) MEM32(sp + 4) = 1;
    } else if (delta) MEM32(sp + 4) = base;
    rhi_shader_return(sp, 4, result);
}
#define RHI_SHADER_REF_ENTRIES(name, kind, add, remove, count) \
    extern void sub_##add(void), sub_##remove(void), sub_##count(void); \
    static void rhi_shader_##name##_add(void) { rhi_shader_ref_entry(kind, 1, sub_##add); } \
    static void rhi_shader_##name##_remove(void) { rhi_shader_ref_entry(kind, -1, sub_##remove); } \
    static void rhi_shader_##name##_count(void) { rhi_shader_ref_entry(kind, 0, sub_##count); }
RHI_SHADER_REF_ENTRIES(decl, RHI_SHADER_DECL_KIND, 0158D150, 0158D170, 0158D190)
RHI_SHADER_REF_ENTRIES(vs, RHI_SHADER_VS_KIND, 0158D1D0, 0158D1F0, 0158D210)
RHI_SHADER_REF_ENTRIES(ps, RHI_SHADER_PS_KIND, 0158D250, 0158D270, 0158D290)
RHI_SHADER_REF_ENTRIES(bss, RHI_REF_BSS, 0158D2D0, 0158D2F0, 0158D320)
#undef RHI_SHADER_REF_ENTRIES
#endif
