/* Host-only RHI identities; guest COM headers retain the existing ABI. */
#ifndef UT3_RHI_CONTEXT_H
#define UT3_RHI_CONTEXT_H
#include <stdint.h>
#include <stddef.h>

typedef struct { uint64_t records, bytes, compares, mismatches; } RhiDrawCounters;
void rhi_draw_count(uint32_t bytes, int compare, int mismatch);
void rhi_draw_counters(RhiDrawCounters *out);

/* Shader compile/program-bind adapters shared by the GLES shader producers.
 * Source rewriting and location discovery happen only on cold GL operations. */
#ifdef VOID_D3D9_INTERNAL_H
#include <GLES3/gl32.h>
void rhi_gl_shader_source(GLuint shader, GLsizei count, const GLchar *const *strings, const GLint *lengths);
void rhi_gl_use_program(GLuint program);
void rhi_gl_delete_program(GLuint program);
const GLubyte *rhi_gl_get_string(GLenum name);
#define glShaderSource rhi_gl_shader_source
#define glUseProgram rhi_gl_use_program
#define glDeleteProgram rhi_gl_delete_program
#define glGetString rhi_gl_get_string
#endif

/* Canonical register bytes; the transitional device/state-block adapter embeds
 * this layout directly. Contexts borrow it, never keep a second register copy. */
typedef struct {
    float vs_f[256][4];
    int32_t vs_i[16][4], vs_b[16];
    float ps_f[224][4];
    int32_t ps_i[16][4], ps_b[16];
} RhiConstantData;
typedef struct {
    RhiConstantData *data;
    uint64_t generation, stage[2], changed[2][288];
    uint32_t pending[2][9]; /* float 0..255, int 256..271, bool 272..287 */
    uint32_t pending_summary; /* single producer check before reading any masks */
} RhiConstants;
typedef struct { uint64_t set_calls, bytes_set, bytes_changed, bytes_uploaded, uploads_skipped; } RhiConstantCounters;
RhiConstants *rhi_context_constants(void *legacy, RhiConstantData *data);
void rhi_constants_count_set(uint64_t bytes, uint64_t changed);
void rhi_constants_count_changed(uint64_t changed);
struct d3d_device;
uint32_t d3d_set_constants(struct d3d_device *d, unsigned bank, unsigned first,
    unsigned count, const void *source);
void rhi_constants_count_upload(uint64_t bytes);
void rhi_constants_counters(RhiConstantCounters *out);

typedef uint64_t RhiHandle; /* generation:32, slot:32; zero is null */

/* Buffer identity is producer-owned. The compatible COM header in backend owns
 * the single refcount; queue/GPU pins never alter that count. */
typedef struct {
    RhiHandle handle;
    uint32_t guest, size, usage, format, pool, index_width;
    uint32_t lock_offset, lock_size, lock_flags;
    void *backend;
    int cpu_only; /* QA candidate: same producer kernels, no driver object */
} RhiBuffer;
RhiBuffer *rhi_buffer_find(uint32_t guest); /* base or base+4 */
RhiBuffer *rhi_buffer_find_slot(unsigned slot, uint32_t guest);
void *rhi_buffer_resolve_slot(unsigned slot, uint32_t guest);
void rhi_buffer_register(RhiBuffer *buffer);
RhiBuffer *rhi_buffer_create(struct d3d_device *, int index, uint32_t size,
    uint32_t usage, uint32_t format, uint32_t pool, const void *initial, uint32_t initial_bytes);
uint32_t rhi_buffer_release(RhiBuffer *buffer);
uint32_t rhi_buffer_refcount(const RhiBuffer *buffer);
uint32_t rhi_buffer_ref_change(RhiBuffer *buffer, int delta);
uint32_t rhi_buffer_lock(RhiBuffer *, uint32_t offset, uint32_t size, uint32_t flags, uint32_t *out);
uint32_t rhi_buffer_unlock(RhiBuffer *);
/* Transitional typed consumers: use these instead of COM lookup/ownership in
 * stream/index setters, state-block capture/apply/reset and buffer getters. */
void *rhi_buffer_resolve(uint32_t guest);
uint32_t rhi_buffer_object_addref(void *object);
uint32_t rhi_buffer_object_release(void *object);
void rhi_buffer_ref_set(void **slot, void *object);
int rhi_buffer_bindings_unlocked(const struct d3d_device *, int indexed);
typedef struct {
    uint64_t locks, lock_waits, bytes, discards, retired, peak_staging, compares, mismatches;
} RhiBufferCounters;
void rhi_buffer_counters(RhiBufferCounters *out); /* serialized producer */
void rhi_buffer_trace(void); /* call from the existing opt-in trace interval */
void rhi_buffer_collect(void); /* producer present/reset/teardown; never drains */
/* Mode 2 executes an independent CPU candidate, never a second GPU object. */
int rhi_buffer_compare(RhiBuffer *, uint32_t legacy_ref);
int rhi_buffer_compare_lock(uint32_t legacy_ref, uint32_t offset, uint32_t size,
    uint32_t flags, uint32_t returned);
