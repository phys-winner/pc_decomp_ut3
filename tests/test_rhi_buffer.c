/* Shared production kernels with a deterministic ordered queue and driver model. */
#define UT3_GLES_ONLY_FIXTURE
#include "rhi_context.h"
#include <assert.h>
#include <GLES3/gl32.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
int rhi_boot_native_enabled(void) { return 0; }
typedef void (*void_fn)(void);
typedef struct void_com_class { const char *name; int count; const void_fn *methods; uint32_t vtable; } void_com_class;
typedef struct void_com_object { void_com_class *cls; uint32_t guest; int refs; void (*destroy)(struct void_com_object *); } void_com_object;
typedef struct d3d_state {
    void *streams[16], *indices, *textures[20], *decl, *vs, *ps;
    uint32_t stream_offset[16], stream_stride[16], stream_freq[16];
} d3d_state;
typedef struct d3d_stateblock { d3d_state state; unsigned char rec_stream[16]; int rec_indices; } d3d_stateblock;
typedef struct d3d_device { void_com_object com; d3d_state st; d3d_stateblock *recording; uint32_t frame; } d3d_device;
typedef struct d3d_buffer {
    void_com_object com;
    d3d_device *dev;
    int index;                    /* index buffer */
    uint32_t size, usage, pool, format;
    GLuint gl;
    uint32_t shadow;              /* guest copy, what Lock returns */
    int locks;
    uint32_t dirty_lo, dirty_hi;
    int discard_pending;
    int overwrite_pending;        /* a lock without D3DLOCK_NOOVERWRITE since the last flush */
    uint8_t *dirty_pages;         /* whole NOOVERWRITE locks: defer uploads until a draw reads them */
    uint32_t page_count, dirty_page_count;
    uint32_t bounds_start, bounds_count, bounds_format, bounds_lo, bounds_hi; /* count 0: invalid */
} d3d_buffer;

