/* Shared buffer kernels and native ownership; included by d3d9_resource.c. */
int rhi_token_active(void);
void *rhi_token_lookup(uint32_t guest);
int rhi_token_owns(const void_com_object *object);
uint32_t rhi_token_release(void_com_object *object);
uint32_t rhi_token_publish(void_com_object *object, void_com_class *cls);
#ifndef RHI_GUEST_OBJECT_DEFINED
#define RHI_GUEST_OBJECT_DEFINED
static inline void *rhi_guest_object(uint32_t guest)
{
    /* Absent switch: one cached flag, then void_com_host. No table walk. */
    if (__builtin_expect(rhi_token_active(), 0)) {
        void *found = rhi_token_lookup(guest);
        if (found) return found;
    }
    return void_com_host(guest);
}
#endif
#ifndef RHI_BUFFER_HOOKS
static uint32_t rhi_buffer_com_release(void_com_object *object)
{
    /* Token release decrements. A non-token COM Release always enters void_com_release,
     * including the refs>1 case, so observable COM traffic stays unchanged. */
    if (rhi_token_owns(object)) return rhi_token_release(object);
    return void_com_release(object);
}
static void_com_class vbuffer_class, ibuffer_class;
typedef struct {
    d3d_buffer_rt rt;
    RhiBuffer identity;
    uint32_t offset, bytes, flags;
    uint32_t write_lo, write_hi;
    int sparse;
} rhi_buffer_storage;
#define BUFFER_STORAGE(b) ((rhi_buffer_storage *)(b))
static RhiBufferCounters buffer_counts;
static uint64_t buffer_staging;
typedef struct buffer_comparison {
    struct buffer_comparison *next;
    uint32_t guest, offset, bytes, flags;
    RhiBuffer *candidate;
    uint32_t legacy_pointer, native_pointer;
} buffer_comparison;
static buffer_comparison *buffer_comparisons;
static buffer_comparison *buffer_comparison_find(uint32_t guest)
{
    for (buffer_comparison *c = buffer_comparisons; c; c = c->next)
        if (c->guest == guest) return c;
    return NULL;
}
static void buffer_comparison_destroy(uint32_t guest)
{
    for (buffer_comparison **p = &buffer_comparisons; *p; p = &(*p)->next) {
        buffer_comparison *c = *p;
        if (c->guest != guest) continue;
        *p = c->next;
        if (c->candidate) {
            /* QA owns the CPU candidate outright, including when a legacy
             * binding performed the final release outside an RHI ref hook. */
            ((void_com_object *)c->candidate->backend)->refs = 1;
            rhi_buffer_release(c->candidate);
        }
        free(c); break;
    }
}
static void native_buffer_destroy(void_com_object *object);
static RhiBuffer *buffer_identity(void *object)
{
    void_com_object *o = object;
    return o && o->destroy == native_buffer_destroy ? &BUFFER_STORAGE(object)->identity : NULL;
}
static void buffer_staging_alloc(uint32_t size)
{
    if (__builtin_expect(rhi_trace_enabled, 0)) {
        buffer_staging += size;
        if (buffer_staging > buffer_counts.peak_staging) buffer_counts.peak_staging = buffer_staging;
    }
}
static void buffer_shadow_free(uint32_t shadow, uint32_t size)
{
    if (__builtin_expect(rhi_trace_enabled, 0)) buffer_staging -= size;
    void_gfree(shadow);
}
void rhi_buffer_counters(RhiBufferCounters *out) { *out = buffer_counts; }
void rhi_buffer_trace(void)
{
    if (!rhi_trace_enabled) return;
    void_log("[rhi-buffer] locks=%llu lock-waits=%llu bytes=%llu discards=%llu retired=%llu peak-staging=%llu compares=%llu mismatches=%llu",
        (unsigned long long)buffer_counts.locks, (unsigned long long)buffer_counts.lock_waits,
        (unsigned long long)buffer_counts.bytes, (unsigned long long)buffer_counts.discards,
        (unsigned long long)buffer_counts.retired, (unsigned long long)buffer_counts.peak_staging,
        (unsigned long long)buffer_counts.compares, (unsigned long long)buffer_counts.mismatches);
}

/* The guest copy (shadow) is what Lock returns and what the render thread
 * uploads from, at the draws that need it. It is never written under the
 * render thread: a DISCARD lock while records not yet run read the copy gets
 * a fresh one (D3D's renaming), a lock without NOOVERWRITE waits until they
 * have run, and NOOVERWRITE promises not to touch what they read. Copies the
 * render thread may still read are retired, then freed (or reused) once it is
 * past them. */
typedef struct { uint32_t shadow, size; uint64_t at; } retired_shadow;
static retired_shadow *retired;
static uint32_t retired_count, retired_cap;
static uint64_t shadow_renames, shadow_waits;

static void shadow_retire(uint32_t shadow, uint32_t size, uint64_t at)
{
    if (__builtin_expect(rhi_trace_enabled, 0)) ++buffer_counts.retired;
    if (d3d_rt_reached(at)) { buffer_shadow_free(shadow, size); return; }
    if (retired_count == retired_cap) {
        uint32_t cap = retired_cap ? retired_cap * 2 : 64;
        retired_shadow *grown = (retired_shadow *)realloc(retired, cap * sizeof *grown);
        if (!grown) { d3d_rt_wait_for(at); buffer_shadow_free(shadow, size); return; }
        retired = grown; retired_cap = cap;
    }
    retired[retired_count++] = (retired_shadow){ shadow, size, at };
}