void rhi_buffer_compare_create(uint32_t legacy_ref, int index, uint32_t size,
    uint32_t usage, uint32_t format, uint32_t pool);
void rhi_buffer_compare_unlock(uint32_t legacy_ref);
void rhi_buffer_compare_completed(uint32_t legacy_ref);
RhiBuffer *rhi_buffer_compare_candidate(uint32_t legacy_ref);
void rhi_buffer_compare_attach(uint32_t legacy_ref, RhiBuffer *candidate, uint32_t native_ref);
void rhi_buffer_compare_returned(uint32_t legacy_ref, uint32_t returned);
void rhi_buffer_compare_result(uint32_t native, uint32_t legacy);
void rhi_buffer_compare_ref(uint32_t legacy_ref, uint32_t before);
uint32_t rhi_buffer_compare_ref_actual(uint32_t legacy_ref);
RhiBuffer *rhi_buffer_create_cpu(struct d3d_device *, int index, uint32_t size,
    uint32_t usage, uint32_t format, uint32_t pool, const void *initial, uint32_t initial_bytes);
typedef enum { RHI_REF_VERTEX = 1, RHI_REF_INDEX, RHI_REF_BSS, RHI_REF_QUERY,
    RHI_REF_BLEND = 14, RHI_REF_STENCIL, RHI_REF_DEPTH, RHI_REF_RASTER, RHI_REF_SAMPLER } RhiRefKind;

/* Producer-only ownership; queued records borrow backend until ordered destroy.
 * Guest references exclude queue/GPU uses. No COM object is registered. */
typedef struct {
    RhiHandle handle;
    uint32_t guest, refs;
    void *backend;
} RhiQuery;
RhiQuery *rhi_query_find(uint32_t guest); /* base or ref alias; serialized producer only */
/* Stable host payload cache, evicted before either guest alias is retired and
 * dropped wholesale on device reset/destroy (epoch, not a dangling pointer).
 * The one-slot binding covers a repeated poll. The open-addressed map covers
 * the rest in two probes so a poll does not scan a shared alias table. */
typedef struct { uint32_t guest; RhiHandle handle; RhiQuery *query; } RhiQueryBinding;
extern RhiQueryBinding rhi_query_binding;
enum { RHI_QUERY_CACHE_SIZE = 8192 };
typedef struct { uint32_t guest, epoch; RhiHandle handle; RhiQuery *query; } RhiQueryCacheSlot;
extern RhiQueryCacheSlot rhi_query_cache[RHI_QUERY_CACHE_SIZE];
extern uint32_t rhi_query_cache_epoch;
void rhi_query_cache_invalidate(void);
static inline uint32_t rhi_query_cache_index(uint32_t guest)
{
    guest ^= guest >> 16;
    guest *= 0x7feb352du;
    guest ^= guest >> 15;
    return guest & (RHI_QUERY_CACHE_SIZE - 1u);
}
static inline RhiQuery *rhi_query_borrow(uint32_t guest)
{
    if (!guest) return NULL;
    if (__builtin_expect(rhi_query_binding.guest == guest &&
        rhi_query_binding.query->handle == rhi_query_binding.handle, 1))
        return rhi_query_binding.query;
    uint32_t i = rhi_query_cache_index(guest);
    for (uint32_t n = 0; n < 2u; ++n) {
        RhiQueryCacheSlot *s = &rhi_query_cache[(i + n) & (RHI_QUERY_CACHE_SIZE - 1u)];
        /* Epoch before the object load: a reset must not touch a freed query. */
        if (s->guest == guest && s->epoch == rhi_query_cache_epoch &&
            s->query->handle == s->handle) {
            rhi_query_binding = (RhiQueryBinding){guest, s->handle, s->query};
            return s->query;
        }
    }
    return rhi_query_find(guest);
}
RhiQuery *rhi_query_create(struct d3d_device *device);
uint32_t rhi_query_release(RhiQuery *query);
uint32_t rhi_query_issue(RhiQuery *query, uint32_t flags);
uint32_t rhi_query_get_data(RhiQuery *query, uint32_t out, uint32_t size, uint32_t flags);
int rhi_query_available(RhiQuery *query);
uint32_t rhi_query_wait_data(uint32_t rhi, RhiQuery *query, uint32_t out, uint32_t size, uint32_t wait);
typedef struct { uint32_t refs, serial, state, ready, value; } RhiQuerySnapshot;
int rhi_query_snapshot(uint32_t ref, RhiQuerySnapshot *out); /* pure legacy candidate decode */
enum { RHI_QUERY_CREATE, RHI_QUERY_REF, RHI_QUERY_ISSUE, RHI_QUERY_READY,
       RHI_QUERY_PENDING, RHI_QUERY_WAIT, RHI_QUERY_FALLBACK, RHI_QUERY_COMPARE,
       RHI_QUERY_MISMATCH, RHI_QUERY_COUNTERS };