typedef struct {
    d3d_buffer b;
    uint32_t rt_shadow;                   /* render: the guest copy its records read */
    int rt_locks;                         /* render: locks open as recorded */
    uint64_t read_at;                     /* game: record position after the last that reads the copy */
    void *vk;
} d3d_buffer_rt;
#define BUF_RT(b) ((d3d_buffer_rt *)(b))
#define D3D_OK 0u
#define D3DERR_INVALIDCALL 0x8876086cu
#define D3DERR_NOTFOUND 0x88760866u
#define E_NOINTERFACE_ 0x80004002u
#define D3DRTYPE_INDEXBUFFER 7u
#define D3DRTYPE_VERTEXBUFFER 6u
#define D3DUSAGE_DYNAMIC 0x200u
#define D3DLOCK_DISCARD 0x2000u
#define D3DLOCK_NOOVERWRITE 0x1000u
#define D3DLOCK_READONLY 0x10u
#define GPTR(a) ((void *)(memory + (uint32_t)(a)))
#define MEM32(a) (*(uint32_t *)GPTR(a))
#define ARG(a) MEM32(g_esp + 4 + 4 * (a))
#define THIS_ ARG(0)
#define COM_METHOD(p,n,args) static uint32_t p##_##n##_impl(void); \
static void p##_##n(void) { g_eax = p##_##n##_impl(); g_esp += 4 + 4 * (args); } \
static uint32_t p##_##n##_impl(void)
#define RHI_TRACE_EVENT(...) ((void)0)
static const uint8_t IID_IDirect3DIndexBuffer9[16], IID_IDirect3DVertexBuffer9[16], IID_IDirect3DResource9[16], IID_IUnknown[16];
static uint8_t *memory;
static uint32_t g_esp = 0x100, g_eax, g_ecx;
static int rhi_trace_enabled = 1, d3d_vk_active, threaded = 1, rhi_mode = 1;
static unsigned com_calls, com_releases, waits, freed_shadows, wraps, array_calls[3], deferred_gpu;
static d3d_device device;
static void *objects[4096];
static uint32_t alloc_cursor = 0x10000;
static uint32_t token_reuse;
static uint32_t void_galloc(uint32_t size) {
    if (size == 16 && token_reuse) { uint32_t p = token_reuse; token_reuse = 0; return p; }
    uint32_t p = alloc_cursor; alloc_cursor += (size + 31) & ~31u;
    assert(alloc_cursor < 32u * 1024u * 1024u); return p;
}
static void void_gfree(uint32_t p) { assert(p); if (p % 32 == 0) ++freed_shadows; }
static uint32_t void_com_wrap(void_com_object *o, void_com_class *c, uint32_t extra) {
    (void)extra; ++wraps; o->cls = c; o->refs = 1; o->guest = void_galloc(16);
    if (!c->vtable) { c->vtable = void_galloc(4u * c->count); for (int i = 0; i < c->count; ++i) MEM32(c->vtable + 4u * i) = (uint32_t)i + 1; }
    MEM32(o->guest) = c->vtable;
    objects[o->guest / 32 % 4096] = o; return o->guest;
}
static void *void_com_host(uint32_t p) {
    ++com_calls; void_com_object *o = objects[p / 32 % 4096]; assert(o && o->guest == p); return o;
}
static uint32_t void_com_addref(void_com_object *o) { ++com_calls; return ++o->refs; }
static uint32_t void_com_release(void_com_object *o) {
    ++com_calls; ++com_releases; uint32_t n = --o->refs;
    if (!n) { uint32_t g = o->guest; objects[g / 32 % 4096] = NULL; memset(GPTR(g), 0, 16); void_gfree(g); if (o->destroy) o->destroy(o); }
    return n;
}
static int void_guid_equal(uint32_t p, const uint8_t *id) { (void)id; return p == 0x800; }
static void void_log(const char *s, ...) { (void)s; }
_Noreturn static void void_fatal(const char *s, ...) { fprintf(stderr, "%s\n", s); abort(); }
typedef void (*d3d_rt_fn)(void *);
typedef struct { d3d_rt_fn fn; unsigned char data[64]; } record;
static record queue[4096];
static uint64_t queued, completed;
static uint64_t d3d_rt_position(void) { return queued; }
static int d3d_rt_reached(uint64_t at) { return !threaded || at <= completed; }
static void drain(void) { while (completed < queued) { record *r = &queue[completed++ % 4096]; r->fn(r->data); } }
static void d3d_rt_wait_for(uint64_t at) { ++waits; drain(); assert(completed >= at); }
static void d3d_rt_call(d3d_rt_fn fn, const void *p, uint32_t size) {
    assert(size <= 64 && queued - completed < 4096);
    if (!threaded) { fn((void *)p); ++queued; completed = queued; return; }
    record *r = &queue[queued++ % 4096]; r->fn = fn; memcpy(r->data, p, size);
}
void rhi_shadow_retire(uint32_t guest, RhiRefKind kind);
typedef struct { uint8_t *data; uint32_t size; int alive; } gpu_buffer;
static gpu_buffer gpu[4096];
static GLuint gpu_next = 1, bound_gpu;
static void mock_gen(GLsizei n, GLuint *ids) { while (n--) { *ids = gpu_next++; gpu[*ids++].alive = 1; } }
static void mock_bind(GLenum target, GLuint id) { (void)target; bound_gpu = id; assert(gpu[id].alive); }
static void mock_data(GLenum target, GLsizeiptr size, const void *p, GLenum usage) {
    (void)target; (void)usage; gpu_buffer *b = &gpu[bound_gpu];
    free(b->data); b->data = calloc(1, size); b->size = (uint32_t)size; if (p) memcpy(b->data, p, size);
}
static void mock_sub(GLenum target, GLintptr offset, GLsizeiptr size, const void *p) {
    (void)target; gpu_buffer *b = &gpu[bound_gpu]; assert(offset + size <= b->size); memcpy(b->data + offset, p, size);
}
static void *mock_map(GLenum target, GLintptr offset, GLsizeiptr size, GLbitfield flags) {
    (void)target; (void)flags; assert(offset + size <= gpu[bound_gpu].size); return gpu[bound_gpu].data + offset;
}
static GLboolean mock_unmap(GLenum target) { (void)target; return GL_TRUE; }
static void mock_delete(GLsizei n, const GLuint *ids) { while (n--) { gpu[*ids].alive = 0; free(gpu[*ids].data); gpu[*ids++].data = NULL; } }
static void d3d_gl_forget_buffer(GLuint id) { (void)id; }
#define glGenBuffers mock_gen
#define glBindBuffer mock_bind
#define glBufferData mock_data
#define glBufferSubData mock_sub
#define glMapBufferRange mock_map
#define glUnmapBuffer mock_unmap
#define glDeleteBuffers mock_delete
/* Vulkan model preserves staging copies and defers storage deletion to a simulated fence. */
static gpu_buffer *vk_dead[4096];
static void d3d_vk_buffer_create(d3d_buffer *b) {
    gpu_buffer *g = calloc(1, sizeof *g); g->data = calloc(1, b->size); g->size = b->size; g->alive = 1; BUF_RT(b)->vk = g;
}
static void d3d_vk_buffer_free(d3d_buffer *b) { vk_dead[deferred_gpu++] = BUF_RT(b)->vk; BUF_RT(b)->vk = NULL; }
static void gpu_fence(void) { while (deferred_gpu) { gpu_buffer *g = vk_dead[--deferred_gpu]; free(g->data); free(g); } }
static void d3d_vk_buffer_upload(d3d_buffer *b, uint32_t offset, uint32_t size, const void *p) {
    gpu_buffer *g = BUF_RT(b)->vk; assert(offset <= g->size && size <= g->size - offset); memcpy(g->data + offset, p, size);
}
static int d3d_vk_stream_buffer(const d3d_buffer *b) { return b->usage & D3DUSAGE_DYNAMIC || b->dirty_pages; }
int rhi_token_active(void) { return 0; }
void *rhi_token_lookup(uint32_t guest) { (void)guest; return NULL; }
int rhi_token_owns(const void_com_object *object) { (void)object; return 0; }
uint32_t rhi_token_publish(void_com_object *object, void_com_class *cls)
{ (void)object; (void)cls; abort(); return 0; }
uint32_t rhi_token_release(void_com_object *object) { (void)object; abort(); return 0; }
#include "rhi_buffer.inc"
static void run_reclaim(void *p) { rhi_refs_reclaim(*(RhiHandle *)p); }
void rhi_shadow_retire(uint32_t guest, RhiRefKind kind) {
    RhiHandle h = rhi_refs_retire(guest, kind); d3d_rt_call(run_reclaim, &h, sizeof h);
}
static d3d_device *rhi_device(uint32_t guest) { assert(guest == 0x300); return &device; }
static void rhi_return(uint32_t sp, uint32_t bytes, uint32_t value) { g_eax = value; g_esp = sp + bytes + 4; }
static uint32_t void_call_guest(uint32_t method, int n, const uint32_t *args, int pops) {
    (void)args; (void)pops; assert(g_ecx == 0x500 && n == 0);
    assert(method >= 1 && method <= 3); ++array_calls[method - 1];
    return method == 1 ? 0x700 : method == 2 ? 64 : 0;
}
static uint32_t bound_stream[16], bound_indices, state_writes;
#define DIRTY(d, field) ((void)(d), (void)(field), ++state_writes)
#define rhi_state_event rhi_state_count
static void d3d_ref_set(void **slot, void *object) {
    if (*slot == object) return;
    if (object) void_com_addref(object);
    if (*slot) void_com_release(*slot);
    *slot = object;
}
static void *host_or_null(uint32_t guest) { return guest ? void_com_host(guest) : NULL; }
#define bind_ref d3d_ref_set
#define DEV (&device)
/* PRODUCTION_CONSUMERS */
#define RHI_BUFFER_HOOKS
#include "rhi_buffer.inc"
#undef RHI_BUFFER_HOOKS