/* Frees the retired copies the render thread is past; returns one of `size` for reuse, if asked. */
static uint32_t shadow_collect(uint32_t size)
{
    uint32_t reuse = 0;
    for (uint32_t i = 0; i < retired_count;) {
        if (!d3d_rt_reached(retired[i].at)) { ++i; continue; }
        if (!reuse && size && retired[i].size == size) reuse = retired[i].shadow;
        else buffer_shadow_free(retired[i].shadow, retired[i].size);
        retired[i] = retired[--retired_count];
    }
    return reuse;
}
void rhi_buffer_collect(void) { shadow_collect(0); }

static void run_buffer_free(void *args)
{
    d3d_buffer *b = *(d3d_buffer **)args;
    if (d3d_vk_active) d3d_vk_buffer_free(b);
    if (b->gl) { d3d_gl_forget_buffer(b->gl); glDeleteBuffers(1, &b->gl); }
    RhiBuffer *identity = buffer_identity(b);
    if (identity && identity->handle) rhi_refs_reclaim(identity->handle);
    free(b->dirty_pages);
    free(b);
}

static void buffer_destroy(void_com_object *o)
{
    RHI_TRACE_EVENT("resource", o->cls->name, "destroy", 0);
    d3d_buffer *b = (d3d_buffer *)o;
    uint32_t shadow = b->shadow, size = b->size;
    buffer_comparison_destroy(o->guest);
    rhi_shadow_retire(o->guest, b->index ? RHI_REF_INDEX : RHI_REF_VERTEX);
    d3d_rt_call(run_buffer_free, &b, sizeof b);
    if (shadow) shadow_retire(shadow, size, d3d_rt_position());
    shadow_collect(0);
}