void rhi_query_count(unsigned counter);
void rhi_query_counters(uint64_t out[RHI_QUERY_COUNTERS]);
typedef struct { uint64_t live, pending, stale, wrong_kind; } RhiRefCounters;
typedef struct { uint32_t guest; RhiHandle handle; } RhiBinding;

/* Immutable host blocks, decoded from the original's completed UE descriptor.
 * No backend enum translation or guest-memory access on an unchanged bind. */
typedef struct {
    RhiHandle handle;
    RhiRefKind kind;
    uint32_t value[13];
    uint8_t state[13], count;
} RhiStateBlock;
typedef struct {
    RhiBinding render[4], sampler[20];
    uint32_t texture[20], srgb[20], bias_offset, bss;
} RhiStateCache;
RhiStateCache *rhi_context_states(void *legacy);
RhiStateBlock *rhi_state_find(uint32_t guest, RhiRefKind kind);
void rhi_state_create(RhiRefKind kind, uint32_t ref, const uint32_t *fields);
enum { RHI_STATE_APPLY, RHI_STATE_SKIP, RHI_STATE_FALLBACK, RHI_STATE_LOOKUP, RHI_STATE_COUNTERS };
void rhi_state_count(unsigned counter);
void rhi_state_counters(uint64_t out[RHI_STATE_COUNTERS]);
typedef struct {
    RhiHandle streams[16], indices;
    RhiBinding bss;
} RhiProducer;
typedef struct RhiContext RhiContext;
extern RhiProducer rhi_producer;
/* Producer-only association, invalidated before device/context destruction. */
typedef struct { uint32_t guest, device; void *legacy; } RhiContextBinding;
extern RhiContextBinding rhi_context_binding;

/* Producer owns bindings; registry operations are synchronized with queue reclamation. */
void *rhi_context_legacy(uint32_t rhi, uint32_t device, uint32_t legacy_guest, void *legacy);
void rhi_context_forget(void *legacy);

/* Guest FD3D9DynamicRHI identity, taken from generated/ut3/functions_0692.c:
 * sub_0158DD20 allocates 0xA4 bytes and calls sub_0158D870 (thiscall, no stack
 * arguments). The ctor zeros this+0xC. sub_0158BC90 passes &RHI+0xC to
 * CreateDevice. sub_0158CD20 is cleanup; sub_0158DCE0 (ret 4) is the deleting
 * destructor. The key is that RHI instance address, not the COM pointer.
 * Slices 4/5/6 replace the COM compares; this slice only publishes the API.
 * Mode 1 callers stay on rhi_context_legacy. No userdata switch. */
RhiContext *rhi_context_register(uint32_t rhi, void *legacy);
void rhi_context_unregister(uint32_t rhi);
/* Last-hit cache. The hit takes no lock, matching rhi_context_legacy. */
RhiContext *rhi_context_lookup(uint32_t rhi);
/* Modes 0 and 2 store com.guest. Mode 1 does not write an association. */
void rhi_context_associate(uint32_t rhi, uint32_t com_guest, int mode);
/* Mode 1 is rhi_context_legacy. Modes 0/2 reject a foreign instance or a
 * RHI+0xC value other than the stored com.guest (rhi_native.inc:79). */
void *rhi_context_accept(uint32_t rhi, uint32_t device, uint32_t com_guest, void *legacy, int mode);
uint32_t rhi_context_epoch(const RhiContext *context);
uint32_t rhi_context_com_guest(const RhiContext *context);
int rhi_context_assoc_mode(const RhiContext *context);
RhiHandle rhi_refs_create(RhiRefKind kind, uint32_t guest, uint32_t ref, void *legacy, uint32_t bytes);
int rhi_refs_alias(RhiHandle handle, uint32_t guest);
RhiHandle rhi_refs_lookup(uint32_t guest, RhiRefKind kind);
/* Serialized producer's borrowed lookup. No ownership change or lock on a hit;
 * misses use the synchronized API to preserve stale/wrong-kind accounting. */
RhiHandle rhi_refs_borrow(uint32_t guest, RhiRefKind kind);
void *rhi_refs_legacy(RhiHandle handle, RhiRefKind kind);
/* Offsets are relative to the registered allocation base, including BSS's
 * eight-byte wrapper header. Callers using an interior alias add its offset. */
int rhi_refs_range(RhiHandle handle, RhiRefKind kind, uint32_t offset, uint32_t bytes);
RhiHandle rhi_refs_retire(uint32_t guest, RhiRefKind kind);
void rhi_refs_reclaim(RhiHandle handle); /* only after earlier render records executed */
void rhi_refs_counters(RhiRefCounters *out);
void rhi_refs_bind_changed(RhiBinding *binding, uint32_t guest, RhiRefKind kind);
/* Queue adapter in d3d9_thread.c; inline mode uses exactly the same callback. */
void rhi_shadow_retire(uint32_t guest, RhiRefKind kind);
#endif