static void stack(unsigned count, const uint32_t *args) {
    g_esp = 0x100; g_ecx = 0x300; MEM32(g_esp) = 0xdeadbeef;
    for (unsigned i = 0; i < count; ++i) MEM32(g_esp + 4 + 4 * i) = args[i];
}
static void legacy_create(int index) {
    uint32_t sp = g_esp, out = ARG(0), size = ARG(index ? 2 : 1);
    uint32_t format = index ? (ARG(1) == 2 ? 101 : 102) : 0;
    uint32_t array = ARG(index ? 3 : 2), dynamic = ARG(index ? 4 : 3);
    uint32_t guest = d3d_buffer_create(&device, index, size, dynamic ? 0x208 : 0, format, dynamic ? 0 : 1);
    if (array) {
        assert(rhi_buffer_array_call(array, 4) == size); uint32_t initial = rhi_buffer_array_call(array, 0), out_data;
        d3d_buffer *b = void_com_host(guest);
        assert(!buffer_lock(b, 0, size, dynamic ? D3DLOCK_DISCARD : 0, &out_data));
        memcpy(GPTR(out_data), GPTR(initial), size); assert(!buffer_unlock(b)); rhi_buffer_array_call(array, 8);
    }
    MEM32(out) = guest + 4; rhi_return(sp, index ? 20 : 16, out);
}
void sub_01592D30(void) { legacy_create(1); }
void sub_01593090(void) { legacy_create(0); }
static void legacy_lock(int index) {
    uint32_t sp = g_esp, ref = ARG(0), offset = ARG(1), size = ARG(2), out;
    d3d_buffer *b = void_com_host(ref - 4);
    uint32_t flags = b->usage & D3DUSAGE_DYNAMIC ? D3DLOCK_DISCARD : !index && ARG(3) ? D3DLOCK_READONLY : 0;
    assert(!buffer_lock(b, offset, size, flags, &out)); rhi_return(sp, index ? 12 : 16, out);
}
void sub_01592BE0(void) { legacy_lock(1); }
void sub_01592F30(void) { legacy_lock(0); }
static void legacy_unlock(void) { uint32_t sp = g_esp; d3d_buffer *b = void_com_host(ARG(0) - 4); rhi_return(sp, 4, buffer_unlock(b)); }
void sub_01592C70(void) { legacy_unlock(); }
void sub_01592FD0(void) { legacy_unlock(); }
static void legacy_ref(int delta) {
    uint32_t sp = g_esp, ref = ARG(0); void_com_object *b = void_com_host(ref - 4);
    if (delta) MEM32(sp + 4) = ref - 4;
    rhi_return(sp, 4, delta > 0 ? void_com_addref(b) : delta < 0 ? void_com_release(b) : (uint32_t)b->refs);
}
void sub_0158D3D0(void) { legacy_ref(1); }
void sub_0158D3F0(void) { legacy_ref(-1); }
void sub_0158D410(void) { legacy_ref(0); }
void sub_0158D350(void) { legacy_ref(1); }
void sub_0158D370(void) { legacy_ref(-1); }
void sub_0158D390(void) { legacy_ref(0); }