static void run_buffer_create(void *args)
{
    d3d_buffer *b = *(d3d_buffer **)args;
    if (d3d_vk_active) { d3d_vk_buffer_create(b); return; }
    glGenBuffers(1, &b->gl);
    /* Created through the copy target, which no vertex array object records. */
    glBindBuffer(GL_COPY_WRITE_BUFFER, b->gl);
    glBufferData(GL_COPY_WRITE_BUFFER, b->size, NULL, (b->usage & D3DUSAGE_DYNAMIC) ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
}

static d3d_buffer *buffer_allocate(d3d_device *dev, int index, uint32_t length, uint32_t usage,
    uint32_t format, uint32_t pool, size_t host_bytes, int cpu_only)
{
    if (!length) return NULL;
    d3d_buffer *b = (d3d_buffer *)calloc(1, host_bytes);
    if (!b) return NULL;
    b->dev = dev; b->index = index; b->size = length; b->usage = usage; b->format = format; b->pool = pool;
    b->shadow = void_galloc(length);
    if (!b->shadow) { free(b); return 0; }
    memset(GPTR(b->shadow), 0, length);
    buffer_staging_alloc(length);
    BUF_RT(b)->rt_shadow = b->shadow;
    b->dirty_lo = 0xFFFFFFFFu;
    BUFFER_STORAGE(b)->write_lo = 0xFFFFFFFFu;
    if (!cpu_only) d3d_rt_call(run_buffer_create, &b, sizeof b);
    return b;
}

uint32_t d3d_buffer_create(d3d_device *dev, int index, uint32_t length, uint32_t usage, uint32_t format, uint32_t pool)
{
    d3d_buffer *b = buffer_allocate(dev, index, length, usage, format, pool, sizeof(rhi_buffer_storage), 0);
    if (!b) return 0;
    uint32_t guest = rhi_token_active() ? rhi_token_publish(&b->com, index ? &ibuffer_class : &vbuffer_class) : void_com_wrap(&b->com, index ? &ibuffer_class : &vbuffer_class, 0);
    b->com.destroy = buffer_destroy;
    rhi_refs_create(index ? RHI_REF_INDEX : RHI_REF_VERTEX, guest, guest + 4, b, length);
    return guest;
}

void d3d_buffer_read_by(d3d_buffer *b, uint64_t position) { BUF_RT(b)->read_at = position; }

/* A pooled allocator may Lock(0, 0, NOOVERWRITE), modify a few suballocations,
 * then unlock before drawing just one of them. Keep the unconsumed pages dirty;
 * the declared lock extent is not the number of bytes a draw needs. */
#define BUFFER_PAGE_SIZE 4096u
static void buffer_dirty_pages(d3d_buffer *b, uint32_t lo, uint32_t hi)
{
    if (!b->dirty_pages || lo >= hi) return;
    if (!lo && hi == b->size) {
        memset(b->dirty_pages, 1, b->page_count); b->dirty_page_count = b->page_count; return;
    }
    uint32_t first = lo / BUFFER_PAGE_SIZE, last = (hi - 1u) / BUFFER_PAGE_SIZE;
    for (uint32_t page = first; page <= last; ++page)
        if (!b->dirty_pages[page]) { b->dirty_pages[page] = 1; ++b->dirty_page_count; }
}

void d3d_buffer_flush_range(d3d_buffer *b, uint32_t lo, uint32_t hi);

/* Flush every pending byte when no narrower draw extent is available. */
static void buffer_flush_from(d3d_buffer *b, const void *shadow, uint32_t shadow_offset)
{
    if (b->dirty_pages) { d3d_buffer_flush_range(b, 0, b->size); return; }
    if (b->dirty_lo >= b->dirty_hi) return;
    /* Upload through the copy target: it belongs to no vertex array object,
     * so neither the bound VAO's element buffer nor its attributes change. */
    GLenum target = GL_COPY_WRITE_BUFFER;
    const uint8_t *src = (const uint8_t *)shadow + (b->dirty_lo - shadow_offset);
    uint32_t length = b->dirty_hi - b->dirty_lo;
    if (!d3d_vk_active) glBindBuffer(target, b->gl);
    if (d3d_vk_active) {
        d3d_vk_buffer_upload(b, b->dirty_lo, length, src);
    } else if (b->discard_pending) {
        /* DISCARD invalidates the whole buffer, even for a partial lock. */
        glBufferData(target, b->size, NULL, (b->usage & D3DUSAGE_DYNAMIC) ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
        glBufferSubData(target, b->dirty_lo, length, src);
    } else if (b->dirty_lo == 0 && b->dirty_hi >= b->size) {
        glBufferData(target, b->size, shadow, (b->usage & D3DUSAGE_DYNAMIC) ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
    } else if (!b->overwrite_pending) {
        /* Only D3DLOCK_NOOVERWRITE locks: the game promises not to touch what
         * queued draws read, so write without waiting for the GPU. A plain
         * glBufferSubData into a buffer in flight makes Mali copy the whole
         * buffer or stall (map: CPU-skinned segments appended draw by draw). */
        /* No GL_MAP_INVALIDATE_RANGE_BIT: with it Qualcomm's driver garbles bytes outside the range that queued draws still read (The Sims 2, Adreno 650/735, 2026-11-22; wiki note 23). */
        void *dst = glMapBufferRange(target, b->dirty_lo, length,
            GL_MAP_WRITE_BIT | GL_MAP_UNSYNCHRONIZED_BIT);
        if (dst) {
            memcpy(dst, src, length);
            glUnmapBuffer(target);
        } else {
            glBufferSubData(target, b->dirty_lo, length, src);
        }
    } else {
        glBufferSubData(target, b->dirty_lo, length, src);
    }
    b->dirty_lo = 0xFFFFFFFFu;
    b->dirty_hi = 0;
    b->discard_pending = 0;
    b->overwrite_pending = 0;
}

void d3d_buffer_flush(d3d_buffer *b)
{ buffer_flush_from(b, GPTR(BUF_RT(b)->rt_shadow), 0); }

void d3d_buffer_flush_range(d3d_buffer *b, uint32_t lo, uint32_t hi)
{
    if (hi > b->size) hi = b->size;
    if (!b->dirty_pages) {
        if (lo < b->dirty_lo) lo = b->dirty_lo;
        if (hi > b->dirty_hi) hi = b->dirty_hi;
        if (lo >= hi) return;
    } else if (lo >= hi || !b->dirty_page_count) return;
    if (!d3d_vk_active) glBindBuffer(GL_COPY_WRITE_BUFFER, b->gl);
    if (b->discard_pending) {
        if (!d3d_vk_active)
            glBufferData(GL_COPY_WRITE_BUFFER, b->size, NULL,
                (b->usage & D3DUSAGE_DYNAMIC) ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
        b->discard_pending = 0;
    }
    if (!b->dirty_pages) {
        const void *src = (const uint8_t *)GPTR(BUF_RT(b)->rt_shadow) + lo;
        if (d3d_vk_active) d3d_vk_buffer_upload(b, lo, hi - lo, src);
        else glBufferSubData(GL_COPY_WRITE_BUFFER, lo, hi - lo, src);
        /* A middle slice leaves both sides dirty. Keeping the enclosing span
         * is conservative and never broadens the CPU read of a later draw. */
        if (lo == b->dirty_lo && hi == b->dirty_hi) {
            b->dirty_lo = 0xFFFFFFFFu; b->dirty_hi = 0; b->overwrite_pending = 0;
        }
        return;
    }
    uint32_t page = lo / BUFFER_PAGE_SIZE, end = (hi - 1u) / BUFFER_PAGE_SIZE + 1u;
    while (page < end) {
        if (!b->dirty_pages[page]) { ++page; continue; }
        uint32_t start = page * BUFFER_PAGE_SIZE;
        uint32_t stop = b->size - start < BUFFER_PAGE_SIZE ? b->size : start + BUFFER_PAGE_SIZE;
        if (lo <= start && hi >= stop) { b->dirty_pages[page] = 0; --b->dirty_page_count; }
        if (start < lo) start = lo;
        if (stop > hi) stop = hi;
        ++page;
        /* Never expand a queued CPU read into a disjoint NOOVERWRITE lock.
         * Partially consumed pages remain dirty for their unconsumed bytes. */
        const void *src = (const uint8_t *)GPTR(BUF_RT(b)->rt_shadow) + start;
        if (d3d_vk_active) d3d_vk_buffer_upload(b, start, stop - start, src);
        else glBufferSubData(GL_COPY_WRITE_BUFFER, start, stop - start, src);
    }
    if (!b->dirty_page_count) {
        b->dirty_lo = 0xFFFFFFFFu; b->dirty_hi = 0; b->overwrite_pending = 0;
    }
}

#define BUF ((d3d_buffer *)rhi_guest_object(THIS_))
COM_METHOD(buf, QueryInterface, 3)
{
    d3d_buffer *b = BUF;
    if (void_guid_equal(ARG(1), b->index ? IID_IDirect3DIndexBuffer9 : IID_IDirect3DVertexBuffer9) ||
        void_guid_equal(ARG(1), IID_IDirect3DResource9) || void_guid_equal(ARG(1), IID_IUnknown)) {
        void_com_addref(&b->com); MEM32(ARG(2)) = THIS_; return 0;
    }
    MEM32(ARG(2)) = 0;
    return E_NOINTERFACE_;
}
COM_METHOD(buf, AddRef, 1) { return void_com_addref(&BUF->com); }
COM_METHOD(buf, Release, 1) { return rhi_buffer_com_release(&BUF->com); }
COM_METHOD(buf, GetDevice, 2) { d3d_buffer *b = BUF; void_com_addref(&b->dev->com); MEM32(ARG(1)) = b->dev->com.guest; return D3D_OK; }
COM_METHOD(buf, SetPrivateData, 5) { return D3D_OK; }
COM_METHOD(buf, GetPrivateData, 4) { return D3DERR_NOTFOUND; }
COM_METHOD(buf, FreePrivateData, 2) { return D3D_OK; }
COM_METHOD(buf, SetPriority, 2) { return 0; }
COM_METHOD(buf, GetPriority, 1) { return 0; }
COM_METHOD(buf, PreLoad, 1) { return 0; }
COM_METHOD(buf, GetType, 1) { return BUF->index ? D3DRTYPE_INDEXBUFFER : D3DRTYPE_VERTEXBUFFER; }

/* The lock's bookkeeping, on the render thread, in order with the draws: what
 * becomes dirty, and (fresh) the copy its records read from here on. */
typedef struct { d3d_buffer *b; uint32_t offset, size, flags, fresh; } lock_args;

static void run_buffer_lock(void *args)
{
    const lock_args *a = (const lock_args *)args;
    d3d_buffer *b = a->b;
    uint32_t offset = a->offset, size = a->size, flags = a->flags;
    if (a->fresh) BUF_RT(b)->rt_shadow = a->fresh;
    ++BUF_RT(b)->rt_locks;
    if (!(flags & D3DLOCK_READONLY)) {
        b->bounds_count = 0;
        if (!b->dirty_pages && !offset && size == b->size && (flags & D3DLOCK_NOOVERWRITE)) {
            uint32_t pages = b->size / BUFFER_PAGE_SIZE + (b->size % BUFFER_PAGE_SIZE != 0);
            b->dirty_pages = (uint8_t *)calloc(pages, 1);
            if (!b->dirty_pages) void_fatal("Buffer dirty-page allocation failed");
            if (b->dirty_pages) {
                b->page_count = pages;
                buffer_dirty_pages(b, b->dirty_lo, b->dirty_hi);
            }
        }
        if (offset < b->dirty_lo) b->dirty_lo = offset;
        if (offset + size > b->dirty_hi) b->dirty_hi = offset + size;
        if (flags & D3DLOCK_DISCARD) {
            b->discard_pending = 1;
            /* Bytes outside a DISCARD lock are undefined. Restoring the CPU
             * shadow on a later draw is one valid choice for those bytes. */
            buffer_dirty_pages(b, 0, b->size);
        }
        else if (!(flags & D3DLOCK_NOOVERWRITE)) b->overwrite_pending = 1;
        buffer_dirty_pages(b, offset, offset + size);
    }
}

static uint32_t buffer_lock(d3d_buffer *b, uint32_t offset, uint32_t size, uint32_t flags, uint32_t *out)
{
    if (!out || offset >= b->size) return D3DERR_INVALIDCALL;
    if (!size || size > b->size - offset) size = b->size - offset;
    if (__builtin_expect(rhi_trace_enabled, 0)) {
        ++buffer_counts.locks;
        buffer_counts.bytes += size;
        buffer_counts.discards += !!(flags & D3DLOCK_DISCARD);
    }
    uint32_t fresh = 0, old = 0;
    if (!(flags & D3DLOCK_READONLY) && !d3d_rt_reached(BUF_RT(b)->read_at)) {
        if ((flags & D3DLOCK_DISCARD) && !b->locks) {
            fresh = shadow_collect(b->size);
            if (!fresh) { fresh = void_galloc(b->size); if (fresh) buffer_staging_alloc(b->size); }
            if (fresh) { old = b->shadow; b->shadow = fresh; ++shadow_renames; }
        }
        if (!fresh && (!(flags & D3DLOCK_NOOVERWRITE) || (flags & D3DLOCK_DISCARD))) {
            ++shadow_waits;
            if (__builtin_expect(rhi_trace_enabled, 0)) ++buffer_counts.lock_waits;
            d3d_rt_wait_for(BUF_RT(b)->read_at);
        }
    }
    lock_args a = { b, offset, size, flags, fresh };
    RhiBuffer *identity = buffer_identity(b);
    if (identity && identity->cpu_only) run_buffer_lock(&a);
    else d3d_rt_call(run_buffer_lock, &a, sizeof a);
    if (old) shadow_retire(old, b->size, d3d_rt_position());
    ++b->locks;
    BUFFER_STORAGE(b)->offset = offset;
    BUFFER_STORAGE(b)->bytes = size;
    BUFFER_STORAGE(b)->flags = flags;
    if (!(flags & D3DLOCK_READONLY)) {
        if (offset < BUFFER_STORAGE(b)->write_lo) BUFFER_STORAGE(b)->write_lo = offset;
        if (offset + size > BUFFER_STORAGE(b)->write_hi) BUFFER_STORAGE(b)->write_hi = offset + size;
    }
    if (!offset && size == b->size && (flags & D3DLOCK_NOOVERWRITE) && !(flags & D3DLOCK_READONLY))
        BUFFER_STORAGE(b)->sparse = 1;
    *out = b->shadow + offset;
    return D3D_OK;
}
COM_METHOD(buf, Lock, 5)
{ return buffer_lock(BUF, ARG(1), ARG(2), ARG(4), (uint32_t *)GPTR(ARG(3))); }

typedef struct { d3d_buffer *b; void *snapshot; uint32_t offset; } unlock_args;
static void run_buffer_unlock(void *args)
{
    const unlock_args *a = args;
    d3d_buffer *b = a->b;
    if (--BUF_RT(b)->rt_locks == 0 && !b->dirty_pages && !(d3d_vk_active && d3d_vk_stream_buffer(b)))
        buffer_flush_from(b, a->snapshot ? a->snapshot : GPTR(BUF_RT(b)->rt_shadow), a->offset);
    free(a->snapshot);
}

static uint32_t buffer_unlock(d3d_buffer *b)
{
    if (!b->locks) return D3DERR_INVALIDCALL;
    --b->locks;
    RhiBuffer *identity = buffer_identity(b);
    if (identity && identity->cpu_only) { --BUF_RT(b)->rt_locks; return D3D_OK; }
    unlock_args a = { b, NULL, 0 };
    rhi_buffer_storage *storage = BUFFER_STORAGE(b);
    if (!b->locks && storage->write_lo < storage->write_hi && !storage->sparse &&
        !(d3d_vk_active && (b->usage & D3DUSAGE_DYNAMIC))) {
        /* The later upload may read beyond the previous draw. Freeze its CPU
         * input before returning, so a valid disjoint NOOVERWRITE cannot race it. */
        a.offset = storage->write_lo;
        a.snapshot = malloc(storage->write_hi - a.offset);
        if (!a.snapshot) void_fatal("Buffer upload snapshot allocation failed");
        memcpy(a.snapshot, (const uint8_t *)GPTR(b->shadow) + a.offset, storage->write_hi - a.offset);
    }
    if (!b->locks) { storage->write_lo = 0xFFFFFFFFu; storage->write_hi = 0; }
    d3d_rt_call(run_buffer_unlock, &a, sizeof a);
    BUF_RT(b)->read_at = d3d_rt_position();     /* the flush reads the copy */
    return D3D_OK;
}

COM_METHOD(buf, Unlock, 1) { return buffer_unlock(BUF); }

COM_METHOD(buf, GetDesc, 2)
{
    d3d_buffer *b = BUF;
    uint32_t d = ARG(1);
    MEM32(d) = b->index ? b->format : 100u;          /* D3DFMT_VERTEXDATA */
    MEM32(d + 4) = b->index ? D3DRTYPE_INDEXBUFFER : D3DRTYPE_VERTEXBUFFER;
    MEM32(d + 8) = b->usage; MEM32(d + 12) = b->pool; MEM32(d + 16) = b->size;
    if (!b->index) MEM32(d + 20) = b->format;          /* FVF */
    return D3D_OK;
}

static const void_fn buffer_methods[] = {
    buf_QueryInterface, buf_AddRef, buf_Release, buf_GetDevice, buf_SetPrivateData, buf_GetPrivateData,
    buf_FreePrivateData, buf_SetPriority, buf_GetPriority, buf_PreLoad, buf_GetType, buf_Lock, buf_Unlock, buf_GetDesc,
};
static void_com_class vbuffer_class = { "IDirect3DVertexBuffer9", 14, buffer_methods, 0 };
static void_com_class ibuffer_class = { "IDirect3DIndexBuffer9", 14, buffer_methods, 0 };


/* Native buffers retain a compatible COM header for getters and fallback guest
 * consumers. Hot RHI borrows still use the typed alias cache directly. */
static RhiBuffer *buffer_create_native(d3d_device *dev, int index, uint32_t size, uint32_t usage,
    uint32_t format, uint32_t pool, const void *initial, uint32_t initial_bytes, int cpu_only)
{
    if (!size || (index && format != 101 && format != 102) ||
        (initial ? initial_bytes != size : initial_bytes != 0)) return NULL;
    d3d_buffer *b = buffer_allocate(dev, index, size, usage, format, pool, sizeof(rhi_buffer_storage), cpu_only);
    if (!b) return NULL;
    uint32_t guest = rhi_token_active() ? rhi_token_publish(&b->com, index ? &ibuffer_class : &vbuffer_class) : void_com_wrap(&b->com, index ? &ibuffer_class : &vbuffer_class, 0);
    RhiBuffer *identity = &BUFFER_STORAGE(b)->identity;
    *identity = (RhiBuffer){ .guest = guest, .size = size, .usage = usage,
        .format = format, .pool = pool, .index_width = index ? (format == 102 ? 4u : 2u) : 0,
        .backend = b, .cpu_only = cpu_only };
    b->com.destroy = native_buffer_destroy;
    if (!cpu_only) rhi_buffer_register(identity);
    if (initial) {
        uint32_t out = 0;
        if (rhi_buffer_lock(identity, 0, size, (usage & D3DUSAGE_DYNAMIC) ? D3DLOCK_DISCARD : 0, &out))
            void_fatal("RHI buffer initial lock failed");
        memcpy(GPTR(out), initial, size);
        rhi_buffer_unlock(identity);
    }
    return identity;
}
RhiBuffer *rhi_buffer_create(d3d_device *dev, int index, uint32_t size, uint32_t usage,
    uint32_t format, uint32_t pool, const void *initial, uint32_t initial_bytes)
{ return buffer_create_native(dev, index, size, usage, format, pool, initial, initial_bytes, 0); }
RhiBuffer *rhi_buffer_create_cpu(d3d_device *dev, int index, uint32_t size, uint32_t usage,
    uint32_t format, uint32_t pool, const void *initial, uint32_t initial_bytes)
{ return buffer_create_native(dev, index, size, usage, format, pool, initial, initial_bytes, 1); }
static void native_buffer_destroy(void_com_object *object)
{
    d3d_buffer *b = (d3d_buffer *)object;
    RhiBuffer *identity = buffer_identity(b);
    uint32_t shadow = b->shadow, size = b->size;
    if (identity->cpu_only) {
        for (buffer_comparison *c = buffer_comparisons; c; c = c->next)
            if (c->candidate == identity) c->candidate = NULL;
        free(b->dirty_pages); buffer_shadow_free(shadow, size); free(b); return;
    }
    rhi_refs_retire(identity->guest, b->index ? RHI_REF_INDEX : RHI_REF_VERTEX);
    d3d_rt_call(run_buffer_free, &b, sizeof b);
    if (shadow) shadow_retire(shadow, size, d3d_rt_position());
    shadow_collect(0);
}
uint32_t rhi_buffer_refcount(const RhiBuffer *identity)
{ return (uint32_t)((d3d_buffer *)identity->backend)->com.refs; }
uint32_t rhi_buffer_release(RhiBuffer *identity)
{
    void_com_object *o = identity->backend;
    /* The final release uses COM's unregister/cache eviction before freeing the
     * guest address. All entry points share o->refs, including fallback calls.
     * refs>1 stays a plain decrement: native rebinds must not look like COM traffic. */
    if (rhi_token_owns(o)) return rhi_token_release(o);
    return o->refs > 1 ? (uint32_t)--o->refs : void_com_release(o);
}
uint32_t rhi_buffer_ref_change(RhiBuffer *identity, int delta)
{
    if (delta < 0) return rhi_buffer_release(identity);
    void_com_object *o = identity->backend;
    return delta > 0 ? (uint32_t)++o->refs : (uint32_t)o->refs;
}
uint32_t rhi_buffer_lock(RhiBuffer *identity, uint32_t offset, uint32_t size, uint32_t flags, uint32_t *out)
{
    uint32_t result = buffer_lock(identity->backend, offset, size, flags, out);
    if (result == D3D_OK) {
        identity->lock_offset = offset;
        identity->lock_size = !size || size > identity->size - offset ? identity->size - offset : size;
        identity->lock_flags = flags;
    }
    return result;
}
uint32_t rhi_buffer_unlock(RhiBuffer *identity) { return buffer_unlock(identity->backend); }
void *rhi_buffer_resolve(uint32_t guest)
{
    RhiBuffer *identity = rhi_buffer_find(guest);
    return identity ? identity->backend : guest ? rhi_guest_object(guest) : NULL;
}
void *rhi_buffer_resolve_slot(unsigned slot, uint32_t guest)
{
    RhiBuffer *identity = rhi_buffer_find_slot(slot, guest);
    return identity ? identity->backend : guest ? rhi_guest_object(guest) : NULL;
}
uint32_t rhi_buffer_object_addref(void *object)
{
    RhiBuffer *identity = buffer_identity(object);
    return identity ? rhi_buffer_ref_change(identity, 1) : void_com_addref(object);
}
uint32_t rhi_buffer_object_release(void *object)
{
    RhiBuffer *identity = buffer_identity(object);
    return identity ? rhi_buffer_release(identity) : rhi_buffer_com_release(object);
}
void rhi_buffer_ref_set(void **slot, void *object)
{
    if (*slot == object) return;
    if (object) rhi_buffer_object_addref(object);
    if (*slot) rhi_buffer_object_release(*slot);
    *slot = object;
}
int rhi_buffer_bindings_unlocked(const d3d_device *d, int indexed)
{
    for (unsigned i = 0; i < 16; ++i)
        if (d->st.streams[i] && ((const d3d_buffer *)d->st.streams[i])->locks) return 0;
    return !indexed || !d->st.indices || !((const d3d_buffer *)d->st.indices)->locks;
}
static int buffer_compared(int equal)
{
    if (__builtin_expect(rhi_trace_enabled, 0)) ++buffer_counts.compares;
    if (!equal) ++buffer_counts.mismatches; /* available in compare mode even with tracing off */
    return equal;
}
int rhi_buffer_compare(RhiBuffer *candidate, uint32_t legacy_ref)
{
    d3d_buffer *b = legacy_ref ? rhi_guest_object(legacy_ref - 4) : NULL;
    d3d_buffer *native = candidate ? candidate->backend : NULL;
    return buffer_compared(b && candidate && native && b->size == candidate->size &&
        native->size == candidate->size &&
        b->usage == candidate->usage && b->format == candidate->format && b->pool == candidate->pool &&
        native->usage == candidate->usage && native->format == candidate->format && native->pool == candidate->pool &&
        native->index == b->index &&
        candidate->index_width == (b->index ? (b->format == 102 ? 4u : 2u) : 0u) &&
        !memcmp(GPTR(b->shadow), GPTR(native->shadow), b->size));
}
RhiBuffer *rhi_buffer_compare_candidate(uint32_t legacy_ref)
{
    buffer_comparison *c = legacy_ref ? buffer_comparison_find(legacy_ref - 4) : NULL;
    return c ? c->candidate : NULL;
}
void rhi_buffer_compare_returned(uint32_t legacy_ref, uint32_t returned)
{
    buffer_comparison *c = buffer_comparison_find(legacy_ref - 4);
    if (c) c->native_pointer = returned;
}
void rhi_buffer_compare_result(uint32_t native, uint32_t legacy)
{ buffer_compared(native == legacy); }
void rhi_buffer_compare_ref(uint32_t legacy_ref, uint32_t before)
{
    buffer_comparison *c = buffer_comparison_find(legacy_ref - 4);
    RhiBuffer *candidate = c->candidate;
    /* Bindings/getters can change the live COM count outside an RHI ref hook.
     * Use that pre-state, then execute the very same native ref transition. */
    ((void_com_object *)candidate->backend)->refs = (int)before;
}
uint32_t rhi_buffer_compare_ref_actual(uint32_t legacy_ref)
{
    RhiBuffer *candidate = rhi_buffer_compare_candidate(legacy_ref);
    uint32_t refs = candidate ? rhi_buffer_refcount(candidate) : 0;
    if (candidate) buffer_compared(refs != 0); /* zero must execute retirement */
    return refs;
}
void rhi_buffer_compare_attach(uint32_t legacy_ref, RhiBuffer *candidate, uint32_t native_ref)
{
    if (!legacy_ref || !candidate) { buffer_compared(0); return; }
    buffer_comparison_destroy(legacy_ref - 4);
    buffer_comparison *c = calloc(1, sizeof *c);
    if (!c) void_fatal("RHI compare buffer allocation failed");
    c->guest = legacy_ref - 4; c->candidate = candidate;
    c->next = buffer_comparisons; buffer_comparisons = c;
    d3d_buffer *b = rhi_guest_object(legacy_ref - 4);
    buffer_compared(native_ref - candidate->guest == legacy_ref - b->com.guest && MEM32(candidate->guest));
    rhi_buffer_compare(candidate, legacy_ref);
}
int rhi_buffer_compare_lock(uint32_t legacy_ref, uint32_t offset, uint32_t size,
    uint32_t flags, uint32_t returned)
{
    d3d_buffer *b = legacy_ref ? rhi_guest_object(legacy_ref - 4) : NULL;
    if (!b || offset >= b->size) return buffer_compared(!returned);
    uint32_t normalized = !size || size > b->size - offset ? b->size - offset : size;
    buffer_comparison *c = buffer_comparison_find(legacy_ref - 4);
    if (!c) return buffer_compared(returned == b->shadow + offset);
    RhiBuffer *n = c->candidate;
    c->offset = offset; c->bytes = normalized; c->flags = flags;
    c->legacy_pointer = returned;
    return buffer_compared(returned == b->shadow + offset && n &&
        c->native_pointer == ((d3d_buffer *)n->backend)->shadow + offset &&
        n->lock_offset == BUFFER_STORAGE(b)->offset &&
        n->lock_size == BUFFER_STORAGE(b)->bytes && n->lock_flags == BUFFER_STORAGE(b)->flags &&
        n->lock_offset == BUFFER_STORAGE(n->backend)->offset &&
        n->lock_size == BUFFER_STORAGE(n->backend)->bytes && n->lock_flags == BUFFER_STORAGE(n->backend)->flags &&
        n->lock_offset == offset && n->lock_size == normalized && n->lock_flags == flags);
}
/* Retained metadata-only entry for external QA callers. Runtime mode 2 attaches
 * a candidate constructed before the legacy array is consumed. */
void rhi_buffer_compare_create(uint32_t legacy_ref, int index, uint32_t size,
    uint32_t usage, uint32_t format, uint32_t pool)
{
    d3d_buffer *b = legacy_ref ? rhi_guest_object(legacy_ref - 4) : NULL;
    buffer_compared(b && b->size == size && b->index == index && b->usage == usage &&
        b->format == format && b->pool == pool);
}
void rhi_buffer_compare_unlock(uint32_t legacy_ref)
{
    buffer_comparison *c = legacy_ref ? buffer_comparison_find(legacy_ref - 4) : NULL;
    if (!c || !c->candidate) return;
    RhiBuffer *n = c->candidate;
    d3d_buffer *nb = n->backend;
    /* The guest wrote the actual native returned pointer. Transfer only the
     * legacy lock's permitted bytes; never seed the tested native from legacy. */
    if (!(c->flags & D3DLOCK_READONLY))
        memcpy(GPTR(c->legacy_pointer), (const uint8_t *)GPTR(nb->shadow) + c->offset, c->bytes);
}
void rhi_buffer_compare_completed(uint32_t legacy_ref)
{
    buffer_comparison *c = buffer_comparison_find(legacy_ref - 4);
    if (!c || !c->candidate) return;
    RhiBuffer *n = c->candidate;
    d3d_buffer *b = rhi_guest_object(legacy_ref - 4), *nb = n->backend;
    buffer_compared(nb->locks == b->locks && BUF_RT(nb)->rt_locks == nb->locks);
    if (c->flags & D3DLOCK_DISCARD)
        buffer_compared(!memcmp((const uint8_t *)GPTR(nb->shadow) + c->offset,
            (const uint8_t *)GPTR(b->shadow) + c->offset, c->bytes));
    else rhi_buffer_compare(n, legacy_ref);
}

#else /* RHI_BUFFER_HOOKS: include after rhi_native.inc in d3d9_device.c */
extern void sub_01592D30(void), sub_01592BE0(void), sub_01592C70(void);
extern void sub_01593090(void), sub_01592F30(void), sub_01592FD0(void);
extern void sub_0158D3D0(void), sub_0158D3F0(void), sub_0158D410(void);
extern void sub_0158D350(void), sub_0158D370(void), sub_0158D390(void);

static uint32_t rhi_buffer_array_call(uint32_t array, unsigned slot)
{
    g_ecx = array;
    return void_call_guest(MEM32(MEM32(array) + slot), 0, NULL, 1);
}
extern int rhi_boot_native_enabled(void);
static void rhi_create_buffer(int index, void_fn original)
{
    uint32_t sp = g_esp, rhi = g_ecx, out = ARG(0);
    /* The lifted VB and IB methods both take the resource array before the dynamic flag. */
    const unsigned size_arg = index ? 2u : 1u;
    uint32_t size = ARG(size_arg), array = ARG(size_arg + 1), dynamic = ARG(size_arg + 2);
    uint32_t format = index ? (ARG(1) == 2 ? 101u : 102u) : 0u;
    d3d_device *d = rhi_mode ? rhi_device(rhi) : NULL;
    if (!d || !size) {
        if (rhi_boot_native_enabled())
            void_fatal("[rhi-boot] Create%sBuffer cannot use legacy device: rhi=%08X out=%08X size=%u stride=%u array=%08X dynamic=%u bound=%u",
                index ? "Index" : "Vertex", rhi, out, size, index ? ARG(1) : 0, array, dynamic, !!d);
        original(); return;
    }
    uint32_t initial = 0;
    if (array) {
        if (rhi_buffer_array_call(array, 4) != size) void_fatal("RHI buffer initial array size mismatch");
        initial = rhi_buffer_array_call(array, 0);
        if (!initial) void_fatal("RHI buffer initial array is null");
    }
    RhiBuffer *b = (rhi_mode == 2 ? rhi_buffer_create_cpu : rhi_buffer_create)(d, index, size, dynamic ? 0x208u : 0,
        format, dynamic ? 0u : 1u, initial ? GPTR(initial) : NULL, initial ? size : 0);
    if (!b) void_fatal("RHI buffer allocation failed");
    if (array && rhi_mode != 2) rhi_buffer_array_call(array, 8);
    MEM32(out) = b->guest + 4;
    g_ecx = rhi;
    rhi_return(sp, index ? 20 : 16, out);
    if (rhi_mode == 2) {
        /* Capture the actual native hidden result and ABI return before the
         * original consumes its array once and overwrites that result slot. */
        uint32_t native_ref = MEM32(out), native_sp = g_esp, native_eax = g_eax;
        g_esp = sp; g_ecx = rhi;
        original();
        rhi_buffer_compare_attach(MEM32(out), b, native_ref);
        rhi_buffer_compare_result(native_sp, g_esp);
        rhi_buffer_compare_result(native_eax, g_eax);
    }
}
static void rhi_create_index_buffer(void) { rhi_create_buffer(1, sub_01592D30); }
static void rhi_create_vertex_buffer(void) { rhi_create_buffer(0, sub_01593090); }
static void rhi_lock_buffer(int index, void_fn original)
{
    uint32_t sp = g_esp, rhi = g_ecx, ref = ARG(0), offset = ARG(1), size = ARG(2);
    RhiBuffer *b = rhi_buffer_find(ref);
    RhiBuffer *candidate = rhi_mode == 2 ? rhi_buffer_compare_candidate(ref) : NULL;
    if (!b && !candidate) { original(); return; }
    if (!b) b = candidate;
    uint32_t flags = b->usage & 0x200u ? 0x2000u : !index && ARG(3) ? 0x10u : 0;
    uint32_t out = 0;
    if (rhi_buffer_lock(b, offset, size, flags, &out)) void_fatal("RHI buffer lock failed");
    rhi_return(sp, index ? 12 : 16, out);
    if (candidate) {
        uint32_t native_sp = g_esp, native_eax = g_eax;
        rhi_buffer_compare_returned(ref, native_eax);
        g_esp = sp; g_ecx = rhi;
        original();
        rhi_buffer_compare_lock(ref, offset, size, flags, g_eax);
        rhi_buffer_compare_result(native_sp, g_esp);
        g_eax = native_eax; /* guest writes the actual native pointer */
    }
}
static void rhi_lock_index_buffer(void) { rhi_lock_buffer(1, sub_01592BE0); }
static void rhi_lock_vertex_buffer(void) { rhi_lock_buffer(0, sub_01592F30); }
static void rhi_unlock_buffer(void_fn original)
{
    uint32_t sp = g_esp, rhi = g_ecx;
    uint32_t ref = ARG(0);
    RhiBuffer *b = rhi_buffer_find(ref);
    RhiBuffer *candidate = rhi_mode == 2 ? rhi_buffer_compare_candidate(ref) : NULL;
    if (!b && !candidate) { original(); return; }
    if (candidate) { b = candidate; rhi_buffer_compare_unlock(ref); }
    uint32_t result = rhi_buffer_unlock(b);
    rhi_return(sp, 4, result);
    if (candidate) {
        uint32_t native_sp = g_esp, native_eax = g_eax;
        g_esp = sp; g_ecx = rhi;
        original();
        rhi_buffer_compare_result(native_eax, g_eax);
        rhi_buffer_compare_result(native_sp, g_esp);
        rhi_buffer_compare_completed(ref);
    }
}
static void rhi_unlock_index_buffer(void) { rhi_unlock_buffer(sub_01592C70); }
static void rhi_unlock_vertex_buffer(void) { rhi_unlock_buffer(sub_01592FD0); }
static void rhi_buffer_ref(int delta, void_fn original)
{
    uint32_t sp = g_esp, rhi = g_ecx, ref = ARG(0);
    RhiBuffer *b = rhi_buffer_find(ref);
    RhiBuffer *candidate = rhi_mode == 2 ? rhi_buffer_compare_candidate(ref) : NULL;
    if (!b && !candidate) { original(); return; }
    if (candidate) {
        uint32_t before = ((void_com_object *)rhi_guest_object(ref - 4))->refs;
        rhi_buffer_compare_ref(ref, before);
        b = candidate;
    }
    uint32_t result = rhi_buffer_ref_change(b, delta);
    if (delta) MEM32(sp + 4) = ref - 4;
    rhi_return(sp, 4, result);
    if (candidate) {
        uint32_t actual = rhi_buffer_compare_ref_actual(ref);
        uint32_t native_sp = g_esp, native_eax = g_eax, native_arg = MEM32(sp + 4);
        MEM32(sp + 4) = ref;
        g_esp = sp; g_ecx = rhi;
        original();
        rhi_buffer_compare_result(native_eax, g_eax);
        rhi_buffer_compare_result(actual, g_eax);
        rhi_buffer_compare_result(native_sp, g_esp);
        rhi_buffer_compare_result(native_arg, MEM32(sp + 4));
    }
}
static void rhi_vertex_buffer_addref(void) { rhi_buffer_ref(1, sub_0158D3D0); }
static void rhi_vertex_buffer_removeref(void) { rhi_buffer_ref(-1, sub_0158D3F0); }
static void rhi_vertex_buffer_refcount(void) { rhi_buffer_ref(0, sub_0158D410); }
static void rhi_index_buffer_addref(void) { rhi_buffer_ref(1, sub_0158D350); }
static void rhi_index_buffer_removeref(void) { rhi_buffer_ref(-1, sub_0158D370); }
static void rhi_index_buffer_refcount(void) { rhi_buffer_ref(0, sub_0158D390); }
#endif