typedef struct { d3d_buffer *b; uint32_t start, bytes; unsigned char expected; } reader;
static unsigned readers;
static void run_reader(void *p) {
    const reader *r = p; d3d_buffer *b = r->b;
    d3d_buffer_flush_range(b, r->start, r->start + r->bytes);
    const unsigned char *cpu = (const unsigned char *)GPTR(BUF_RT(b)->rt_shadow) + r->start;
    const unsigned char *driver = d3d_vk_active ? ((gpu_buffer *)BUF_RT(b)->vk)->data : gpu[b->gl].data;
    for (uint32_t i = 0; i < r->bytes; ++i) { assert(cpu[i] == r->expected); assert(driver[r->start + i] == r->expected); }
    ++readers;
}
static void queue_reader(d3d_buffer *b, uint32_t start, uint32_t bytes, unsigned char expected) {
    reader r = {b, start, bytes, expected}; d3d_rt_call(run_reader, &r, sizeof r); d3d_buffer_read_by(b, d3d_rt_position());
}
static void update(RhiBuffer *n, d3d_buffer *l, uint32_t offset, uint32_t size, uint32_t flags, unsigned char value) {
    uint32_t a, b; assert(!rhi_buffer_lock(n, offset, size, flags, &a)); assert(!buffer_lock(l, offset, size, flags, &b));
    uint32_t count = !size || size > n->size - offset ? n->size - offset : size;
    memset(GPTR(a), value, count); memset(GPTR(b), value, count);
    assert(n->lock_offset == offset && n->lock_size == count && n->lock_flags == flags);
    assert(!rhi_buffer_unlock(n)); assert(!buffer_unlock(l));
}
static void cases(int index, int initial) {
    unsigned char data[12288]; memset(data, 0x25, sizeof data);
    uint32_t format = index ? 102 : 0;
    RhiBuffer *n = rhi_buffer_create(&device, index, sizeof data, 0x208, format, 0, initial ? data : NULL, initial ? sizeof data : 0);
    assert(n && ((d3d_buffer *)n->backend)->com.cls && MEM32(n->guest));
    uint32_t lg = d3d_buffer_create(&device, index, sizeof data, 0x208, format, 0);
    d3d_buffer *l = void_com_host(lg), *b = n->backend;
    if (initial) { uint32_t out; assert(!buffer_lock(l, 0, sizeof data, 0, &out)); memcpy(GPTR(out), data, sizeof data); assert(!buffer_unlock(l)); }
    else update(n, l, 0, 0, 0, 0x25);
    assert(rhi_buffer_find(n->guest) == n && rhi_buffer_find(n->guest + 4) == n);
    assert(rhi_buffer_resolve(n->guest) == b && rhi_buffer_resolve(lg) == l);
    assert(rhi_buffer_compare(n, lg + 4)); drain();
    uint64_t previous_mismatches = buffer_counts.mismatches;
    ++n->size; assert(!rhi_buffer_compare(n, lg + 4)); --n->size;
    n->usage ^= 1; assert(!rhi_buffer_compare(n, lg + 4)); n->usage ^= 1;
    ((uint8_t *)GPTR(b->shadow))[0] ^= 1;
    assert(!rhi_buffer_compare(n, lg + 4)); ((uint8_t *)GPTR(b->shadow))[0] ^= 1;
    assert(!rhi_buffer_compare_lock(lg + 4, 16, 8, 0, l->shadow + 17));
    assert(buffer_counts.mismatches == previous_mismatches + 4);
    uint32_t old_shadow = b->shadow; unsigned old_waits = waits;
    queue_reader(b, 0, 32, 0x25); queue_reader(l, 0, 32, 0x25);
    update(n, l, 64, 32, D3DLOCK_DISCARD, 0x51);
    if (threaded) {
        assert(b->shadow != old_shadow); assert(((uint8_t *)GPTR(old_shadow))[0] == 0x25);
        assert(!shadow_collect(sizeof data)); /* last queued reader has not retired */
    }
    assert(waits == old_waits); queue_reader(b, 64, 32, 0x51); queue_reader(l, 64, 32, 0x51); drain(); shadow_collect(0);
    update(n, l, 0, 0, D3DLOCK_DISCARD, 0x26); drain();
    queue_reader(b, 0, 32, 0x26); queue_reader(l, 0, 32, 0x26);
    old_shadow = b->shadow; old_waits = waits;
    update(n, l, 64, 32, D3DLOCK_NOOVERWRITE, 0x52);
    assert(b->shadow == old_shadow && waits == old_waits);
    queue_reader(b, 64, 32, 0x52); queue_reader(l, 64, 32, 0x52); drain(); assert(rhi_buffer_compare(n, lg + 4));
    queue_reader(b, 0, 32, 0x26); queue_reader(l, 0, 32, 0x26);
    old_waits = waits; update(n, l, 64, 32, 0, 0x53); if (threaded) assert(waits > old_waits); drain();
    uint32_t out = 0xfeed; assert(rhi_buffer_lock(n, n->size + 1, 8, 0, &out) == D3DERR_INVALIDCALL && out == 0xfeed);
    assert(!rhi_buffer_lock(n, n->size - 16, UINT32_MAX, 0, &out) && n->lock_size == 16); assert(!rhi_buffer_unlock(n)); drain();
    assert(rhi_buffer_unlock(n) == D3DERR_INVALIDCALL);
    /* Sparse whole locks retain pages not consumed by an earlier small draw. */
    update(n, l, 0, 0, D3DLOCK_NOOVERWRITE, 0x64);
    queue_reader(b, 0, 32, 0x64); queue_reader(l, 0, 32, 0x64); drain();
    assert(b->dirty_page_count == 3 && l->dirty_page_count == 3);
    queue_reader(b, 8192, 32, 0x64); queue_reader(l, 8192, 32, 0x64); drain();
    assert(b->dirty_page_count == 3 && l->dirty_page_count == 3);
    /* Unchanged native binding performs no COM calls or ownership changes. */
    void *slot = NULL; unsigned before = com_calls;
    rhi_buffer_ref_set(&slot, b); assert(rhi_buffer_refcount(n) == 2);
    for (unsigned i = 0; i < 100000; ++i) rhi_buffer_ref_set(&slot, b);
    rhi_buffer_ref_set(&slot, NULL); assert(rhi_buffer_refcount(n) == 1 && com_calls == before);
    queue_reader(b, 4096, 32, 0x64); queue_reader(l, 4096, 32, 0x64);
    RhiHandle handle = n->handle; uint32_t guest = n->guest;
    assert(!rhi_buffer_release(n)); assert(!rhi_buffer_find(guest) && !rhi_buffer_find(guest + 4));
    token_reuse = guest;
    RhiBuffer *replacement = rhi_buffer_create(&device, index, 64, 0, format, 1, NULL, 0);
    assert(replacement && replacement->guest == guest && replacement->handle != handle);
    assert(rhi_buffer_find(guest + 4) == replacement);
    assert(rhi_buffer_resolve(guest) == replacement->backend);
    void_com_release(&l->com); drain(); shadow_collect(0);
    if (d3d_vk_active) assert(deferred_gpu >= 2);
    gpu_fence();
    assert(!rhi_buffer_release(replacement)); drain(); shadow_collect(0); gpu_fence();
}
static void consumers(void) {
    unsigned char data[64]; memset(data, 7, sizeof data);
    RhiBuffer *v = rhi_buffer_create(&device, 0, 64, 0, 0, 1, data, 64);
    RhiBuffer *i = rhi_buffer_create(&device, 1, 64, 0, 101, 1, data, 64);
    unsigned before = com_calls;
    assert(!api_set_stream_source(&device, 0, v->guest, 4, 16));
    assert(!api_set_indices(&device, i->guest));
    assert(rhi_buffer_refcount(v) == 2 && rhi_buffer_refcount(i) == 2 && !api_set_stream_source_freq(&device, 0, 1));
    uint32_t writes = state_writes;
    for (unsigned n = 0; n < 100000; ++n) {
        assert(!api_set_stream_source(&device, 0, v->guest, 4, 16));
        assert(!api_set_indices(&device, i->guest));
    }
    assert(com_calls == before && state_writes == writes);
    uint32_t va[] = {0, 0, 0x400, 0x404, 0x408}; stack(5, va); dev_GetStreamSource();
    assert(MEM32(0x400) == v->guest && MEM32(0x404) == 4 && MEM32(0x408) == 16 && rhi_buffer_refcount(v) == 3);
    rhi_buffer_object_release(v->backend);
    uint32_t ia[] = {0, 0x400}; stack(2, ia); dev_GetIndices();
    assert(MEM32(0x400) == i->guest && rhi_buffer_refcount(i) == 3); rhi_buffer_object_release(i->backend);
    d3d_stateblock recording = {0}; device.recording = &recording;
    assert(!api_set_stream_source(&device, 1, v->guest, 0, 16)); assert(!api_set_indices(&device, i->guest));
    assert(rhi_buffer_refcount(v) == 3 && rhi_buffer_refcount(i) == 3 && recording.rec_stream[1] == 2 && recording.rec_indices);
    device.recording = NULL;
    d3d_state_release(&recording.state); assert(rhi_buffer_refcount(v) == 2 && rhi_buffer_refcount(i) == 2);
    queue_reader(v->backend, 0, 16, 7); queue_reader(i->backend, 0, 16, 7);
    unbind_up_stream(&device); assert(rhi_buffer_refcount(v) == 1 && !device.st.streams[0]);
    assert(!api_set_indices(&device, 0) && rhi_buffer_refcount(i) == 1);
    /* The actual stream-source setter must miss the retired slot identity when
     * a freed guest address is immediately reused for another native buffer. */
    RhiBuffer *old_slot = rhi_buffer_create(&device, 0, 64, 0, 0, 1, data, 64);
    assert(old_slot && !api_set_stream_source(&device, 2, old_slot->guest, 0, 16));
    uint32_t recycled_guest = old_slot->guest;
    assert(device.st.streams[2] == old_slot->backend);
    assert(!api_set_stream_source(&device, 2, 0, 0, 0));
    assert(!rhi_buffer_release(old_slot)); drain(); shadow_collect(0); gpu_fence();
    token_reuse = recycled_guest;
    RhiBuffer *new_slot = rhi_buffer_create(&device, 0, 64, 0, 0, 1, data, 64);
    assert(new_slot && new_slot->guest == recycled_guest);
    assert(!api_set_stream_source(&device, 2, new_slot->guest, 0, 16));
    assert(device.st.streams[2] == new_slot->backend);
    assert(!api_set_stream_source(&device, 2, 0, 0, 0));
    assert(!rhi_buffer_release(new_slot)); drain(); shadow_collect(0); gpu_fence();
    assert(!rhi_buffer_release(v) && !rhi_buffer_release(i)); drain(); shadow_collect(0); gpu_fence();
    assert(com_calls == before + 4); /* two getters and two final native releases */
}
static void hooks(void) {
    MEM32(0x500) = 0x600; MEM32(0x600) = 1; MEM32(0x604) = 2; MEM32(0x608) = 3;
    memset(GPTR(0x700), 0x47, 64);
    for (int mode = 0; mode <= 2; ++mode) for (int index = 0; index <= 1; ++index) {
        rhi_mode = mode; memset(array_calls, 0, sizeof array_calls);
        const uint32_t vb[] = {0x400, 64, 0x500, 0};
        const uint32_t ib[] = {0x400, 2, 64, 0x500, 0};
        stack(index ? 5 : 4, index ? ib : vb);
        (index ? rhi_create_index_buffer : rhi_create_vertex_buffer)();
        assert(g_eax == 0x400 && g_esp == 0x100u + (index ? 24u : 20u));
        assert(array_calls[0] == (mode == 2 ? 2u : 1u) && array_calls[1] == (mode == 2 ? 2u : 1u) && array_calls[2] == 1);
        uint32_t ref = MEM32(0x400), la[] = {ref, 16, 8, 0};
        RhiBuffer *n = rhi_buffer_find(ref); assert(!!n == (mode == 1));
        if (n) assert(((uint8_t *)GPTR(((d3d_buffer *)n->backend)->shadow))[0] == 0x47);
        stack(index ? 3 : 4, la); (index ? rhi_lock_index_buffer : rhi_lock_vertex_buffer)();
        memset(GPTR(g_eax), 0x55, 8);
        if (mode == 2) { /* Model detects writes outside the declared lock. */
            RhiBuffer *c = rhi_buffer_compare_candidate(ref); d3d_buffer *b = c->backend; ((uint8_t *)GPTR(b->shadow))[0] ^= 1;
        }
        uint32_t ra[] = {ref}; stack(1, ra); (index ? rhi_unlock_index_buffer : rhi_unlock_vertex_buffer)();
        stack(1, ra); (index ? rhi_index_buffer_addref : rhi_vertex_buffer_addref)(); assert(g_eax == 2);
        stack(1, ra); (index ? rhi_index_buffer_refcount : rhi_vertex_buffer_refcount)(); assert(g_eax == 2);
        stack(1, ra); (index ? rhi_index_buffer_removeref : rhi_vertex_buffer_removeref)(); assert(g_eax == 1);
        stack(1, ra); (index ? rhi_index_buffer_removeref : rhi_vertex_buffer_removeref)(); assert(g_eax == 0);
        drain(); shadow_collect(0); gpu_fence();
    }
}
int main(void) {
    memory = mmap(NULL, 32u * 1024u * 1024u, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); assert(memory != MAP_FAILED);
    for (d3d_vk_active = 0; d3d_vk_active <= 1; ++d3d_vk_active) for (threaded = 0; threaded <= 1; ++threaded) {
        for (int index = 0; index <= 1; ++index) for (int initial = 0; initial <= 1; ++initial) cases(index, initial);
        consumers();
        hooks();
    }
    RhiRefCounters refs; rhi_refs_counters(&refs); assert(!refs.live && !refs.pending && !refs.stale && !refs.wrong_kind);
    RhiBufferCounters counts; rhi_buffer_counters(&counts);
    assert(counts.locks && counts.lock_waits && counts.bytes && counts.discards && counts.retired && counts.peak_staging);
    assert(counts.compares && counts.mismatches == 72); assert(!buffer_comparisons && !buffer_staging);
    assert(!rhi_buffer_create(&device, 1, 64, 0, 100, 1, NULL, 0));
    assert(!rhi_buffer_create(&device, 0, 64, 0, 0, 1, NULL, 1));
    rhi_buffer_trace();
    printf("RH10 buffers: native/legacy equality, lock/discard/no-overwrite, sparse pages, queue/inline, last-reader/fence retirement, reload, hooks modes 0/1/2, injected mismatch PASS (%u readers)\n", readers);
    munmap(memory, 32u * 1024u * 1024u); return 0;
}
