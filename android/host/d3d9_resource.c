/* Direct3D 9 resources: surfaces, textures, buffers, vertex declarations,
 * queries, state blocks and the implicit swap chain. */
#include "d3d9_internal.h"
#define RHI_TRACE_COM
#include "rhi_trace.inc"
#include "rhi_context.h"
#include "d3d9_thread.inc"
#include "rhi_vk_api.inc"
#include "../texconv/ut3tx.h"
#include "rhi_commands.h"
#include "native_mode.inc"
#include <stdio.h>

/* RHI_TOKEN_BEGIN
 * userdata/rhi-token is read once on first use. Absent, or any mode other
 * than 1, keeps today's void_com_wrap path. A token is a 16-byte guest header
 * with no COM table index and no host pointer at +8, so void_com_host must
 * not see it. The map is process-wide: device.c releases surfaces through
 * rhi_targets.inc and must hit this table, not a second copy.
 */
static int rhi_token_ready, rhi_token_on;
static int rhi_token_mode_file(void)
{
    const char *dir = void_data_dir();
    char path[1100];
    FILE *file;
    int value, token;
    if (!dir) return 0;
    snprintf(path, sizeof path, "%s/rhi-native", dir);
    file = fopen(path, "rb");
    value = file ? fgetc(file) : '1';
    if (file) fclose(file);
    if (void_native_mode(value == '0' ? 0 : value == '2' ? 2 : 1) != 1) return 0;
    snprintf(path, sizeof path, "%s/rhi-token", dir);
    file = fopen(path, "rb");
    token = file ? fgetc(file) : 0;
    if (file) fclose(file);
    return token == '1';
}
int rhi_token_active(void)
{
    if (!rhi_token_ready) { rhi_token_ready = 1; rhi_token_on = rhi_token_mode_file(); }
    return rhi_token_on;
}
#define RHI_TOKEN_TOMB 0xFFFFFFFFu
typedef struct { uint32_t guest; void_com_object *object; } RhiTokenSlot;
static RhiTokenSlot *rhi_token_tab;
static uint32_t rhi_token_mask, rhi_token_live;
static void rhi_token_grow(void)
{
    uint32_t ncap = rhi_token_mask ? (rhi_token_mask + 1u) * 2u : 16u;
    uint32_t omask = rhi_token_mask, i, live = 0;
    RhiTokenSlot *old = rhi_token_tab;
    RhiTokenSlot *tab = (RhiTokenSlot *)calloc(ncap, sizeof *tab);
    if (!tab) void_fatal("Native token table exhausted host memory");
    rhi_token_tab = tab;
    rhi_token_mask = ncap - 1u;
    if (!old) return;
    for (i = 0; i <= omask; ++i) {
        uint32_t slot, n;
        if (!old[i].object) continue;
        slot = (old[i].guest * 2654435761u) & rhi_token_mask;
        for (n = 0; n <= rhi_token_mask && tab[slot].object; ++n) slot = (slot + 1u) & rhi_token_mask;
        tab[slot] = old[i];
        ++live;
    }
    rhi_token_live = live;
    free(old);
}
static void rhi_token_insert(uint32_t guest, void_com_object *object)
{
    uint32_t slot, n;
    if (!rhi_token_tab || rhi_token_live >= ((rhi_token_mask + 1u) >> 1)) rhi_token_grow();
    slot = (guest * 2654435761u) & rhi_token_mask;
    for (n = 0; n <= rhi_token_mask; ++n) {
        if (!rhi_token_tab[slot].object) {
            rhi_token_tab[slot].guest = guest;
            rhi_token_tab[slot].object = object;
            ++rhi_token_live;
            return;
        }
        slot = (slot + 1u) & rhi_token_mask;
    }
    rhi_token_grow();
    rhi_token_insert(guest, object);
}
static void rhi_token_unmap(uint32_t guest)
{
    uint32_t slot, n;
    if (!guest || !rhi_token_live || !rhi_token_tab) return;
    slot = (guest * 2654435761u) & rhi_token_mask;
    for (n = 0; n <= rhi_token_mask; ++n) {
        uint32_t g = rhi_token_tab[slot].guest;
        if (!g) return;
        if (g == guest && rhi_token_tab[slot].object) {
            rhi_token_tab[slot].guest = RHI_TOKEN_TOMB;
            rhi_token_tab[slot].object = NULL;
            --rhi_token_live;
            return;
        }
        slot = (slot + 1u) & rhi_token_mask;
    }
}
void *rhi_token_lookup(uint32_t guest)
{
    uint32_t slot, n;
    if (!guest || !rhi_token_live || !rhi_token_tab) return NULL;
    slot = (guest * 2654435761u) & rhi_token_mask;
    for (n = 0; n <= rhi_token_mask; ++n) {
        uint32_t g = rhi_token_tab[slot].guest;
        if (!g) return NULL;
        if (g == guest && rhi_token_tab[slot].object) return rhi_token_tab[slot].object;
        slot = (slot + 1u) & rhi_token_mask;
    }
    return NULL;
}
int rhi_token_owns(const void_com_object *object)
{
    return object && object->guest && rhi_token_lookup(object->guest) == object;
}
uint32_t rhi_token_publish(void_com_object *object, void_com_class *cls)
{
    uint32_t guest = void_galloc(16);
    if (!guest) void_fatal("Native token exhausted guest memory");
    object->cls = cls;
    object->guest = guest;
    object->refs = 1;
    memset(GPTR(guest), 0, 16);
    MEM32(guest) = void_com_vtable(cls);
    rhi_token_insert(guest, object);
    return guest;
}
uint32_t rhi_token_release(void_com_object *object)
{
    uint32_t guest;
    int refs = --object->refs;
    if (refs > 0) return (uint32_t)refs;
    guest = object->guest;
    rhi_token_unmap(guest);
    if (guest) { memset(GPTR(guest), 0, 16); void_gfree(guest); }
    if (object->destroy) object->destroy(object);
    else free(object);
    return 0;
}
#ifndef RHI_GUEST_OBJECT_DEFINED
#define RHI_GUEST_OBJECT_DEFINED
void *rhi_guest_object(uint32_t guest)
{
    if (__builtin_expect(rhi_token_active(), 0)) {
        void *found = rhi_token_lookup(guest);
        if (found) return found;
    }
    return void_com_host(guest);
}
#endif
static uint32_t rhi_publish(void_com_object *object, void_com_class *cls)
{
    return rhi_token_active() ? rhi_token_publish(object, cls) : void_com_wrap(object, cls, 0);
}
uint32_t rhi_release_object(void_com_object *object)
{
    if (__builtin_expect(rhi_token_active(), 0) && rhi_token_owns(object))
        return rhi_token_release(object);
    return void_com_release(object);
}
/* RHI_TOKEN_END */
#include "rhi_texture.inc"
#include <errno.h>
#include <time.h>

extern const utx_entry *void_texture_cache_find(uint32_t,uint32_t,uint32_t,uint32_t,const uint8_t*,uint32_t);
extern const uint8_t *void_texture_cache_raw(const utx_entry*);
extern const uint8_t *void_texture_cache_data(const utx_entry*);
extern void void_texture_cache_prefault(const uint8_t*,size_t);


/* ------------------------------------------------------------------ util */
static uint32_t mip_levels(uint32_t w, uint32_t h, uint32_t d)
{
    uint32_t n = 1, m = w > h ? w : h;
    if (d > m) m = d;
    while (m > 1) { m >>= 1; ++n; }
    return n;
}

static void level_dims(uint32_t w, uint32_t h, uint32_t level, uint32_t *lw, uint32_t *lh)
{
    *lw = w >> level; *lh = h >> level;
    if (!*lw) *lw = 1;
    if (!*lh) *lh = 1;
}

static GLenum face_target(d3d_texture *t, uint32_t face)
{
    return t->rtype == D3DRTYPE_CUBETEXTURE ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + face : t->target;
}

static __attribute__((unused)) int is_render_target_usage(uint32_t usage) { return (usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL)) != 0; }

static void apply_swizzle(GLenum target, const d3d_format *f, uint32_t usage)
{
    GLint sw[4] = { f->swizzle[0], f->swizzle[1], f->swizzle[2], f->swizzle[3] };
    if ((usage & D3DUSAGE_RENDERTARGET) && (f->d3d == 21 || f->d3d == 22 || f->d3d == 35)) {
        /* GPU-written BGRA formats are stored as RGBA. */
        sw[0] = GL_RED; sw[1] = GL_GREEN; sw[2] = GL_BLUE;
        sw[3] = f->d3d == 22 ? GL_ONE : GL_ALPHA;
    }
    glTexParameteri(target, GL_TEXTURE_SWIZZLE_R, sw[0]);
    glTexParameteri(target, GL_TEXTURE_SWIZZLE_G, sw[1]);
    glTexParameteri(target, GL_TEXTURE_SWIZZLE_B, sw[2]);
    glTexParameteri(target, GL_TEXTURE_SWIZZLE_A, sw[3]);
}

/* ================================================================ surfaces */
static void_com_class surface_class;

uint32_t d3d_wrap_surface(d3d_surface *s) { return s->com.guest; }

/* Objects the render thread may still reach through recorded calls (its
 * device's state, a draw not run yet) are freed there, after those calls; the
 * game's thread keeps guest memory and COM to itself. */
static void run_surface_free(void *args)
{
    d3d_surface *s = *(d3d_surface **)args;
    d3d_gl_forget_surface(s);
    if (d3d_vk_active) d3d_vk_surface_free(s);
    if (s->gl) { d3d_gl_forget_texture(s->gl); glDeleteTextures(1, &s->gl); }
    free(s);
}

static void surface_destroy(void_com_object *o)
{
    RHI_TRACE_EVENT("resource", o->cls->name, "destroy", 0);
    d3d_surface *s = (d3d_surface *)o;
    if (s->sysmem) void_gfree(s->sysmem);
    d3d_rt_call(run_surface_free, &s, sizeof s);
}

static void run_surface_create(void *args)
{
    d3d_surface *s = *(d3d_surface **)args;
    if (d3d_vk_active) { d3d_vk_surface_create(s); return; }
    glGenTextures(1, &s->gl);
    d3d_gl_upload_unit();
    glBindTexture(GL_TEXTURE_2D, s->gl);
    glTexStorage2D(GL_TEXTURE_2D, 1, s->fmt->internal, (GLsizei)s->width, (GLsizei)s->height);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    apply_swizzle(GL_TEXTURE_2D, s->fmt, s->usage | (s->fmt->depth ? 0 : D3DUSAGE_RENDERTARGET));
    GLenum e = glGetError();
    if (e) void_log("[d3d9] surface %ux%u format %u: GL error %04X", s->width, s->height, s->format, e);
}

d3d_surface *d3d_surface_new(d3d_device *dev, uint32_t w, uint32_t h, uint32_t format, uint32_t usage,
    uint32_t pool, uint32_t multisample)
{
    d3d_surface *s = (d3d_surface *)calloc(1, sizeof(d3d_surface_rt));
    s->dev = dev;
    s->width = w ? w : 1; s->height = h ? h : 1;
    s->format = format; s->usage = usage; s->pool = pool; s->multisample = multisample;
    s->fmt = d3d_format_find(format);
    s->pitch = s->fmt ? d3d_format_pitch(s->fmt, s->width) : s->width * 4;
    rhi_publish(&s->com, &surface_class);
    s->com.destroy = surface_destroy;
    if (pool == D3DPOOL_SYSTEMMEM || pool == D3DPOOL_SCRATCH) {
        s->sysmem = void_galloc(s->pitch * (s->fmt ? d3d_format_rows(s->fmt, s->height) : s->height));
    } else if (s->fmt && s->fmt->internal) {
        SURF_RT(s)->has_gl = 1;
        d3d_rt_call(run_surface_create, &s, sizeof s);
    }
    return s;
}

GLuint d3d_surface_gl_texture(d3d_surface *s, GLenum *target, GLint *level, GLint *layer)
{
    if (s->container) {
        *target = face_target(s->container, s->face);
        *level = (GLint)s->level;
        *layer = (GLint)s->face;
        return s->container->gl;
    }
    *target = GL_TEXTURE_2D;
    *level = 0;
    *layer = 0;
    return s->gl;
}

/* Surfaces of a texture share the texture's reference count. */
static void_com_object *refcount_owner(d3d_surface *s) { return s->container ? &s->container->com : &s->com; }
void_com_object *d3d_surface_owner(d3d_surface *s) { return refcount_owner(s); }

COM_METHOD(surf, QueryInterface, 3)
{
    d3d_surface *s = (d3d_surface *)rhi_guest_object(THIS_);
    if (void_guid_equal(ARG(1), IID_IDirect3DSurface9) || void_guid_equal(ARG(1), IID_IDirect3DResource9) ||
        void_guid_equal(ARG(1), IID_IUnknown)) {
        void_com_addref(refcount_owner(s));
        MEM32(ARG(2)) = THIS_;
        return 0;
    }
    MEM32(ARG(2)) = 0;
    return E_NOINTERFACE_;
}
COM_METHOD(surf, AddRef, 1) { return void_com_addref(refcount_owner((d3d_surface *)rhi_guest_object(THIS_))); }
COM_METHOD(surf, Release, 1) { return rhi_release_object(refcount_owner((d3d_surface *)rhi_guest_object(THIS_))); }
COM_METHOD(surf, GetDevice, 2)
{
    d3d_surface *s = (d3d_surface *)rhi_guest_object(THIS_);
    void_com_addref(&s->dev->com);
    MEM32(ARG(1)) = s->dev->com.guest;
    return D3D_OK;
}
COM_METHOD(surf, SetPrivateData, 5) { return D3D_OK; }
COM_METHOD(surf, GetPrivateData, 4) { return D3DERR_NOTFOUND; }
COM_METHOD(surf, FreePrivateData, 2) { return D3D_OK; }
COM_METHOD(surf, SetPriority, 2) { return 0; }
COM_METHOD(surf, GetPriority, 1) { return 0; }
COM_METHOD(surf, PreLoad, 1) { return 0; }
COM_METHOD(surf, GetType, 1) { return D3DRTYPE_SURFACE; }
COM_METHOD(surf, GetContainer, 3)
{
    d3d_surface *s = (d3d_surface *)rhi_guest_object(THIS_);
    if (s->container) {
        void_com_addref(&s->container->com);
        MEM32(ARG(2)) = s->container->com.guest;
    } else {
        void_com_addref(&s->dev->com);
        MEM32(ARG(2)) = s->dev->com.guest;
    }
    return D3D_OK;
}
COM_METHOD(surf, GetDesc, 2)
{
    d3d_surface *s = (d3d_surface *)rhi_guest_object(THIS_);
    uint32_t d = ARG(1);
    MEM32(d) = s->format; MEM32(d + 4) = D3DRTYPE_SURFACE; MEM32(d + 8) = s->usage; MEM32(d + 12) = s->pool;
    MEM32(d + 16) = s->multisample; MEM32(d + 20) = 0; MEM32(d + 24) = s->width; MEM32(d + 28) = s->height;
    return D3D_OK;
}

/* Guest storage that backs a lock: persistent for SYSTEMMEM/SCRATCH and
 * MANAGED textures (D3D keeps their system copy too), temporary otherwise. */
static uint32_t surface_storage(d3d_surface *s, int *persistent)
{
    *persistent = 1;
    if (s->sysmem) return s->sysmem;
    if (s->container) {
        d3d_texture *t = s->container;
        uint32_t index = s->face * t->levels + s->level;
        if (t->sysmem) {
            if (!t->sysmem[index]) t->sysmem[index] = void_galloc(s->pitch * d3d_format_rows(s->fmt, s->height));
            return t->sysmem[index];
        }
    }
    *persistent = 0;
    return void_galloc(s->pitch * d3d_format_rows(s->fmt, s->height));
}

/* Recreate a texture's GL storage for converted blocks (`native`) or for its
 * D3D format's own upload layout (NULL). Its levels' contents are refilled by
 * the caller; samplers are separate objects, so only the name changes. */
typedef struct { d3d_texture *t; const d3d_native_format *native; } storage_args;

static void run_set_storage(void *args)
{
    const storage_args *a = (const storage_args *)args;
    d3d_texture *t = a->t;
    const d3d_native_format *native = a->native;
    if (d3d_vk_active) { TEX_RT(t)->rt_native = native; d3d_vk_texture_create(t); return; }
    GLuint old = t->gl;
    glGenTextures(1, &t->gl);
    d3d_gl_upload_unit();
    glBindTexture(t->target, t->gl);
    glTexStorage2D(t->target, (GLsizei)t->levels, native ? native->internal : t->fmt->internal, (GLsizei)t->width,
                   (GLsizei)t->height);
    glTexParameteri(t->target, GL_TEXTURE_MAX_LEVEL, (GLint)t->levels - 1);
    apply_swizzle(t->target, t->fmt, t->usage);
    d3d_gl_forget_texture(old);
    glDeleteTextures(1, &old);
    GLenum e = glGetError();
    if (e) void_log("[d3d9] texture %ux%u storage %.4s: GL error %04X", t->width, t->height,
                    native ? (const char *)&native->fourcc : "dxt", e);
    TEX_RT(t)->rt_native = native;
}

static void texture_set_storage(d3d_texture *t, const d3d_native_format *native)
{
    if (t->native == native) return;
    if (!TEX_RT(t)->has_gl) { t->native = native; return; }     /* a system copy only remembers it */
    if (t->target != GL_TEXTURE_2D && t->target != GL_TEXTURE_CUBE_MAP) return;
    storage_args a = { t, native };
    d3d_rt_call(run_set_storage, &a, sizeof a);
    t->native = native;
    t->native_lock_logged = 0;
}

static void texture_expect_cache(d3d_texture *t, uint32_t face, const utx_entry *entry,
    const d3d_native_format *native);
enum { TEXTURE_RECORD_TRACE = 1, TEXTURE_RECORD_CHECK = 2 };
static inline void texture_upload_raw_record(d3d_texture *t, uint32_t face, uint32_t level,
    uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint8_t *data, uint32_t pitch, int record);

static void texture_cache_restore(d3d_texture *t)
{
    const utx_entry *saved[6];memcpy(saved,t->cached_faces,sizeof saved);
    /* Fault each original mip before changing storage or queuing uploads. */
    for(int face=0;face<t->faces;face++)if(saved[face]) {
        const uint8_t *raw=void_texture_cache_raw(saved[face]);
        for(uint32_t level=0;level<t->levels;level++) {
            uint32_t w,h;level_dims(t->width,t->height,level,&w,&h);
            size_t bytes=(size_t)utx_level_size(t->format,w,h);
            void_texture_cache_prefault(raw,bytes);raw+=bytes;
        }
    }
    t->cache_active=0;t->cache_disabled=1;memset(t->cached_faces,0,sizeof t->cached_faces);
    texture_set_storage(t,NULL);
    for(int face=0;face<t->faces;face++)if(saved[face]) {
        const uint8_t *raw=void_texture_cache_raw(saved[face]);
        if (texture_mode) ((RhiTexture *)t)->raw_faces |= 1u << face;
        if (texture_upload_comparison == 2) texture_expect_cache(t, (uint32_t)face, saved[face], NULL);
        for(uint32_t level=0;level<t->levels;level++) {
            uint32_t w,h;level_dims(t->width,t->height,level,&w,&h);
            int record = rhi_texture_trace_uploads | (texture_upload_comparison == 2 ? TEXTURE_RECORD_CHECK : 0);
            texture_upload_raw_record(t,(uint32_t)face,level,0,0,w,h,raw,d3d_format_pitch(t->fmt,w),record);
            raw+=utx_level_size(t->format,w,h);
        }
    }
}

static void (*texture_mark_write)(d3d_surface *, const uint32_t *);
void rhi_texture_surface_written(d3d_surface *s, const uint32_t *rect)
{
    if (texture_mark_write && s->container) texture_mark_write(s, rect);
}

static void texture_lock_trace(uint32_t flags)
{
    rhi_texture_event(RHI_TEX_LOCK, 1);
    if (flags & D3DLOCK_DISCARD) rhi_texture_event(RHI_TEX_DISCARD, 1);
    if (flags & D3DLOCK_READONLY) rhi_texture_event(RHI_TEX_READONLY, 1);
    if (flags & D3DLOCK_NOOVERWRITE) rhi_texture_event(RHI_TEX_NOOVERWRITE, 1);
}

static uint32_t texture_surface_lock(d3d_surface *s, uint32_t out, uint32_t rect, uint32_t flags)
{
    if (s->locked) return D3DERR_INVALIDCALL;
    if (!s->fmt) return D3DERR_INVALIDCALL;
    /* Readback of a cached mip must not fault after installing the lock state. */
    if(!(flags&D3DLOCK_DISCARD)&&!s->sysmem&&s->container&&!s->container->sysmem&&s->container->cache_active) {
        const utx_entry *e=s->container->cached_faces[s->face];
        if(e) {
            const uint8_t *raw=void_texture_cache_raw(e);
            for(uint32_t level=0;level<s->level;level++) {
                uint32_t w,h;level_dims(s->container->width,s->container->height,level,&w,&h);
                raw+=utx_level_size(s->format,w,h);
            }
            void_texture_cache_prefault(raw,(size_t)utx_level_size(s->format,s->width,s->height));
        }
    }
    int persistent;
    uint32_t mem = surface_storage(s, &persistent);
    s->lock_mem = mem;
    s->lock_flags = flags;
    s->locked = persistent ? 1 : 2;
    if(!persistent&&!(flags&D3DLOCK_DISCARD)&&s->container&&s->container->cache_active) {
        const utx_entry *e=s->container->cached_faces[s->face];
        if(e) {
            const uint8_t *raw=void_texture_cache_raw(e);
            for(uint32_t level=0;level<s->level;level++) {
                uint32_t w,h;level_dims(s->container->width,s->container->height,level,&w,&h);
                raw+=utx_level_size(s->format,w,h);
            }
            memcpy(GPTR(mem),raw,(size_t)utx_level_size(s->format,s->width,s->height));
        }
    }
    uint32_t x = 0, y = 0;
    s->lock_whole = !rect;
    if (rect) {
        x = MEM32(rect); y = MEM32(rect + 4);
        for (int i = 0; i < 4; ++i) s->lock_rect[i] = MEM32(rect + 4u * (uint32_t)i);
    } else {
        s->lock_rect[0] = s->lock_rect[1] = 0; s->lock_rect[2] = s->width; s->lock_rect[3] = s->height;
    }
    if (!persistent && !(flags & D3DLOCK_DISCARD) && !s->fmt->block_bytes && !s->fmt->depth &&
        (SURF_RT(s)->has_gl || (s->container && TEX_RT(s->container)->has_gl)))
        d3d_gl_read_surface(s, mem, s->pitch);      /* reading a GPU-only surface */
    uint32_t offset = s->fmt->block_bytes ? (y / 4) * s->pitch + (x / 4) * s->fmt->block_bytes
                                          : y * s->pitch + x * (s->fmt->bits / 8);
    MEM32(out) = s->pitch;
    MEM32(out + 4) = mem + offset;
    return D3D_OK;
}

COM_METHOD(surf, LockRect, 4)
{
    d3d_surface *s = rhi_guest_object(THIS_);
    return texture_surface_lock(s, ARG(1), ARG(2), ARG(3));
}

COM_METHOD(surf, LockRectNative, 4)
{
    d3d_surface *s = rhi_guest_object(THIS_);
    if (s->container) return rhi_texture_lock(s->container, s->face, s->level, ARG(1), ARG(2), ARG(3));
    return texture_surface_lock(s, ARG(1), ARG(2), ARG(3));
}

typedef struct { d3d_surface *s; uint32_t x, y, w, h; } surface_upload_args;

static void run_surface_upload(void *args)
{
    const surface_upload_args *a = (const surface_upload_args *)args;
    d3d_surface *s = a->s;
    if (d3d_vk_active) {
        d3d_vk_upload_surface(s, a->x, a->y, a->w, a->h, (const uint8_t *)(a + 1), s->pitch);
        return;
    }
    void *owned;
    size_t size;
    const void *gl_data = d3d_format_convert(s->fmt, (const uint8_t *)(a + 1), a->w, a->h, s->pitch, &owned, &size, 1);
    d3d_gl_upload_unit();
    glBindTexture(GL_TEXTURE_2D, s->gl);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, (GLint)a->x, (GLint)a->y, (GLsizei)a->w, (GLsizei)a->h, s->fmt->format,
        s->fmt->type, gl_data);
    free(owned);
}

/* Upload rect (x0, y0, x1, y1) of guest-layout data `mem` laid out like the
 * whole surface (s->pitch). Block formats widen the rect to whole blocks. */
static void surface_upload_rect(d3d_surface *s, uint32_t mem, const uint32_t *rect)
{
    uint32_t x0 = rect[0], y0 = rect[1], x1 = rect[2], y1 = rect[3];
    if (s->fmt->block_bytes) {
        x0 &= ~3u; y0 &= ~3u;
        x1 = (x1 + 3) & ~3u; y1 = (y1 + 3) & ~3u;
    }
    if (x1 > s->width) x1 = s->width;
    if (y1 > s->height) y1 = s->height;
    if (x1 <= x0 || y1 <= y0) return;
    uint32_t offset = s->fmt->block_bytes ? (y0 / 4) * s->pitch + (x0 / 4) * s->fmt->block_bytes
                                          : y0 * s->pitch + x0 * (s->fmt->bits / 8);
    const uint8_t *data = (const uint8_t *)GPTR(mem + offset);
    if (!s->container && texture_upload_comparison == 1) {
        texture_add_span(&texture_qa.legacy, (RhiTextureUpload){(d3d_texture *)s,0,0,x0,y0,x1-x0,y1-y0,s->pitch},
            s->fmt, 1, data, 0);
        return;
    }
    if (s->container) {
        d3d_texture_upload_rect(s->container, s->face, s->level, x0, y0, x1 - x0, y1 - y0, data, s->pitch);
    } else if (SURF_RT(s)->has_gl && s->fmt->internal && !s->fmt->depth) {
        /* Standalone GPU surfaces are stored like render targets (d3d_surface_new). */
        uint32_t bytes = s->pitch * (d3d_format_rows(s->fmt, y1 - y0) - 1u) + d3d_format_pitch(s->fmt, x1 - x0);
        surface_upload_args *a = (surface_upload_args *)d3d_rt_begin(run_surface_upload, (uint32_t)sizeof *a + bytes);
        *a = (surface_upload_args){ s, x0, y0, x1 - x0, y1 - y0 };
        memcpy(a + 1, data, bytes);
        d3d_rt_commit();
    }
}

void d3d_surface_upload(d3d_surface *s)
{
    if (!s->lock_mem || !s->fmt) return;
    uint32_t whole[4] = { 0, 0, s->width, s->height };
    surface_upload_rect(s, s->lock_mem, s->lock_whole ? whole : s->lock_rect);
}

/* Rect (x0, y0, x1, y1) of a surface as logical RGBA, from its guest copy when
 * it has one, otherwise from the GPU. */
int d3d_surface_read_rgba(d3d_surface *s, const uint32_t *rect, float *out)
{
    if (!s->fmt) return 0;
    uint32_t w = rect[2] - rect[0], h = rect[3] - rect[1];
    uint32_t mem = s->sysmem;
    if (!mem && s->container && s->container->sysmem)
        mem = s->container->sysmem[s->face * s->container->levels + s->level];
    if (!mem) return d3d_gl_read_rgba(s, rect, out);
    if (s->fmt->block_bytes) {
        /* Decode the whole blocks covering the rect, then crop. */
        uint32_t bx = rect[0] & ~3u, by = rect[1] & ~3u;
        uint32_t bw = ((rect[2] + 3) & ~3u) - bx, bh = ((rect[3] + 3) & ~3u) - by;
        float *tmp = (float *)malloc((size_t)bw * bh * 16);
        d3d_format_decode(s->fmt, (const uint8_t *)GPTR(mem + (by / 4) * s->pitch + (bx / 4) * s->fmt->block_bytes),
            bw, bh, s->pitch, tmp);
        for (uint32_t y = 0; y < h; ++y)
            memcpy(out + (size_t)y * w * 4, tmp + ((size_t)(rect[1] - by + y) * bw + (rect[0] - bx)) * 4, (size_t)w * 16);
        free(tmp);
        return 1;
    }
    d3d_format_decode(s->fmt, (const uint8_t *)GPTR(mem + rect[1] * s->pitch + rect[0] * (s->fmt->bits / 8)), w, h,
        s->pitch, out);
    return 1;
}

/* Store logical RGBA into rect (x0, y0, x1, y1) of a surface: into its guest
 * copy when it has one, and into its GPU copy when it has one. */
int d3d_surface_write_rgba(d3d_surface *s, const uint32_t *rect, const float *rgba)
{
    if (!s->fmt || s->fmt->block_bytes || s->fmt->depth) return 0;
    uint32_t w = rect[2] - rect[0], h = rect[3] - rect[1], bpp = s->fmt->bits / 8;
    uint32_t mem = s->sysmem;
    if (!mem && s->container && s->container->sysmem) {
        uint32_t index = s->face * s->container->levels + s->level;
        if (!s->container->sysmem[index])
            s->container->sysmem[index] = void_galloc(s->pitch * d3d_format_rows(s->fmt, s->height));
        mem = s->container->sysmem[index];
    }
    int temporary = !mem;
    if (temporary) mem = void_galloc(s->pitch * d3d_format_rows(s->fmt, s->height));
    for (uint32_t y = 0; y < h; ++y) {
        uint8_t *row = (uint8_t *)GPTR(mem + (rect[1] + y) * s->pitch + rect[0] * bpp);
        if (!d3d_format_encode(s->format, rgba + (size_t)y * w * 4, w, row)) {
            if (temporary) void_gfree(mem);
            return 0;
        }
    }
    if (!temporary && s->container) rhi_texture_surface_written(s, rect);
    if (!s->sysmem) surface_upload_rect(s, mem, rect);
    if (temporary) void_gfree(mem);
    return 1;
}

static uint32_t texture_surface_unlock(d3d_surface *s)
{
    if (!s->locked) return D3DERR_INVALIDCALL;
    if (!(s->lock_flags & D3DLOCK_READONLY) && !s->sysmem) d3d_surface_upload(s);
    if (s->locked == 2) void_gfree(s->lock_mem);
    s->locked = 0;
    s->lock_mem = 0;
    return D3D_OK;
}

COM_METHOD(surf, UnlockRect, 1)
{
    return texture_surface_unlock(rhi_guest_object(THIS_));
}

COM_METHOD(surf, GetDC, 2) { void_log("[d3d9] IDirect3DSurface9::GetDC unsupported"); return D3DERR_INVALIDCALL; }
COM_METHOD(surf, ReleaseDC, 2) { return D3D_OK; }

static void_fn surface_methods[] = {
    surf_QueryInterface, surf_AddRef, surf_Release, surf_GetDevice, surf_SetPrivateData, surf_GetPrivateData,
    surf_FreePrivateData, surf_SetPriority, surf_GetPriority, surf_PreLoad, surf_GetType, surf_GetContainer,
    surf_GetDesc, surf_LockRect, surf_UnlockRect, surf_GetDC, surf_ReleaseDC,
};
static void_com_class surface_class = { "IDirect3DSurface9", 17, surface_methods, 0 };

/* ================================================================ textures */
static void_com_class texture_class, cube_class, volume_class;

static void native_texture_destroy(void_com_object *o);
static void run_texture_free(void *args)
{
    d3d_texture *t = *(d3d_texture **)args;
    if (d3d_vk_active) d3d_vk_texture_free(t);
    if (t->gl) { d3d_gl_forget_texture(t->gl); glDeleteTextures(1, &t->gl); }
    free(t->surfaces);
    texture_reclaim(t);
    free(t);
}

static void texture_destroy(void_com_object *o)
{
    RHI_TRACE_EVENT("resource", o->cls->name, "destroy", 0);
    d3d_texture *t = (d3d_texture *)o;
    int n = t->faces * (int)t->levels;
    for (int i = 0; i < n; ++i) {
        if (t->surfaces && t->surfaces[i]) {
            /* Its surfaces go with it (their structures on the render thread, before the texture's). */
            d3d_surface *s = t->surfaces[i];
            if (s->com.guest) {
                s->com.refs = 1;
                rhi_release_object(&s->com);
            } else d3d_rt_call(run_surface_free, &s, sizeof s);
        }
        if (t->sysmem && t->sysmem[i]) void_gfree(t->sysmem[i]);
    }
    free(t->sysmem);
    t->sysmem = NULL;
    d3d_rt_call(run_texture_free, &t, sizeof t);
}

static void native_texture_destroy(void_com_object *o)
{
    texture_retire((d3d_texture *)o);
    texture_destroy(o);
}

void d3d_texture_level_size(d3d_texture *t, uint32_t level, uint32_t *w, uint32_t *h)
{
    level_dims(t->width, t->height, level, w, h);
}

/* GL storage of a texture: in its D3D format's upload layout, or in the
 * converted blocks rt_native when set before. */
static void run_texture_create(void *args)
{
    d3d_texture *t = *(d3d_texture **)args;
    if (d3d_vk_active) { d3d_vk_texture_create(t); return; }
    const d3d_native_format *native = TEX_RT(t)->rt_native;
    GLenum internal = native ? native->internal : t->fmt->internal;
    glGenTextures(1, &t->gl);
    d3d_gl_upload_unit();
    glBindTexture(t->target, t->gl);
    if (t->target == GL_TEXTURE_3D)
        glTexStorage3D(GL_TEXTURE_3D, (GLsizei)t->levels, internal, (GLsizei)t->width, (GLsizei)t->height, (GLsizei)t->depth);
    else
        glTexStorage2D(t->target, (GLsizei)t->levels, internal, (GLsizei)t->width, (GLsizei)t->height);
    glTexParameteri(t->target, GL_TEXTURE_MAX_LEVEL, (GLint)t->levels - 1);
    apply_swizzle(t->target, t->fmt, t->usage);
    GLenum e = glGetError();
    if (e && native) void_log("[d3d9] converted texture %ux%u levels %u format %.4s: GL error %04X", t->width, t->height,
                              t->levels, (const char *)&native->fourcc, e);
    else if (e) void_log("[d3d9] texture %ux%u levels %u format %u: GL error %04X", t->width, t->height, t->levels,
                         t->format, e);
}

d3d_texture *d3d_texture_new(d3d_device *dev, uint32_t rtype, uint32_t w, uint32_t h, uint32_t d,
    uint32_t levels, uint32_t usage, uint32_t format, uint32_t pool)
{
    const d3d_format *f = d3d_format_find(format);
    if (!f || !w || !h) return NULL;
    uint32_t full = mip_levels(w, h, rtype == D3DRTYPE_VOLUMETEXTURE ? d : 1);
    if (usage & D3DUSAGE_AUTOGENMIPMAP) levels = (levels == 0 || levels > 1) ? full : 1;
    if (!levels || levels > full) levels = full;
    d3d_texture *t = (d3d_texture *)calloc(1, texture_mode ? sizeof(RhiTexture) : sizeof(d3d_texture_rt));
    t->dev = dev;
    t->rtype = rtype;
    t->width = w; t->height = h; t->depth = d ? d : 1;
    t->levels = levels; t->usage = usage; t->format = format; t->pool = pool;
    t->fmt = f;
    t->faces = rtype == D3DRTYPE_CUBETEXTURE ? 6 : 1;
    t->target = rtype == D3DRTYPE_CUBETEXTURE ? GL_TEXTURE_CUBE_MAP : rtype == D3DRTYPE_VOLUMETEXTURE ? GL_TEXTURE_3D : GL_TEXTURE_2D;
    t->autogen_filter = 2;
    t->surfaces = (d3d_surface **)calloc((size_t)t->faces * levels, sizeof *t->surfaces);
    if (pool == D3DPOOL_MANAGED || pool == D3DPOOL_SYSTEMMEM || pool == D3DPOOL_SCRATCH)
        t->sysmem = (uint32_t *)calloc((size_t)t->faces * levels, sizeof *t->sysmem);
    if (pool != D3DPOOL_SYSTEMMEM && pool != D3DPOOL_SCRATCH && f->internal) {
        TEX_RT(t)->has_gl = 1;
        d3d_rt_call(run_texture_create, &t, sizeof t);
    }
    return t;
}

d3d_texture *d3d_texture_new_native(d3d_device *dev, uint32_t rtype, uint32_t w, uint32_t h, uint32_t levels,
    uint32_t usage, uint32_t format, uint32_t pool, const d3d_native_format *native)
{
    const d3d_format *f = d3d_format_find(format);
    if (!f || !native || !w || !h || (rtype != D3DRTYPE_TEXTURE && rtype != D3DRTYPE_CUBETEXTURE) ||
        (usage & (D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL | D3DUSAGE_AUTOGENMIPMAP))) return NULL;
    uint32_t full = mip_levels(w, h, 1);
    if (!levels || levels > full) levels = full;
    d3d_texture *t = (d3d_texture *)calloc(1, texture_mode ? sizeof(RhiTexture) : sizeof(d3d_texture_rt));
    t->dev = dev;
    t->rtype = rtype;
    t->width = w; t->height = h; t->depth = 1;
    t->levels = levels; t->usage = usage; t->format = format; t->pool = pool;
    t->fmt = f;
    t->native = native;
    t->faces = rtype == D3DRTYPE_CUBETEXTURE ? 6 : 1;
    t->target = rtype == D3DRTYPE_CUBETEXTURE ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D;
    t->autogen_filter = 2;
    t->surfaces = (d3d_surface **)calloc((size_t)t->faces * levels, sizeof *t->surfaces);
    /* No system copy: the game never gets these blocks back (they are not DXT). */
    TEX_RT(t)->has_gl = 1;
    TEX_RT(t)->rt_native = native;      /* before the record: the render thread reads it there */
    d3d_rt_call(run_texture_create, &t, sizeof t);
    return t;
}

/* Converted blocks of a whole level, copied after the arguments. */
typedef struct { d3d_texture *t; uint32_t face, level, w, h, size; GLenum internal; } native_upload_args;

static void run_native_upload(void *args)
{
    const native_upload_args *a = (const native_upload_args *)args;
    d3d_texture *t = a->t;
    uint64_t start = void_perf_now_ns();
    if (d3d_vk_active) {
        d3d_vk_upload_native(t, a->face, a->level, a->w, a->h, a + 1, a->size);
        void_perf_add(VOID_PERF_TEXTURE, void_perf_now_ns() - start, a->size);
        return;
    }
    d3d_gl_upload_unit();
    glBindTexture(t->target, t->gl);
    glCompressedTexSubImage2D(face_target(t, a->face), (GLint)a->level, 0, 0, (GLsizei)a->w, (GLsizei)a->h, a->internal,
        (GLsizei)a->size, a + 1);
    GLenum e = glGetError();
    if (e) void_log("[d3d9] converted upload %ux%u level %u internal %04X: GL error %04X", a->w, a->h, a->level,
                    a->internal, e);
    void_perf_add(VOID_PERF_TEXTURE, void_perf_now_ns() - start, a->size);
}

static void record_native_upload(d3d_texture *t, uint32_t face, uint32_t level, uint32_t w, uint32_t h,
    const uint8_t *data, uint32_t size)
{
    native_upload_args *a = (native_upload_args *)d3d_rt_begin(run_native_upload, (uint32_t)sizeof *a + size);
    *a = (native_upload_args){ t, face, level, w, h, size, t->native->internal };
    memcpy(a + 1, data, size);
    if (texture_upload_comparison == 2)
        texture_observe_record((RhiTextureUpload){a->t, a->face, a->level, 0, 0, a->w, a->h, a->size},
            NULL, 1, a + 1, a->internal);
    if (rhi_texture_trace_uploads) rhi_texture_event(RHI_TEX_BYTES, size);
    d3d_rt_commit();
}

/* One whole level of a converted texture, as its blocks are stored. */
void d3d_texture_upload_native(d3d_texture *t, uint32_t face, uint32_t level, const uint8_t *data, uint32_t size)
{
    if (!TEX_RT(t)->has_gl || !t->native || level >= t->levels) return;
    uint32_t w, h;
    level_dims(t->width, t->height, level, &w, &h);
    if (size != d3d_native_size(t->native, w, h)) {
        void_log("[d3d9] converted level %u of %ux%u: %u bytes, %u expected", level, t->width, t->height, size,
                 d3d_native_size(t->native, w, h));
        return;
    }
    record_native_upload(t, face, level, w, h, data, size);
}

uint32_t d3d_wrap_texture(d3d_texture *t)
{
    void_com_class *cls = t->rtype == D3DRTYPE_CUBETEXTURE ? &cube_class : t->rtype == D3DRTYPE_VOLUMETEXTURE ? &volume_class : &texture_class;
    uint32_t guest = rhi_publish(&t->com, cls);
    t->com.destroy = texture_mode ? native_texture_destroy : texture_destroy;
    if (texture_mode) texture_register(t);
    return guest;
}

static d3d_surface *texture_surface_view(d3d_texture *t, uint32_t face, uint32_t level)
{
    if (level >= t->levels || face >= (uint32_t)t->faces) return 0;
    uint32_t index = face * t->levels + level;
    if (!t->surfaces[index]) {
        d3d_surface *s = (d3d_surface *)calloc(1, sizeof(d3d_surface_rt));
        s->dev = t->dev;
        level_dims(t->width, t->height, level, &s->width, &s->height);
        s->format = t->format; s->usage = t->usage; s->pool = t->pool;
        s->fmt = t->fmt;
        s->pitch = d3d_format_pitch(t->fmt, s->width);
        s->container = t;
        s->face = face;
        s->level = level;
        t->surfaces[index] = s;
    }
    return t->surfaces[index];
}

/* Native resolves borrow the persistent face/mip view, without publishing a
 * guest surface interface. Texture destruction queues its reclamation after
 * earlier copies on the same render queue. */
d3d_surface *rhi_copy_texture_surface(d3d_texture *t, uint32_t face)
{
    if (!t || !t->surfaces || !t->levels || !t->fmt ||
        (t->rtype != D3DRTYPE_TEXTURE && t->rtype != D3DRTYPE_CUBETEXTURE) ||
        face >= (uint32_t)t->faces) return NULL;
    uint32_t index = face * t->levels;
    if (!t->surfaces[index]) {
        d3d_surface *s = calloc(1, sizeof(d3d_surface_rt));
        if (!s) return NULL;
        *s = (d3d_surface){.dev = t->dev, .width = t->width, .height = t->height,
            .format = t->format, .usage = t->usage, .pool = t->pool, .fmt = t->fmt,
            .container = t, .face = face, .pitch = d3d_format_pitch(t->fmt, t->width)};
        t->surfaces[index] = s;
    }
    return t->surfaces[index];
}

/* Only compatibility consumers need a guest surface interface. Native locks
 * borrow a host face/mip view and allocate no COM identity for it. */
uint32_t d3d_texture_surface(d3d_texture *t, uint32_t face, uint32_t level)
{
    d3d_surface *s = texture_surface_view(t, face, level);
    if (!s) return 0;
    if (!s->com.guest) {
        rhi_publish(&s->com, &surface_class);
        s->com.destroy = surface_destroy;
    }
    return s->com.guest;
}

/* Upload a w x h rect at (x, y) of a level from guest-layout data whose first
 * row (or block row) is at `data`. */
/* Guest-layout rows of a rect, copied after the arguments; converted there. */
typedef RhiTextureUpload texture_upload_args;

static inline void run_texture_upload_impl(void *args, int trace)
{
    const texture_upload_args *a = (const texture_upload_args *)args;
    d3d_texture *t = a->t;
    uint32_t face = a->face, level = a->level;
    if (d3d_vk_active) {
        uint64_t start = void_perf_now_ns();
        d3d_vk_upload_texture(t, face, level, a->x, a->y, a->w, a->h, (const uint8_t *)(a + 1), a->pitch);
        void_perf_add(VOID_PERF_TEXTURE, void_perf_now_ns() - start, (uint64_t)a->pitch * a->h);
        if (level == 0 && (t->usage & D3DUSAGE_AUTOGENMIPMAP)) t->mips_dirty = 1;
        return;
    }
    /* Packed volumes keep the one-call path. Temporary converted buffers
     * cover one slice and must be submitted with a depth of one. */
    if (t->target == GL_TEXTURE_3D) {
        uint32_t depth = t->depth >> level;
        if (!depth) depth = 1;
        uint64_t start = void_perf_now_ns(), total = 0;
        d3d_gl_upload_unit(); glBindTexture(t->target, t->gl);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        for (uint32_t z = 0; z < depth;) {
            void *owned; size_t bytes;
            const uint8_t *source = (const uint8_t *)(a + 1) +
                (size_t)z * a->pitch * d3d_format_rows(t->fmt, a->h);
            const void *converted = d3d_format_convert(t->fmt, source, a->w, a->h, a->pitch,
                &owned, &bytes, !!(t->usage & D3DUSAGE_RENDERTARGET));
            uint32_t upload_depth = owned ? 1 : depth-z;
            glTexSubImage3D(t->target, (GLint)level, (GLint)a->x, (GLint)a->y, (GLint)z,
                (GLsizei)a->w, (GLsizei)a->h, (GLsizei)upload_depth, t->fmt->format, t->fmt->type, converted);
            if (trace && owned) rhi_texture_event(RHI_TEX_CONVERT, 1);
            free(owned);
            total += bytes * upload_depth;
            z += upload_depth;
        }
        void_perf_add(VOID_PERF_TEXTURE, void_perf_now_ns() - start, total);
        if (!level && (t->usage & D3DUSAGE_AUTOGENMIPMAP)) t->mips_dirty = 1;
        return;
    }
    void *owned;
    size_t size;
    uint64_t start = void_perf_now_ns();
    const void *gl_data = d3d_format_convert(t->fmt, (const uint8_t *)(a + 1), a->w, a->h, a->pitch, &owned, &size,
                                             (t->usage & D3DUSAGE_RENDERTARGET) != 0);
    d3d_gl_upload_unit();
    glBindTexture(t->target, t->gl);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(face_target(t, face), (GLint)level, (GLint)a->x, (GLint)a->y, (GLsizei)a->w, (GLsizei)a->h,
        t->fmt->format, t->fmt->type, gl_data);
    GLenum e = glGetError();
    if (e) void_log("[d3d9] upload %ux%u at %u,%u level %u format %u: GL error %04X", a->w, a->h, a->x, a->y, level,
                    t->format, e);
    if (trace && owned) rhi_texture_event(RHI_TEX_CONVERT, 1);
    free(owned);
    void_perf_add(VOID_PERF_TEXTURE, void_perf_now_ns() - start, size);
    if (level == 0 && (t->usage & D3DUSAGE_AUTOGENMIPMAP)) t->mips_dirty = 1;
}
static void run_texture_upload(void *args) { run_texture_upload_impl(args, 0); }
static void run_texture_upload_traced(void *args) { run_texture_upload_impl(args, 1); }

static int texture_cache_eligible(const d3d_texture *t)
{
    return t->fmt->block_bytes && (t->target == GL_TEXTURE_2D || t->target == GL_TEXTURE_CUBE_MAP) &&
        !(t->usage & (D3DUSAGE_DYNAMIC | D3DUSAGE_RENDERTARGET | D3DUSAGE_DEPTHSTENCIL | D3DUSAGE_AUTOGENMIPMAP));
}

static const d3d_native_format *texture_cache_format(const utx_entry *entry)
{
    if (!entry) return NULL;
    const d3d_native_format *format = d3d_native_find(entry->gl_format == TVTX_GL_ASTC_4x4 ? FOURCC('H','5','A','4') :
        entry->gl_format == TVTX_GL_ETC2_RGB8 ? FOURCC('H','5','E','1') : FOURCC('H','5','E','2'));
    return d3d_native_supported(format) ? format : NULL;
}

static int texture_cache_matches(d3d_texture *t, const utx_entry *entry, uint32_t level,
    uint32_t w, uint32_t h, const uint8_t *data)
{
    const uint8_t *raw = void_texture_cache_raw(entry);
    for (uint32_t l = 0; l < level; ++l) {
        uint32_t a, b;
        level_dims(t->width, t->height, l, &a, &b);
        raw += utx_level_size(t->format, a, b);
    }
    size_t size = (size_t)utx_level_size(t->format, w, h);
    void_texture_cache_prefault(raw, size);
    return !memcmp(raw, data, size);
}

static void texture_expect_cache(d3d_texture *t, uint32_t face, const utx_entry *entry,
    const d3d_native_format *native)
{
    const uint8_t *data = native ? void_texture_cache_data(entry) : void_texture_cache_raw(entry);
    uint32_t w = t->width, h = t->height;
    for (uint32_t l = 0; l < t->levels; ++l) {
        uint32_t stride = native ? (1 + (w-1)/native->block_w) * (1 + (h-1)/native->block_h) *
            native->block_bytes : d3d_format_pitch(t->fmt, w);
        texture_add_span(&texture_qa.expected, (RhiTextureUpload){t,face,l,0,0,w,h,stride},
            native ? NULL : t->fmt, 1, data, native ? native->internal : 0);
        data += native ? stride : utx_level_size(t->format, w, h);
        if (w > 1) w /= 2;
        if (h > 1) h /= 2;
    }
}

static void texture_cache_install(d3d_texture *t, uint32_t face, const utx_entry *entry,
    const d3d_native_format *native)
{
    const uint8_t *encoded = void_texture_cache_data(entry);
    for (uint32_t l = 0; l < t->levels; ++l) {
        uint32_t w, h;
        level_dims(t->width, t->height, l, &w, &h);
        uint32_t size = d3d_native_size(native, w, h);
        void_texture_cache_prefault(encoded, size);
        encoded += size;
    }
    texture_set_storage(t, native);
    t->cache_active = 1;
    t->cached_faces[face] = entry;
    t->cache_attempted |= 1u << face;
    if (texture_upload_comparison == 2) texture_expect_cache(t, face, entry, native);
    encoded = void_texture_cache_data(entry);
    for (uint32_t l = 0; l < t->levels; ++l) {
        uint32_t w, h;
        level_dims(t->width, t->height, l, &w, &h);
        uint32_t size = d3d_native_size(native, w, h);
        d3d_texture_upload_native(t, face, l, encoded, size);
        encoded += size;
    }
}

static int texture_cache_legacy(d3d_texture *t, uint32_t face, uint32_t level,
    uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint8_t *data, uint32_t pitch)
{
    if(face<(uint32_t)t->faces&&!t->cache_disabled&&t->fmt->block_bytes&&
       (t->target==GL_TEXTURE_2D||t->target==GL_TEXTURE_CUBE_MAP)&&
       !(t->usage&(D3DUSAGE_DYNAMIC|D3DUSAGE_RENDERTARGET|D3DUSAGE_DEPTHSTENCIL|D3DUSAGE_AUTOGENMIPMAP))) {
        uint32_t lw,lh;level_dims(t->width,t->height,level,&lw,&lh);
        int whole=!x&&!y&&w==lw&&h==lh&&pitch==d3d_format_pitch(t->fmt,lw);
        const utx_entry *e=t->cached_faces[face];
        if(t->cache_active&&e&&whole) {
            if (texture_cache_matches(t, e, level, w, h, data)) return 1;
        } else if(!e&&!(t->cache_attempted&(1u<<face))&&whole&&level==0&&
                  !(d3d_vk_active&&d3d_vk_original_texture(t->fmt))) {
            /* A driver that samples the game's DXT blocks gets them unchanged (Vulkan with BC: Turnip,
             * PowerVR, desktop-class drivers); the converted cache serves the drivers that do not. */
            e=void_texture_cache_find(t->format,w,h,t->levels,data,pitch);
            const d3d_native_format *native = texture_cache_format(e);
            if (native && (!t->cache_active || t->native == native)) {
                texture_cache_install(t, face, e, native);
                return 1;
            }
        }
        t->cache_attempted|=1u<<face;
        if(t->cache_active)texture_cache_restore(t);
        else t->cache_disabled=1; /* Later cube faces must not replace storage holding an uncached face. */
    }
    return 0;
}

#ifndef RHI_GOPT_NOTE
#define RHI_GOPT_NOTE(kind) ((void)0)
#endif
static int texture_cache_native(d3d_texture *t, uint32_t face, uint32_t level,
    uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint8_t *data, uint32_t pitch)
{
    if (!texture_cache_eligible(t) || t->cache_disabled || (t->native && !t->cache_active)) return 0;
    RhiTexture *n = (RhiTexture *)t; /* native allocation exists before the COM wrapper */
    uint32_t lw, lh;
    level_dims(t->width, t->height, level, &lw, &lh);
    int whole = !x && !y && w == lw && h == lh && pitch == d3d_format_pitch(t->fmt, lw);
    const utx_entry *cached = t->cached_faces[face];
    if (t->cache_active && cached && whole) {
        if (texture_cache_matches(t, cached, level, w, h, data)) return 1;
    } else if (!cached && !(t->cache_attempted & (1u << face)) && whole && !level &&
               !(d3d_vk_active && d3d_vk_original_texture(t->fmt))) {
        const utx_entry *entry = void_texture_cache_find(t->format, w, h, t->levels, data, pitch);
        const d3d_native_format *native = texture_cache_format(entry);
        if (native && (!t->cache_active || t->native == native)) {
            texture_cache_install(t, face, entry, native);
            RHI_GOPT_NOTE(RHI_GOPT_PROMOTE);
            return 1;
        }
    }
    t->cache_attempted |= 1u << face;
    if (t->cache_active) texture_cache_restore(t);
    else t->cache_disabled = 1;
    n->raw_faces |= 1u << face;
    RHI_GOPT_NOTE(RHI_GOPT_RGBA);
    return 0;
}

typedef int (*texture_cache_prepare)(d3d_texture *, uint32_t, uint32_t,
    uint32_t, uint32_t, uint32_t, uint32_t, const uint8_t *, uint32_t);
static inline void texture_produce_upload(d3d_texture *t, uint32_t face, uint32_t level, uint32_t x, uint32_t y,
    uint32_t w, uint32_t h, const uint8_t *data, uint32_t pitch, texture_cache_prepare prepare, int record)
{
    if (!w || !h || !TEX_RT(t)->has_gl) return;
    uint32_t slices = t->depth >> level;
    if (record & TEXTURE_RECORD_CHECK)
        texture_observe_intent((RhiTextureUpload){t,face,level,x,y,w,h,pitch}, t->fmt, slices ? slices : 1, data);
    if (prepare(t, face, level, x, y, w, h, data, pitch)) return;
    if (t->native) {
        uint32_t lw, lh;
        level_dims(t->width, t->height, level, &lw, &lh);
        uint32_t size = d3d_native_size(t->native, lw, lh);
        if (x || y || w != lw || h != lh || size > d3d_format_pitch(t->fmt, lw) * d3d_format_rows(t->fmt, lh)) {
            if (!t->native_lock_logged++)
                void_log("[d3d9] converted %ux%u texture: write %ux%u at %u,%u of level %u ignored", t->width, t->height,
                         w, h, x, y, level);
            return;
        }
        record_native_upload(t, face, level, lw, lh, data, size);
        (void)pitch;
        return;
    }
    if (record & TEXTURE_RECORD_CHECK) texture_expect_record(t->fmt, slices ? slices : 1);
    texture_upload_raw_record(t, face, level, x, y, w, h, data, pitch, record);
}

static inline void texture_upload_raw_record(d3d_texture *t, uint32_t face, uint32_t level,
    uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint8_t *data, uint32_t pitch, int record)
{
    /* What d3d_format_convert reads of the source: its rows, for volumes each slice. */
    uint32_t slices = 1;
    if (t->target == GL_TEXTURE_3D) { slices = t->depth >> level; if (!slices) slices = 1; }
    uint32_t bytes = slices > 1 ? pitch * d3d_format_rows(t->fmt, h) * slices
                                : pitch * (d3d_format_rows(t->fmt, h) - 1u) + d3d_format_pitch(t->fmt, w);
    texture_upload_args *a = d3d_rt_begin(record & TEXTURE_RECORD_TRACE ? run_texture_upload_traced : run_texture_upload,
        (uint32_t)sizeof *a + bytes);
    *a = (texture_upload_args){ t, face, level, x, y, w, h, pitch };
    memcpy(a + 1, data, bytes);
    if (record & TEXTURE_RECORD_CHECK) texture_observe_record(*a, t->fmt, slices, a + 1, 0);
    if (record & TEXTURE_RECORD_TRACE) rhi_texture_event(RHI_TEX_BYTES, bytes);
    d3d_rt_commit();
}

typedef void (*TextureUploadRoute)(d3d_texture *, uint32_t, uint32_t,
    uint32_t, uint32_t, uint32_t, uint32_t, const uint8_t *, uint32_t);

#define TEXTURE_UPLOAD_ROUTE(name, cache, record) \
static void name(d3d_texture *t, uint32_t face, uint32_t level, uint32_t x, uint32_t y, \
    uint32_t w, uint32_t h, const uint8_t *data, uint32_t pitch) \
{ texture_produce_upload(t, face, level, x, y, w, h, data, pitch, cache, record); }
TEXTURE_UPLOAD_ROUTE(texture_upload_legacy, texture_cache_legacy, 0)
TEXTURE_UPLOAD_ROUTE(texture_upload_native, texture_cache_native, 0)
TEXTURE_UPLOAD_ROUTE(texture_upload_traced, texture_cache_native, TEXTURE_RECORD_TRACE)
TEXTURE_UPLOAD_ROUTE(texture_upload_checked, texture_cache_native,
    rhi_texture_trace_uploads | (texture_upload_comparison == 2 ? TEXTURE_RECORD_CHECK : 0))
#undef TEXTURE_UPLOAD_ROUTE

static TextureUploadRoute texture_upload_route = texture_upload_legacy;

static void texture_capture_legacy(d3d_texture *t, uint32_t face, uint32_t level,
    uint32_t x, uint32_t y, uint32_t w, uint32_t h, const uint8_t *data, uint32_t pitch)
{
    uint32_t slices = t->depth >> level;
    texture_add_span(&texture_qa.legacy, (RhiTextureUpload){t,face,level,x,y,w,h,pitch},
        t->fmt, slices ? slices : 1, data, 0);
}

void d3d_texture_upload_rect(d3d_texture *t, uint32_t face, uint32_t level, uint32_t x, uint32_t y,
    uint32_t w, uint32_t h, const uint8_t *data, uint32_t pitch)
{
    texture_upload_route(t, face, level, x, y, w, h, data, pitch);
}

void d3d_texture_upload_level(d3d_texture *t, uint32_t face, uint32_t level, const uint8_t *data, uint32_t pitch)
{
    uint32_t w, h;
    level_dims(t->width, t->height, level, &w, &h);
    d3d_texture_upload_rect(t, face, level, 0, 0, w, h, data, pitch);
}

static void gl_generate_mips(d3d_texture *t)
{
    if (d3d_vk_active) { if (!TEX_RT(t)->rt_native) d3d_vk_mips(t); t->mips_dirty = 0; return; }
    if (!t->gl || t->levels < 2 || TEX_RT(t)->rt_native) return;   /* converted textures store every level */
    d3d_gl_upload_unit();
    glBindTexture(t->target, t->gl);
    glGenerateMipmap(t->target);
    t->mips_dirty = 0;
}

static void run_generate_mips(void *args) { gl_generate_mips(*(d3d_texture **)args); }

/* Draws (render thread) and GenerateMipSubLevels (the game's). */
void d3d_generate_mips(d3d_texture *t)
{
    if (d3d_rt_executing()) gl_generate_mips(t);
    else d3d_rt_call(run_generate_mips, &t, sizeof t);
}

typedef struct { d3d_texture *t; uint32_t lod; } lod_args;
static void run_set_lod(void *args) { const lod_args *a = (const lod_args *)args; TEX_RT(a->t)->rt_lod = a->lod; }

#define TEX ((d3d_texture *)rhi_guest_object(THIS_))

COM_METHOD(tex, QueryInterface, 3)
{
    d3d_texture *t = TEX;
    /* Each texture kind answers its own interface only: the renderer tells
     * 2D, cube and volume textures apart with these queries. */
    const uint8_t *own = t->rtype == D3DRTYPE_CUBETEXTURE ? IID_IDirect3DCubeTexture9
                       : t->rtype == D3DRTYPE_VOLUMETEXTURE ? IID_IDirect3DVolumeTexture9 : IID_IDirect3DTexture9;
    if (void_guid_equal(ARG(1), own) ||
        void_guid_equal(ARG(1), IID_IDirect3DBaseTexture9) || void_guid_equal(ARG(1), IID_IDirect3DResource9) ||
        void_guid_equal(ARG(1), IID_IUnknown)) {
        void_com_addref(&t->com);
        MEM32(ARG(2)) = THIS_;
        return 0;
    }
    MEM32(ARG(2)) = 0;
    return E_NOINTERFACE_;
}
COM_METHOD(tex, AddRef, 1) { return void_com_addref(&TEX->com); }
COM_METHOD(tex, Release, 1) { return rhi_release_object(&TEX->com); }
COM_METHOD(tex, GetDevice, 2) { d3d_texture *t = TEX; void_com_addref(&t->dev->com); MEM32(ARG(1)) = t->dev->com.guest; return D3D_OK; }
COM_METHOD(tex, SetPrivateData, 5) { return D3D_OK; }
COM_METHOD(tex, GetPrivateData, 4) { return D3DERR_NOTFOUND; }
COM_METHOD(tex, FreePrivateData, 2) { return D3D_OK; }
COM_METHOD(tex, SetPriority, 2) { return 0; }
COM_METHOD(tex, GetPriority, 1) { return 0; }
COM_METHOD(tex, PreLoad, 1) { return 0; }
COM_METHOD(tex, GetType, 1) { return TEX->rtype; }
COM_METHOD(tex, SetLOD, 2)
{
    d3d_texture *t = TEX;
    uint32_t old = t->lod;
    t->lod = ARG(1) < t->levels ? ARG(1) : t->levels - 1;
    if (t->lod != old) { lod_args a = { t, t->lod }; d3d_rt_call(run_set_lod, &a, sizeof a); }
    return old;
}
COM_METHOD(tex, GetLOD, 1) { return TEX->lod; }
COM_METHOD(tex, GetLevelCount, 1) { d3d_texture *t = TEX; return (t->usage & D3DUSAGE_AUTOGENMIPMAP) ? 1 : t->levels; }
COM_METHOD(tex, SetAutoGenFilterType, 2) { TEX->autogen_filter = ARG(1); return D3D_OK; }
COM_METHOD(tex, GetAutoGenFilterType, 1) { return TEX->autogen_filter; }
COM_METHOD(tex, GenerateMipSubLevels, 1) { d3d_generate_mips(TEX); return 0; }

static uint32_t level_desc(d3d_texture *t, uint32_t level, uint32_t out)
{
    if (level >= t->levels) return D3DERR_INVALIDCALL;
    uint32_t w, h;
    level_dims(t->width, t->height, level, &w, &h);
    MEM32(out) = t->format; MEM32(out + 4) = D3DRTYPE_SURFACE; MEM32(out + 8) = t->usage; MEM32(out + 12) = t->pool;
    MEM32(out + 16) = 0; MEM32(out + 20) = 0; MEM32(out + 24) = w; MEM32(out + 28) = h;
    return D3D_OK;
}

COM_METHOD(tex, GetLevelDesc, 3) { return level_desc(TEX, ARG(1), ARG(2)); }
COM_METHOD(tex, GetSurfaceLevel, 3)
{
    d3d_texture *t = TEX;
    uint32_t s = d3d_texture_surface(t, 0, ARG(1));
    if (!s) return D3DERR_INVALIDCALL;
    void_com_addref(&t->com);
    MEM32(ARG(2)) = s;
    return D3D_OK;
}

/* LockRect on the texture is LockRect on its level surface. */
static uint32_t surface_call(uint32_t surface_guest, int method, int nargs, const uint32_t *args)
{
    uint32_t call_args[4];
    call_args[0] = surface_guest;
    for (int i = 0; i < nargs; ++i) call_args[i + 1] = args[i];
    uint32_t vt = MEM32(surface_guest);
    return void_call_guest(MEM32(vt + 4u * (uint32_t)method), nargs + 1, call_args, 1);
}

COM_METHOD(tex, LockRect, 5)
{
    uint32_t s = d3d_texture_surface(TEX, 0, ARG(1));
    if (!s) return D3DERR_INVALIDCALL;
    uint32_t args[3] = { ARG(2), ARG(3), ARG(4) };
    return surface_call(s, 13, 3, args);
}
COM_METHOD(tex, UnlockRect, 2)
{
    uint32_t s = d3d_texture_surface(TEX, 0, ARG(1));
    if (!s) return D3DERR_INVALIDCALL;
    return surface_call(s, 14, 0, NULL);
}
static uint32_t texture_add_dirty(d3d_texture *, uint32_t, uint32_t);
COM_METHOD(tex, AddDirtyRect, 2) { return D3D_OK; }
COM_METHOD(tex, LockRectNative, 5) { return rhi_texture_lock(TEX, 0, ARG(1), ARG(2), ARG(3), ARG(4)); }
COM_METHOD(tex, UnlockRectNative, 2) { return rhi_texture_unlock(TEX, 0, ARG(1)); }
COM_METHOD(tex, AddDirtyRectNative, 2) { return texture_add_dirty(TEX, 0, ARG(1)); }

static void_fn texture_methods[] = {
    tex_QueryInterface, tex_AddRef, tex_Release, tex_GetDevice, tex_SetPrivateData, tex_GetPrivateData,
    tex_FreePrivateData, tex_SetPriority, tex_GetPriority, tex_PreLoad, tex_GetType, tex_SetLOD, tex_GetLOD,
    tex_GetLevelCount, tex_SetAutoGenFilterType, tex_GetAutoGenFilterType, tex_GenerateMipSubLevels,
    tex_GetLevelDesc, tex_GetSurfaceLevel, tex_LockRect, tex_UnlockRect, tex_AddDirtyRect,
};
static void_com_class texture_class = { "IDirect3DTexture9", 22, texture_methods, 0 };

COM_METHOD(cube, GetCubeMapSurface, 4)
{
    d3d_texture *t = TEX;
    uint32_t s = d3d_texture_surface(t, ARG(1), ARG(2));
    if (!s) return D3DERR_INVALIDCALL;
    void_com_addref(&t->com);
    MEM32(ARG(3)) = s;
    return D3D_OK;
}
COM_METHOD(cube, LockRect, 6)
{
    uint32_t s = d3d_texture_surface(TEX, ARG(1), ARG(2));
    if (!s) return D3DERR_INVALIDCALL;
    uint32_t args[3] = { ARG(3), ARG(4), ARG(5) };
    return surface_call(s, 13, 3, args);
}
COM_METHOD(cube, UnlockRect, 3)
{
    uint32_t s = d3d_texture_surface(TEX, ARG(1), ARG(2));
    if (!s) return D3DERR_INVALIDCALL;
    return surface_call(s, 14, 0, NULL);
}
COM_METHOD(cube, AddDirtyRect, 3) { return D3D_OK; }
COM_METHOD(cube, LockRectNative, 6) { return rhi_texture_lock(TEX, ARG(1), ARG(2), ARG(3), ARG(4), ARG(5)); }
COM_METHOD(cube, UnlockRectNative, 3) { return rhi_texture_unlock(TEX, ARG(1), ARG(2)); }
COM_METHOD(cube, AddDirtyRectNative, 3) { return texture_add_dirty(TEX, ARG(1), ARG(2)); }

static void_fn cube_methods[] = {
    tex_QueryInterface, tex_AddRef, tex_Release, tex_GetDevice, tex_SetPrivateData, tex_GetPrivateData,
    tex_FreePrivateData, tex_SetPriority, tex_GetPriority, tex_PreLoad, tex_GetType, tex_SetLOD, tex_GetLOD,
    tex_GetLevelCount, tex_SetAutoGenFilterType, tex_GetAutoGenFilterType, tex_GenerateMipSubLevels,
    tex_GetLevelDesc, cube_GetCubeMapSurface, cube_LockRect, cube_UnlockRect, cube_AddDirtyRect,
};
static void_com_class cube_class = { "IDirect3DCubeTexture9", 22, cube_methods, 0 };

COM_TODO(vol, GetVolumeLevel)
COM_TODO(vol, LockBox)
COM_TODO(vol, UnlockBox)
COM_METHOD(vol, AddDirtyBox, 2) { return D3D_OK; }
static const void_fn volume_methods[] = {
    tex_QueryInterface, tex_AddRef, tex_Release, tex_GetDevice, tex_SetPrivateData, tex_GetPrivateData,
    tex_FreePrivateData, tex_SetPriority, tex_GetPriority, tex_PreLoad, tex_GetType, tex_SetLOD, tex_GetLOD,
    tex_GetLevelCount, tex_SetAutoGenFilterType, tex_GetAutoGenFilterType, tex_GenerateMipSubLevels,
    tex_GetLevelDesc, vol_GetVolumeLevel, vol_LockBox, vol_UnlockBox, vol_AddDirtyBox,
};
static void_com_class volume_class = { "IDirect3DVolumeTexture9", 22, volume_methods, 0 };

/* UpdateSurface / UpdateTexture: system memory -> default pool. */
void d3d_update_surface(d3d_surface *src, uint32_t src_rect, d3d_surface *dst, uint32_t dst_point)
{
    if (!src->sysmem) { void_log("[d3d9] UpdateSurface from a non-system surface"); return; }
    if (src_rect || dst_point) void_log("[d3d9] UpdateSurface with rectangles: whole surface copied");
    dst->lock_mem = src->sysmem;
    d3d_surface_upload(dst);
    dst->lock_mem = 0;
}

void d3d_update_texture(d3d_texture *src, d3d_texture *dst)
{
    if (!src->sysmem) { void_log("[d3d9] UpdateTexture from a non-system texture"); return; }
    if (texture_upload_comparison != 1) {
        if(dst->cache_active)texture_cache_restore(dst);
        dst->cache_disabled=dst->cache_attempted=0;
        if (src->fmt->block_bytes && dst->fmt == src->fmt) texture_set_storage(dst, src->cache_active?NULL:src->native);
    }
    for (int f = 0; f < src->faces; ++f) {
        for (uint32_t l = 0; l < src->levels && l < dst->levels; ++l) {
            uint32_t mem = src->sysmem[f * (int)src->levels + (int)l];
            if (!mem) continue;
            uint32_t w, h;
            level_dims(src->width, src->height, l, &w, &h);
            d3d_texture_upload_level(dst, (uint32_t)f, l, (const uint8_t *)GPTR(mem), d3d_format_pitch(src->fmt, w));
        }
    }
}

#include "rhi_upload.inc"

/* ================================================================= buffers */
#include "rhi_buffer.inc"

/* ===================================================== vertex declarations */
static void_com_class decl_class;

static void decl_add(d3d_decl *d, uint16_t stream, uint16_t offset, uint8_t type, uint8_t usage, uint8_t index)
{
    if (d->count >= 64) return;
    d3d_vertex_element *e = &d->elements[d->count++];
    e->stream = stream; e->offset = offset; e->type = type; e->method = 0; e->usage = usage; e->usage_index = index;
}

static const uint8_t type_sizes[] __attribute__((unused)) = {4, 8, 12, 16, 4, 4, 4, 8, 4, 4, 8, 4, 8, 4, 4, 4, 8, 0};

uint32_t d3d_decl_create(d3d_device *dev, uint32_t elements, uint32_t fvf)
{
    d3d_decl *d = (d3d_decl *)calloc(1, sizeof *d);
    d->dev = dev;
    d->fvf = fvf;
    if (elements) {
        for (uint32_t e = elements; MEM16(e) != 0xFF && d->count < 64; e += 8)
            decl_add(d, MEM16(e), MEM16(e + 2), MEM8(e + 4), MEM8(e + 6), MEM8(e + 7));
    } else {
        uint16_t off = 0;
        uint32_t pos = fvf & 0x400E;
        if (pos == 0x002) { decl_add(d, 0, off, 2, 0, 0); off += 12; }
        else if (pos == 0x004) { decl_add(d, 0, off, 3, 9, 0); off += 16; }
        else if (pos == 0x4002) { decl_add(d, 0, off, 3, 0, 0); off += 16; }
        else if (pos >= 0x006 && pos <= 0x00E) {
            int betas = (int)((pos - 0x004) / 2);    /* XYZB1 = 0x006 ... XYZB5 = 0x00E */
            decl_add(d, 0, off, 2, 0, 0); off += 12;
            int indexed = (fvf & 0x1000u) || (fvf & 0x8000u);
            int weights = betas - (indexed ? 1 : 0);
            if (weights > 0) { decl_add(d, 0, off, (uint8_t)(weights - 1), 1, 0); off += (uint16_t)(4 * weights); }
            if (indexed) { decl_add(d, 0, off, (fvf & 0x8000u) ? 4 : 5, 2, 0); off += 4; }
        }
        if (fvf & 0x010) { decl_add(d, 0, off, 2, 3, 0); off += 12; }
        if (fvf & 0x020) { decl_add(d, 0, off, 0, 4, 0); off += 4; }
        if (fvf & 0x040) { decl_add(d, 0, off, 4, 10, 0); off += 4; }
        if (fvf & 0x080) { decl_add(d, 0, off, 4, 10, 1); off += 4; }
        uint32_t texcount = (fvf >> 8) & 15;
        for (uint32_t i = 0; i < texcount; ++i) {
            uint32_t fmt = (fvf >> (16 + 2 * i)) & 3;
            static const uint8_t types[4] = {1, 2, 3, 0};
            static const uint8_t sizes[4] = {8, 12, 16, 4};
            decl_add(d, 0, off, types[fmt], 5, (uint8_t)i);
            off += sizes[fmt];
        }
    }
    uint32_t guest = void_com_wrap(&d->com, &decl_class, 0);
    return guest;
}

#define DECL ((d3d_decl *)rhi_guest_object(THIS_))
COM_METHOD(decl, QueryInterface, 3)
{
    if (void_guid_equal(ARG(1), IID_IDirect3DVertexDeclaration9) || void_guid_equal(ARG(1), IID_IUnknown)) {
        void_com_addref(&DECL->com); MEM32(ARG(2)) = THIS_; return 0;
    }
    MEM32(ARG(2)) = 0;
    return E_NOINTERFACE_;
}
COM_METHOD(decl, AddRef, 1) { return void_com_addref(&DECL->com); }
COM_METHOD(decl, Release, 1) { return void_com_release(&DECL->com); }
COM_METHOD(decl, GetDevice, 2) { d3d_decl *d = DECL; void_com_addref(&d->dev->com); MEM32(ARG(1)) = d->dev->com.guest; return D3D_OK; }
COM_METHOD(decl, GetDeclaration, 3)
{
    d3d_decl *d = DECL;
    uint32_t out = ARG(1), count = ARG(2);
    if (out) {
        for (int i = 0; i < d->count; ++i) {
            uint32_t e = out + 8u * (uint32_t)i;
            MEM16(e) = d->elements[i].stream; MEM16(e + 2) = d->elements[i].offset;
            MEM8(e + 4) = d->elements[i].type; MEM8(e + 5) = d->elements[i].method;
            MEM8(e + 6) = d->elements[i].usage; MEM8(e + 7) = d->elements[i].usage_index;
        }
        uint32_t end = out + 8u * (uint32_t)d->count;
        MEM16(end) = 0xFF; MEM16(end + 2) = 0; MEM8(end + 4) = 17; MEM8(end + 5) = 0; MEM8(end + 6) = 0; MEM8(end + 7) = 0;
    }
    MEM32(count) = (uint32_t)d->count + 1;
    return D3D_OK;
}
static const void_fn decl_methods[] = { decl_QueryInterface, decl_AddRef, decl_Release, decl_GetDevice, decl_GetDeclaration };
static void_com_class decl_class = { "IDirect3DVertexDeclaration9", 5, decl_methods, 0 };

/* ================================================================= queries */
static void_com_class query_class;
static uint32_t query_get_data_entry;
/* Only the slow pending path needs to ask whether a Vulkan submit can help. */
extern int d3d_vk_query_needs_submit(d3d_query *q);
#define QRY ((d3d_query *)rhi_guest_object(THIS_))
/* Shared backend layout, with an unused zero COM prefix for native queries.
 * This lets both frontends use exactly the same GL pool/Vulkan aggregation. */
typedef struct {
    d3d_query_rt rt;
    RhiQuery identity;
    /* Producer-only: never publish a synthetic result into the render answer.
     * A fallback is sticky for this END serial, even if a real zero arrives. */
    uint64_t budget_start;
    uint32_t budget_serial;
    int budget_started, budget_visible;
} rhi_query_storage;
static uint64_t query_budget_ns;
static _Atomic uint64_t query_budget_fallbacks;

/* Occlusion queries borrow a GL query object from a pool of at most QUERY_POOL for one BEGIN..result
 * span: `gl` is 1 + the borrowed entry (0: none), `ended` the result state. PowerVR's GLES driver
 * (DXT-48-1536, build 26.1) answers ANY_SAMPLES_PASSED with false zeros once more than 1024 query
 * objects take turns (device probe: 1536 objects in random order, ~5% of the results; 1024 objects,
 * random or LIFO, none), and UE3 keeps a D3D9 query per tested primitive, so meshes blinked on WAR-Torlan. */
#define QUERY_POOL 4096
enum { QUERY_NONE, QUERY_PENDING, QUERY_HIDDEN, QUERY_VISIBLE };
static GLuint query_names[QUERY_POOL];
static d3d_query *query_owners[QUERY_POOL];
static uint16_t query_free[QUERY_POOL];
static uint32_t query_free_count, query_count, query_live, query_unbacked, query_collected_frame = ~0u;
static uint32_t query_limit;

static uint32_t query_pool_size(const char *renderer)
{
    /* Limit only PowerVR's measured driver workaround; other GPUs use the full pool. */
    static uint32_t limit;
    if (!limit) {
        limit = renderer && strstr(renderer, "PowerVR") ? 1024 : QUERY_POOL;
        int from_file = 0;
        const char *dir = void_data_dir();
        if (dir) {
            char path[1100], value[64];
            snprintf(path, sizeof path, "%s/gles-query-pool", dir);
            FILE *file = fopen(path, "rb");
            if (file) {
                if (fgets(value, sizeof value, file)) {
                    char *end;
                    long requested = strtol(value, &end, 10);
                    if (end != value && !end[strspn(end, " \t\r\n")] &&
                        requested >= 64 && requested <= QUERY_POOL) {
                        limit = (uint32_t)requested;
                        from_file = 1;
                    }
                }
                fclose(file);
            }
        }
        void_log("[gl] occlusion query pool limit %u (%s)", limit, from_file ? "file" : "auto");
    }
    return limit;
}

static void query_release(d3d_query *q)
{
    if (!q->gl) return;
    query_owners[q->gl - 1] = NULL;
    query_free[query_free_count++] = (uint16_t)(q->gl - 1);
    q->gl = 0;
}

/* The render thread publishes a result for the game's thread: the serial of
 * the end it belongs to and the state (release: the game reads it as is). */
static void query_publish(d3d_query *q, uint32_t state)
{
    atomic_store_explicit(&QRY_RT(q)->answer, QRY_RT(q)->rt_serial << 2 | state, memory_order_release);
    d3d_rt_query_notify();
}

/* Keeps a finished result in the query and gives the GL object back; 0 while the GPU is not done. */
static int query_collect(d3d_query *q)
{
    GLuint available = 0, any = 0;
    glGetQueryObjectuiv(query_names[q->gl - 1], GL_QUERY_RESULT_AVAILABLE, &available);
    if (!available) return 0;
    glGetQueryObjectuiv(query_names[q->gl - 1], GL_QUERY_RESULT, &any);
    q->ended = any ? QUERY_VISIBLE : QUERY_HIDDEN;
    query_release(q);
    query_publish(q, (uint32_t)q->ended);
    return 1;
}

static uint32_t query_take(d3d_query *q)
{
    if (!query_limit) query_limit = query_pool_size((const char *)glGetString(GL_RENDERER));
    if (!query_free_count && query_count < query_limit) {
        glGenQueries(1, &query_names[query_count]);
        query_free[query_free_count++] = (uint16_t)query_count++;
        if (query_count == 256 || query_count == 512 || query_count == query_limit)
            void_log("[gl] occlusion query pool %u (%u D3D9 queries)", query_count, query_live);
    }
    /* Pool used up: once a frame, collect the finished results nobody read (UE3 pools queries it
     * stopped asking about). A query without a GL object then measures nothing and counts as visible. */
    if (!query_free_count && query_collected_frame != d3d_rt_device()->frame) {
        query_collected_frame = d3d_rt_device()->frame;
        for (uint32_t i = 0; i < query_count; ++i)
            if (query_owners[i] && query_owners[i]->ended == QUERY_PENDING) query_collect(query_owners[i]);
    }
    if (!query_free_count) {
        if (query_unbacked++ % 4096 == 0)
            void_log("[gl] occlusion query pool full: %u queries counted as visible (%u D3D9 queries)", query_unbacked, query_live);
        return 0;
    }
    uint32_t slot = query_free[--query_free_count];
    query_owners[slot] = q;
    return slot + 1;
}

/* Results the render thread looks for unasked: every end it runs joins a
 * queue in submission order, and between batches of records and while idle
 * (d3d_rt_set_idle) it publishes what the GPU has finished from the front, so
 * the game's first poll usually finds the answer. The GPU finishes in order:
 * the first unfinished entry ends a look. Entries of a query begun again or
 * destroyed since are skipped (serial) or removed. */
typedef struct { d3d_query *q; uint32_t serial; } watched;
static watched *watch;
static uint32_t watch_head, watch_count, watch_cap;     /* a ring of watch_cap entries */
static _Atomic uint64_t poll_answered_idle;
static int watch_flushed = 1; /* submission since the latest END */
static _Atomic int query_kick_enabled;
static _Atomic int query_kick_waiting;
static uint64_t query_kicks, query_flush_epoch, query_end_epoch[QUERY_POOL];
static d3d_query *query_kick_target;
static uint32_t query_kick_serial;
/* Render-thread only: every known context submission covers all prior ENDs. */
void d3d_gles_query_flushed(void);
void d3d_gles_query_flushed(void)
{
    if (query_kick_enabled) { ++query_flush_epoch; watch_flushed = 1; }
}

static void watch_push(d3d_query *q)
{
    watch_flushed = 0;
    if (query_kick_enabled) {
        if (!d3d_vk_active && q->gl) query_end_epoch[q->gl - 1] = query_flush_epoch;
    }
    if (!d3d_rt_threaded()) return;                    /* inline, every poll of the game's looks */
    if (watch_count == watch_cap) {
        uint32_t cap = watch_cap ? watch_cap * 2 : 1024;
        watched *grown = (watched *)malloc(cap * sizeof *grown);
        if (!grown) return;                             /* the game's own polls still ask */
        for (uint32_t i = 0; i < watch_count; ++i) grown[i] = watch[(watch_head + i) % watch_cap];
        free(watch);
        watch = grown; watch_cap = cap; watch_head = 0;
    }
    watch[(watch_head + watch_count++) % watch_cap] = (watched){ q, QRY_RT(q)->rt_serial };
}

static void watch_remove(d3d_query *q)
{
    for (uint32_t i = 0; i < watch_count; ++i)
        if (watch[(watch_head + i) % watch_cap].q == q) watch[(watch_head + i) % watch_cap].q = NULL;
}

/* Whether the result of q's last end is known now; publishes it if so. */
static int query_answer(d3d_query *q)
{
    if (d3d_vk_active) {
        uint32_t samples = 0;
        if (!d3d_vk_query_ready(q, &samples)) return 0;
        atomic_store_explicit(&QRY_RT(q)->vk_samples, samples, memory_order_relaxed);
        query_publish(q, q->type == 8 ? 1 : samples ? QUERY_VISIBLE : QUERY_HIDDEN);
        return 1;
    }
    if (q->type == 8) {
        if (q->fence) {
            GLenum r = glClientWaitSync(q->fence, 0, 0);
            if (r == GL_TIMEOUT_EXPIRED) return 0;
        }
        query_publish(q, 1);
        return 1;
    }
    if (q->ended == QUERY_PENDING && (!q->gl || !query_collect(q))) return 0;
    query_publish(q, q->ended == QUERY_HIDDEN ? QUERY_HIDDEN : QUERY_VISIBLE);
    return 1;
}

static int answered(d3d_query *q)
{
    uint32_t a = atomic_load_explicit(&QRY_RT(q)->answer, memory_order_relaxed);
    return a >> 2 == (QRY_RT(q)->rt_serial & 0x3FFFFFFFu) && (a & 3u);
}

int d3d_query_watch(int idle)
{
    int kick = 0;
    if (query_kick_enabled) {
        d3d_query *q = query_kick_target;
        kick = !d3d_vk_active && atomic_load_explicit(&query_kick_waiting, memory_order_relaxed) &&
               q && QRY_RT(q)->rt_serial == query_kick_serial && !answered(q);
        if (kick && q->gl && q->ended == QUERY_PENDING &&
            query_end_epoch[q->gl - 1] == query_flush_epoch) {
            glFlush();
            d3d_gles_query_flushed();
            ++query_kicks;
        }
    }
    while (watch_count) {
        watched *e = &watch[watch_head];
        d3d_query *q = e->q;
        if (q && QRY_RT(q)->rt_serial == e->serial && !answered(q)) {
            if (!query_answer(q)) break;
            atomic_fetch_add_explicit(&poll_answered_idle, 1, memory_order_relaxed);
        }
        watch_head = (watch_head + 1) % watch_cap;
        --watch_count;
    }
    /* Out of records with results outstanding: hand the GPU what it has. */
    if (idle && watch_count && !watch_flushed &&
        (!d3d_vk_active || d3d_vk_query_needs_submit(watch[watch_head].q))) {
        if (d3d_vk_active) d3d_vk_query_flush(); else glFlush();
        d3d_gles_query_flushed();
        watch_flushed = 1;
    }
    return watch_count ? (kick ? 2 : 1) : 0;
}

typedef struct { d3d_query *q; uint32_t flush; } poll_args;

/* Publication may have overtaken this queued poll. Try a read before a submit;
 * only unsubmitted work belonging to this query can justify splitting a pass. */
static void run_query_poll(void *args)
{
    const poll_args *a = (const poll_args *)args;
    d3d_query *q = a->q;
    int needs_flush = !watch_flushed, kick = 0;
    if (query_kick_enabled) {
        if (!d3d_vk_active && a->flush) {
            query_kick_target = q;
            query_kick_serial = QRY_RT(q)->rt_serial;
            kick = 1;
            if (q->type == 9)
                needs_flush = q->gl && query_end_epoch[q->gl - 1] == query_flush_epoch;
        }
    }
    /* A pending result needs its end submitted once, not a tile flush on every probe. */
    if (!answered(q) && !query_answer(q) && a->flush && needs_flush &&
        (!d3d_vk_active || d3d_vk_query_needs_submit(q))) {
        if (d3d_vk_active) d3d_vk_query_flush(); else glFlush();
        d3d_gles_query_flushed();
        watch_flushed = 1;
        if (kick) ++query_kicks;
    }
    atomic_store_explicit(&QRY_RT(q)->polling, 0, memory_order_release);
}

typedef struct { d3d_query *q; int vulkan; } query_destroy_args;

static void run_query_destroy(void *args)
{
    const query_destroy_args *a = args;
    d3d_query *q = a->q;
    if (query_kick_enabled) {
        if (query_kick_target == q) query_kick_target = NULL;
    }
    watch_remove(q);
    if (!q->com.cls) rhi_refs_reclaim(((rhi_query_storage *)q)->identity.handle);
    if (a->vulkan) {
        d3d_vk_query_free(q);
        if (q->type == 9) --query_live;
        free(q);
        return;
    }
    if (q->type == 9) {
        if (q->issued && q->gl) glEndQuery(GL_ANY_SAMPLES_PASSED_CONSERVATIVE);
        query_release(q);
        --query_live;
    }
    if (q->fence) glDeleteSync(q->fence);
    free(q);
}

/* Queries created while rhi-token is on do not addref the device, so their
 * ordered destroy must not void_com_release it. The mark is a side table:
 * extracted fixtures keep the d3d_query layout they already compiled. */
static d3d_query **rhi_query_nodev;
static uint32_t rhi_query_nodev_n, rhi_query_nodev_cap;
static void rhi_query_mark_nodev(d3d_query *q)
{
    if (rhi_query_nodev_n == rhi_query_nodev_cap) {
        uint32_t cap = rhi_query_nodev_cap ? rhi_query_nodev_cap * 2u : 16u;
        d3d_query **next = (d3d_query **)realloc(rhi_query_nodev, cap * sizeof *next);
        if (!next) void_fatal("Native query device-hold table exhausted host memory");
        rhi_query_nodev = next;
        rhi_query_nodev_cap = cap;
    }
    rhi_query_nodev[rhi_query_nodev_n++] = q;
}
static int rhi_query_take_nodev(d3d_query *q)
{
    uint32_t i;
    for (i = 0; i < rhi_query_nodev_n; ++i) if (rhi_query_nodev[i] == q) {
        rhi_query_nodev[i] = rhi_query_nodev[--rhi_query_nodev_n];
        return 1;
    }
    return 0;
}
static void query_queue_destroy(d3d_query *q)
{
    /* Snapshot the backend while the device hold keeps it alive. Queue its
     * cleanup before dropping that hold on the producer: final device release
     * drains this record before renderer shutdown. Inline execution may free q. */
    d3d_device *dev = q->dev;
    int nodev = rhi_query_take_nodev(q);
    query_destroy_args a = { q, d3d_vk_active };
    d3d_rt_call(run_query_destroy, &a, sizeof a);
    if (!nodev) void_com_release(&dev->com);
}

static void query_destroy(void_com_object *o)
{
    RHI_TRACE_EVENT("resource", o->cls->name, "destroy", 0);
    d3d_query *q = (d3d_query *)o;
    query_queue_destroy(q);
}

static void run_query_create(void *args)
{
    d3d_query *q = *(d3d_query **)args;
    if (q->type == 9) ++query_live;
}

static void query_idle_init(void)
{
    static int idle_set;
    if (!idle_set) {
        char path[1100];
        snprintf(path, sizeof path, "%s/gles-query-kick", void_data_dir());
        FILE *file = fopen(path, "rb");
        query_kick_enabled = file && fgetc(file) == '1';
        if (file) fclose(file);
        void_log("[gl] query kick switch: %s", query_kick_enabled ? "on" : "off");
        snprintf(path, sizeof path, "%s/gles-query-budget", void_data_dir());
        file = fopen(path, "rb");
        if (file) {
            char value[64], *end;
            if (fgets(value, sizeof value, file)) {
                unsigned long us = strtoul(value, &end, 10);
                if (end != value && !end[strspn(end, " \t\r\n")] && us > 0 && us <= 500000)
                    query_budget_ns = (uint64_t)us * 1000;
            }
            fclose(file);
        }
        if (query_budget_ns) void_log("[gl] query budget switch: %llu", (unsigned long long)(query_budget_ns / 1000));
        else void_log("[gl] query budget switch: off");
        idle_set = 1;
        d3d_rt_set_idle(d3d_query_watch);
    }
}

RhiQuery *rhi_query_create(d3d_device *dev)
{
    query_idle_init();
    rhi_query_storage *s = calloc(1, sizeof *s);
    if (!s) void_fatal("Native query exhausted host memory");
    uint32_t guest = void_galloc(8);
    if (!guest) void_fatal("Native query guest allocation failed");
    /* Retain COM+4-style equality/interior arithmetic, but no vtable, host
     * pointer, COM index, thunk or wrapper. All consumers use typed identity. */
    MEM32(guest) = MEM32(guest + 4) = 0;
    s->identity = (RhiQuery){ .guest = guest, .refs = 1, .backend = &s->rt.q };
    s->identity.handle = rhi_refs_create(RHI_REF_QUERY, guest, guest + 4, &s->identity, 8);
    s->rt.q.dev = dev;
    if (rhi_token_active()) rhi_query_mark_nodev(&s->rt.q);
    else void_com_addref(&dev->com);
    s->rt.q.type = 9;
    d3d_query *q = &s->rt.q;
    d3d_rt_call(run_query_create, &q, sizeof q);
    return &s->identity;
}

uint32_t rhi_query_release(RhiQuery *query)
{
    if (--query->refs) return query->refs;
    d3d_query *q = query->backend;
    rhi_refs_retire(query->guest, RHI_REF_QUERY);
    void_gfree(query->guest);
    /* All previous Issue/poll records still own their backend pointer. Watch
     * entries and Vulkan readback pointers are detached by ordered destroy. */
    query_queue_destroy(q);
    return 0;
}

uint32_t d3d_query_create(d3d_device *dev, uint32_t type)
{
    query_idle_init();
    d3d_query *q = (d3d_query *)calloc(1, sizeof(rhi_query_storage));
    q->dev = dev;
    if (rhi_token_active()) rhi_query_mark_nodev(q);
    else void_com_addref(&dev->com);
    q->type = type;
    d3d_rt_call(run_query_create, &q, sizeof q);
    uint32_t guest = rhi_publish(&q->com, &query_class);
    if (!query_get_data_entry) query_get_data_entry = MEM32(query_class.vtable + 28);
    q->com.destroy = query_destroy;
    return guest;
}

COM_METHOD(qry, QueryInterface, 3)
{
    if (void_guid_equal(ARG(1), IID_IDirect3DQuery9) || void_guid_equal(ARG(1), IID_IUnknown)) {
        void_com_addref(&QRY->com); MEM32(ARG(2)) = THIS_; return 0;
    }
    MEM32(ARG(2)) = 0;
    return E_NOINTERFACE_;
}
COM_METHOD(qry, AddRef, 1) { return void_com_addref(&QRY->com); }
COM_METHOD(qry, Release, 1) { return rhi_release_object(&QRY->com); }
COM_METHOD(qry, GetDevice, 2) { d3d_query *q = QRY; void_com_addref(&q->dev->com); MEM32(ARG(1)) = q->dev->com.guest; return D3D_OK; }
COM_METHOD(qry, GetType, 1) { return QRY->type; }
COM_METHOD(qry, GetDataSize, 1) { d3d_query *q = QRY; return q->type == 4 ? 16u : 4u; }

void d3d_gles_query_log(uint32_t frame, uint32_t frames, uint64_t sleep_ns);
void d3d_gles_query_log(uint32_t frame, uint32_t frames, uint64_t sleep_ns)
{
    static uint64_t last_kicks, last_sleep, last_fallbacks;
    uint64_t fallbacks = atomic_load_explicit(&query_budget_fallbacks, memory_order_relaxed);
    if (frames)
        void_log("[gl] query frame %u: %.2f kicks/frame, %.3f game-thread query wait ms/frame, %.2f fallbacks/frame",
                 frame, (double)(query_kicks - last_kicks) / frames,
                 (double)(sleep_ns - last_sleep) / 1e6 / frames,
                 (double)(fallbacks - last_fallbacks) / frames);
    last_kicks = query_kicks;
    last_sleep = sleep_ns;
    last_fallbacks = fallbacks;
}
static _Thread_local unsigned query_pending_spins;
/* The game's polls, for the frame statistics: GetData calls of occlusion and
 * event queries, those still pending (with FLUSH), polls handed over, sleeps. */
static uint64_t poll_calls[2], poll_pending[2], poll_pending_flush[2], poll_recorded, poll_sleep_ns;
uint64_t d3d_query_sleep_ns(void) { return poll_sleep_ns; }
static uint32_t query_pending_result(d3d_query *q, uint32_t flags)
{
    if (!(flags & 1u)) { query_pending_spins = 0; return S_FALSE_D3D; }
    if (query_pending_spins < 8) { ++query_pending_spins; return S_FALSE_D3D; }
    /* Keep eight fast probes in every mode; the startup render-wakeup switch
     * selects legacy 50 us sleep, POLL publication wait, or adaptive handoff. */
    uint64_t start = void_monotonic_ns();
    void_blocking_begin();
    d3d_rt_query_wait(&QRY_RT(q)->answer, QRY_RT(q)->serial);
    void_blocking_end();
    poll_sleep_ns += void_monotonic_ns() - start;
    return S_FALSE_D3D;
}

void d3d_rhi_log(uint32_t frames);   /* d3d9_device.c, rhi_native.inc */
void d3d_query_log(uint32_t frames);
void d3d_query_log(uint32_t frames)
{
    static uint64_t last[9];
    uint64_t now[9] = { poll_calls[0], poll_pending[0], poll_pending_flush[0], poll_calls[1], poll_pending[1],
                        poll_pending_flush[1], poll_recorded, poll_sleep_ns, atomic_load(&poll_answered_idle) };
    if (frames)
        void_log("[rt] queries per frame: occlusion %.0f polls, %.0f pending (%.0f flush); event %.0f polls, %.0f pending "
                 "(%.0f flush); %.0f handed over, %.0f answered unasked; %.2f ms asleep",
                 (double)(now[0] - last[0]) / frames, (double)(now[1] - last[1]) / frames, (double)(now[2] - last[2]) / frames,
                 (double)(now[3] - last[3]) / frames, (double)(now[4] - last[4]) / frames, (double)(now[5] - last[5]) / frames,
                 (double)(now[6] - last[6]) / frames, (double)(now[8] - last[8]) / frames,
                 (double)(now[7] - last[7]) / 1e6 / frames);
    memcpy(last, now, sizeof last);
    if (frames) d3d_rhi_log(frames);
}

typedef struct { d3d_query *q; uint32_t flags, serial; } issue_args;

static void run_query_issue(void *args)
{
    const issue_args *a = (const issue_args *)args;
    d3d_query *q = a->q;
    uint32_t flags = a->flags;
    QRY_RT(q)->rt_serial = a->serial;
    if (d3d_vk_active) {
        if (d3d_vk_query_issue(q, flags)) watch_push(q);
        return;
    }
    if (q->type == 9) {
        if (flags & 2u) {
            if (q->issued && q->gl) glEndQuery(GL_ANY_SAMPLES_PASSED_CONSERVATIVE);
            if (!q->gl) q->gl = query_take(q);
            if (q->gl) glBeginQuery(GL_ANY_SAMPLES_PASSED_CONSERVATIVE, query_names[q->gl - 1]);
            q->issued = 1;
            q->ended = QUERY_NONE;
        }
        if ((flags & 1u) && q->issued) {
            if (q->gl) glEndQuery(GL_ANY_SAMPLES_PASSED_CONSERVATIVE);
            q->ended = q->gl ? QUERY_PENDING : QUERY_VISIBLE;
            q->issued = 0;
            if (q->gl) watch_push(q);
            else query_publish(q, QUERY_VISIBLE);
        }
    } else if (q->type == 8 && (flags & 1u)) {
        if (q->fence) glDeleteSync(q->fence);
        q->fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        q->ended = 1;
        watch_push(q);
    }
}

/* The game's thread keeps the issue state it answers from (game_state: 0 not
 * ended since its last begin, 1 begun, 2 ended); the render thread runs the
 * GL side and publishes the result of each end by its serial. */
static uint32_t api_query_issue(d3d_query *q, uint32_t flags)
{
    d3d_query_rt *x = QRY_RT(q);
    if (q->type == 9) {
        if (flags & 2u) x->game_state = 1;
        if ((flags & 1u) && x->game_state == 1) {
            /* GLES publishes a boolean; retain this issue's area in the same
             * sample field Vulkan uses for its actual count. Producer-owned
             * on GLES, so later viewport changes cannot alter a finished END. */
            if (!d3d_vk_active) atomic_store_explicit(&x->vk_samples,
                q->dev->st.viewport[2] * q->dev->st.viewport[3], memory_order_relaxed);
            ++x->serial; x->game_state = 2;
        }
    } else if (q->type == 8 && (flags & 1u)) {
        ++x->serial;
        x->game_state = 2;
    } else {
        return D3D_OK;
    }
    issue_args a = { q, flags, x->serial };
    d3d_rt_call(run_query_issue, &a, sizeof a);
    return D3D_OK;
}
COM_METHOD(qry, Issue, 2) { return api_query_issue(QRY, ARG(1)); }
uint32_t rhi_query_issue(RhiQuery *query, uint32_t flags)
{ return api_query_issue(query->backend, flags); }

/* The answer to the game's last end, if the render thread has published it:
 * the state, or -1. Otherwise asks it to look (once per end), and to submit
 * queued work first when the game says D3DGETDATA_FLUSH. */
static int query_result(d3d_query *q, uint32_t flags)
{
    d3d_query_rt *x = QRY_RT(q);
    uint32_t a = atomic_load_explicit(&x->answer, memory_order_acquire);
    if (query_kick_enabled) {
        /* A pending FLUSH request remains demanded through the eight fast
         * probes and timed waits, until this producer observes completion.
         * Publish before the poll record: its wake also starts short polling. */
        int pending = !(a >> 2 == (x->serial & 0x3FFFFFFFu) && (a & 3u));
        atomic_store_explicit(&query_kick_waiting, !d3d_vk_active && pending && (flags & 1u), memory_order_relaxed);
    }
    if (a >> 2 == (x->serial & 0x3FFFFFFFu) && (a & 3u)) return (int)(a & 3u);
    /* Without the thread nobody looks unasked: every poll looks. */
    if (!d3d_rt_threaded() || !atomic_exchange_explicit(&x->polling, 1, memory_order_acq_rel)) {
        poll_args p = { q, flags & 1u };
        ++poll_recorded;
        d3d_rt_call(run_query_poll, &p, sizeof p);
        d3d_rt_flush();
        a = atomic_load_explicit(&x->answer, memory_order_acquire);   /* without the thread: answered already */
        if (a >> 2 == (x->serial & 0x3FFFFFFFu) && (a & 3u)) return (int)(a & 3u);
    }
    return -1;
}

static uint32_t query_get_data_unbudgeted(d3d_query *q, uint32_t out, uint32_t size, uint32_t flags)
{
    if (q->type == 4) {
        query_pending_spins = 0;
        if (out && size >= 16) { MEM32(out) = FOURCC('C','A','C','H'); MEM32(out + 4) = 1; MEM32(out + 8) = 16; MEM32(out + 12) = 7; }
        return D3D_OK;
    }
    d3d_query_rt *x = QRY_RT(q);
    int kind = q->type == 8;
    ++poll_calls[kind];
    if (q->type == 8) {
        if (x->game_state == 2 && query_result(q, flags) < 0) {
            ++poll_pending[kind]; poll_pending_flush[kind] += flags & 1u;
            return query_pending_result(q, flags);
        }
        query_pending_spins = 0;
        if (out && size >= 4) MEM32(out) = 1;
        return D3D_OK;
    }
    int state = QUERY_NONE;
    if (x->game_state == 2 && (state = query_result(q, flags)) < 0) {
        ++poll_pending[kind]; poll_pending_flush[kind] += flags & 1u;
        return query_pending_result(q, flags);
    }
    query_pending_spins = 0;
    /* Only a measured zero hides: a query never ended counts as visible, as UE3's own timeout does.
     * GLES reports only "any samples": answer with the viewport's pixel count. */
    if (out && size >= 4) {
        if (state == QUERY_HIDDEN) MEM32(out) = 0;
        else if (state != QUERY_NONE)
            MEM32(out) = atomic_load_explicit(&x->vk_samples, memory_order_relaxed);
        else
            MEM32(out) = q->dev->st.viewport[2] * q->dev->st.viewport[3];
    }
    return D3D_OK;
}

/* Budget applies only to GLES occlusion FLUSH demand. Real render publication
 * and pool collection remain untouched: serial checks discard old watch entries,
 * and this producer-only override ignores late data until the next END. */
static uint32_t query_get_data_budgeted(d3d_query *q, uint32_t out, uint32_t size, uint32_t flags)
{
    rhi_query_storage *s = (rhi_query_storage *)q;
    d3d_query_rt *x = QRY_RT(q);
    if (!s->budget_started || s->budget_serial != x->serial) {
        s->budget_started = s->budget_visible = 0;
        s->budget_serial = x->serial;
    }
    if (s->budget_visible && x->game_state == 2) goto visible;
    if (x->game_state != 2 || !(flags & 1u))
        return query_get_data_unbudgeted(q, out, size, flags);
    if (!s->budget_started) {
        s->budget_start = void_monotonic_ns();
        s->budget_started = 1;
    }
    if (query_result(q, flags) >= 0)
        return query_get_data_unbudgeted(q, out, size, flags);
    ++poll_calls[0]; ++poll_pending[0]; ++poll_pending_flush[0];
    uint64_t now = void_monotonic_ns();
    uint64_t elapsed = now - s->budget_start;
    if (elapsed >= query_budget_ns) {
        s->budget_visible = 1;
        atomic_fetch_add_explicit(&query_budget_fallbacks, 1, memory_order_relaxed);
        query_pending_spins = 0;
        goto visible;
    }
    if (query_pending_spins < 8) { ++query_pending_spins; return S_FALSE_D3D; }
    /* Do not enter the ordinary 2 ms publication wait for a sub-ms budget.
     * Yield the guest machine for at most 50 us (or the remaining budget).
     * Scheduling/reacquisition can overshoot, but the next poll never reparks
     * after the budget expires. Actual GPU results win until fallback commits. */
    uint64_t remaining = query_budget_ns - elapsed;
    struct timespec nap = { 0, (long)(remaining < 50000 ? remaining : 50000) };
    void_blocking_begin();
    nanosleep(&nap, NULL);
    void_blocking_end();
    poll_sleep_ns += void_monotonic_ns() - now;
    return S_FALSE_D3D;
visible:
    /* INT32_MAX means a fully visible primitive even for a zero-sized
     * viewport; unlike a stale small count it cannot bias coverage downward. */
    if (out && size >= 4) MEM32(out) = 0x7fffffffu;
    return D3D_OK;
}

static uint32_t api_query_get_data(d3d_query *q, uint32_t out, uint32_t size, uint32_t flags)
{
    if (query_budget_ns && !d3d_vk_active && q->type == 9)
        return query_get_data_budgeted(q, out, size, flags);
    return query_get_data_unbudgeted(q, out, size, flags);
}

COM_METHOD(qry, GetData, 4)
{
    return api_query_get_data(QRY, ARG(1), ARG(2), ARG(3));
}

uint32_t rhi_query_get_data(RhiQuery *query, uint32_t out, uint32_t size, uint32_t flags)
{
    uint32_t result = api_query_get_data(query->backend, out, size, flags);
    if (__builtin_expect(rhi_trace_enabled, 0))
        rhi_query_count(result == D3D_OK ? RHI_QUERY_READY : RHI_QUERY_PENDING);
    return result;
}

int rhi_query_available(RhiQuery *query)
{
    d3d_query_rt *x = QRY_RT(query->backend);
    uint32_t a = atomic_load_explicit(&x->answer, memory_order_acquire);
    return x->game_state != 2 || (a >> 2 == (x->serial & 0x3FFFFFFFu) && (a & 3u));
}

int rhi_query_snapshot(uint32_t ref, RhiQuerySnapshot *out)
{
    if (ref < 4 || !query_class.vtable || MEM32(ref - 4) != query_class.vtable) return 0;
    d3d_query *q = rhi_guest_object(ref - 4);
    if (q->com.cls != &query_class || q->type != 9) return 0;
    d3d_query_rt *x = QRY_RT(q);
    uint32_t a = atomic_load_explicit(&x->answer, memory_order_acquire);
    uint32_t state = a & 3u;
    *out = (RhiQuerySnapshot){ .refs = (uint32_t)q->com.refs, .serial = x->serial,
        .state = (uint32_t)x->game_state,
        .ready = x->game_state != 2 || (a >> 2 == (x->serial & 0x3FFFFFFFu) && state),
        .value = x->game_state != 2 ? q->dev->st.viewport[2] * q->dev->st.viewport[3] :
            state == QUERY_HIDDEN ? 0 : atomic_load_explicit(&x->vk_samples, memory_order_relaxed) };
    return 1;
}

int d3d_rhi_query_get_data(uint32_t query, uint32_t table, uint32_t method,
                          uint32_t out, uint32_t size, uint32_t *result)
{
    if (!query_get_data_entry || table != query_class.vtable || method != query_get_data_entry) return 0;
    d3d_query *q = rhi_guest_object(query);
    if (q->com.cls != &query_class) return 0;
    *result = api_query_get_data(q, out, size, 1);
    return 1;
}

static const void_fn query_methods[] = { qry_QueryInterface, qry_AddRef, qry_Release, qry_GetDevice, qry_GetType,
    qry_GetDataSize, qry_Issue, qry_GetData };
static void_com_class query_class = { "IDirect3DQuery9", 8, query_methods, 0 };

/* ============================================================= state blocks */
static void_com_class stateblock_class;
#define SB ((d3d_stateblock *)rhi_guest_object(THIS_))

void d3d_stateblock_apply(d3d_stateblock *sb);

/* Pixel and vertex state membership, from the D3D9 documentation. */
static const uint8_t pixel_rs[] = {7,9,14,15,16,19,20,23,24,25,26,27,34,35,36,37,38,48,52,53,54,55,56,57,58,59,60,
    128,129,130,131,132,133,134,135,168,170,171,174,175,176,185,186,187,188,189,190,191,192,193,194,195,198,199,200,201,
    202,203,204,205,206,207,208,209};
static const uint8_t vertex_rs[] = {9,28,29,35,36,37,38,48,136,137,139,140,141,142,143,145,146,147,148,151,152,154,155,
    156,157,158,159,160,161,162,163,166,167,170,172,173,178,179,180,181,182,183,184,185,186,187,188,189};

static void stateblock_destroy(void_com_object *o)
{
    RHI_TRACE_EVENT("resource", o->cls->name, "destroy", 0);
    d3d_stateblock *sb = (d3d_stateblock *)o;
    d3d_state_release(&sb->state);
    free(sb);
}

uint32_t d3d_stateblock_create(d3d_device *dev, uint32_t type)
{
    d3d_stateblock *sb = (d3d_stateblock *)calloc(1, sizeof *sb);
    sb->dev = dev;
    if (type == 1 || type == 2) {                  /* ALL, PIXELSTATE */
        if (type == 1) memset(sb->rec_rs, 1, sizeof sb->rec_rs);
        else for (size_t i = 0; i < sizeof pixel_rs; ++i) sb->rec_rs[pixel_rs[i]] = 1;
        for (int i = 0; i < 20; ++i) for (int k = 0; k < 14; ++k) sb->rec_ss[i][k] = 1;
        for (int i = 0; i < 8; ++i) for (int k = 0; k < 33; ++k) sb->rec_tss[i][k] = 1;
        memset(sb->rec_ps_f, 1, sizeof sb->rec_ps_f);
        memset(sb->rec_ps_i, 1, sizeof sb->rec_ps_i);
        memset(sb->rec_ps_b, 1, sizeof sb->rec_ps_b);
        sb->rec_ps = 1;
    }
    if (type == 1 || type == 3) {                  /* ALL, VERTEXSTATE */
        if (type == 3) for (size_t i = 0; i < sizeof vertex_rs; ++i) sb->rec_rs[vertex_rs[i]] = 1;
        memset(sb->rec_vs_f, 1, sizeof sb->rec_vs_f);
        memset(sb->rec_vs_i, 1, sizeof sb->rec_vs_i);
        memset(sb->rec_vs_b, 1, sizeof sb->rec_vs_b);
        memset(sb->rec_light, 1, sizeof sb->rec_light);
        sb->rec_vs = 1; sb->rec_decl = 1; sb->rec_fvf = 1;
        for (int i = 16; i < 20; ++i) for (int k = 0; k < 14; ++k) sb->rec_ss[i][k] = 1;
    }
    if (type == 1) {
        memset(sb->rec_tex, 1, sizeof sb->rec_tex);
        memset(sb->rec_stream, 1, sizeof sb->rec_stream);
        memset(sb->rec_transform, 1, sizeof sb->rec_transform);
        memset(sb->rec_clip, 1, sizeof sb->rec_clip);
        sb->rec_viewport = sb->rec_scissor = sb->rec_indices = sb->rec_material = 1;
    }
    uint32_t guest = rhi_publish(&sb->com, &stateblock_class);
    sb->com.destroy = stateblock_destroy;
    if (type) d3d_stateblock_capture(sb);
    return guest;
}

void d3d_stateblock_capture(d3d_stateblock *sb)
{
    /* Capture copies the recorded categories. The block holds references on
     * the objects it names, as D3D9 state blocks do (Wine increments them in
     * wined3d_stateblock_capture): a texture released after capture stays
     * valid for Apply. */
    d3d_state *src = &sb->dev->st, *s = &sb->state;
    for (int i = 0; i < 256; ++i) if (sb->rec_rs[i]) s->rs[i] = src->rs[i];
    for (int i = 0; i < 20; ++i) for (int k = 0; k < 14; ++k) if (sb->rec_ss[i][k]) s->ss[i][k] = src->ss[i][k];
    for (int i = 0; i < 8; ++i) for (int k = 0; k < 33; ++k) if (sb->rec_tss[i][k]) s->tss[i][k] = src->tss[i][k];
    for (int i = 0; i < 20; ++i) if (sb->rec_tex[i]) d3d_ref_set(&s->textures[i], src->textures[i]);
    for (int i = 0; i < 16; ++i) if (sb->rec_stream[i]) {
        rhi_buffer_ref_set(&s->streams[i], src->streams[i]); s->stream_offset[i] = src->stream_offset[i];
        s->stream_stride[i] = src->stream_stride[i]; s->stream_freq[i] = src->stream_freq[i];
    }
    for (int i = 0; i < 256; ++i) if (sb->rec_vs_f[i]) memcpy(s->vs_f[i], src->vs_f[i], 16);
    for (int i = 0; i < 224; ++i) if (sb->rec_ps_f[i]) memcpy(s->ps_f[i], src->ps_f[i], 16);
    for (int i = 0; i < 16; ++i) {
        if (sb->rec_vs_i[i]) memcpy(s->vs_i[i], src->vs_i[i], 16);
        if (sb->rec_ps_i[i]) memcpy(s->ps_i[i], src->ps_i[i], 16);
        if (sb->rec_vs_b[i]) s->vs_b[i] = src->vs_b[i];
        if (sb->rec_ps_b[i]) s->ps_b[i] = src->ps_b[i];
    }
    for (int i = 0; i < 512; ++i) if (sb->rec_transform[i]) memcpy(s->transforms[i], src->transforms[i], 64);
    if (sb->rec_viewport) { memcpy(s->viewport, src->viewport, 16); memcpy(s->viewport_z, src->viewport_z, 8); }
    if (sb->rec_scissor) memcpy(s->scissor, src->scissor, 16);
    if (sb->rec_indices) rhi_buffer_ref_set(&s->indices, src->indices);
    if (sb->rec_decl) d3d_ref_set(&s->decl, src->decl);
    if (sb->rec_fvf) s->fvf = src->fvf;
    if (sb->rec_vs) d3d_ref_set(&s->vs, src->vs);
    if (sb->rec_ps) d3d_ref_set(&s->ps, src->ps);
    if (sb->rec_material) memcpy(s->material, src->material, 68);
    for (int i = 0; i < 8; ++i) if (sb->rec_light[i]) { memcpy(s->lights[i], src->lights[i], 104); s->light_enable[i] = src->light_enable[i]; }
    for (int i = 0; i < 6; ++i) if (sb->rec_clip[i]) memcpy(s->clip_planes[i], src->clip_planes[i], 16);
}

COM_METHOD(sb, QueryInterface, 3)
{
    if (void_guid_equal(ARG(1), IID_IDirect3DStateBlock9) || void_guid_equal(ARG(1), IID_IUnknown)) {
        void_com_addref(&SB->com); MEM32(ARG(2)) = THIS_; return 0;
    }
    MEM32(ARG(2)) = 0;
    return E_NOINTERFACE_;
}
COM_METHOD(sb, AddRef, 1) { return void_com_addref(&SB->com); }
COM_METHOD(sb, Release, 1) { return rhi_release_object(&SB->com); }
COM_METHOD(sb, GetDevice, 2) { d3d_stateblock *s = SB; void_com_addref(&s->dev->com); MEM32(ARG(1)) = s->dev->com.guest; return D3D_OK; }
COM_METHOD(sb, Capture, 1) { d3d_stateblock_capture(SB); return D3D_OK; }
COM_METHOD(sb, Apply, 1) { d3d_stateblock_apply(SB); return D3D_OK; }
static const void_fn stateblock_methods[] = { sb_QueryInterface, sb_AddRef, sb_Release, sb_GetDevice, sb_Capture, sb_Apply };
static void_com_class stateblock_class = { "IDirect3DStateBlock9", 6, stateblock_methods, 0 };

/* ============================================================== swap chain */
typedef struct { void_com_object com; d3d_device *dev; } swapchain_t;
#define SC ((swapchain_t *)rhi_guest_object(THIS_))
COM_METHOD(sc, QueryInterface, 3)
{
    if (void_guid_equal(ARG(1), IID_IDirect3DSwapChain9) || void_guid_equal(ARG(1), IID_IUnknown)) {
        void_com_addref(&SC->com); MEM32(ARG(2)) = THIS_; return 0;
    }
    MEM32(ARG(2)) = 0;
    return E_NOINTERFACE_;
}
COM_METHOD(sc, AddRef, 1) { return void_com_addref(&SC->com); }
COM_METHOD(sc, Release, 1) { return rhi_release_object(&SC->com); }
COM_METHOD(sc, Present, 6)
{
    swapchain_t *s = SC;
    { extern void ut3_adpf_work_end(void); ut3_adpf_work_end(); }
    d3d_gl_present(s->dev);
    ++s->dev->frame;
    d3d_gl_frame_pace();
    if (recomp_yield_hook) recomp_yield_hook();
    return D3D_OK;
}
COM_METHOD(sc, GetFrontBufferData, 2) { return D3DERR_INVALIDCALL; }
COM_METHOD(sc, GetBackBuffer, 4)
{
    swapchain_t *s = SC;
    void_com_addref(&s->dev->backbuffer->com);
    MEM32(ARG(3)) = s->dev->backbuffer->com.guest;
    return D3D_OK;
}
COM_METHOD(sc, GetRasterStatus, 2) { MEM32(ARG(1)) = 0; MEM32(ARG(1) + 4) = 0; return D3D_OK; }
COM_METHOD(sc, GetDisplayMode, 2)
{
    swapchain_t *s = SC;
    uint32_t out = ARG(1);
    MEM32(out) = s->dev->pp[0]; MEM32(out + 4) = s->dev->pp[1]; MEM32(out + 8) = 60; MEM32(out + 12) = 22;
    return D3D_OK;
}
COM_METHOD(sc, GetDevice, 2) { swapchain_t *s = SC; void_com_addref(&s->dev->com); MEM32(ARG(1)) = s->dev->com.guest; return D3D_OK; }
COM_METHOD(sc, GetPresentParameters, 2)
{
    swapchain_t *s = SC;
    for (int i = 0; i < 14; ++i) MEM32(ARG(1) + 4u * (uint32_t)i) = s->dev->pp[i];
    return D3D_OK;
}
static const void_fn swapchain_methods[] = { sc_QueryInterface, sc_AddRef, sc_Release, sc_Present, sc_GetFrontBufferData,
    sc_GetBackBuffer, sc_GetRasterStatus, sc_GetDisplayMode, sc_GetDevice, sc_GetPresentParameters };
static void_com_class swapchain_class = { "IDirect3DSwapChain9", 10, swapchain_methods, 0 };

uint32_t d3d_swapchain_create(d3d_device *dev)
{
    swapchain_t *s = (swapchain_t *)calloc(1, sizeof *s);
    s->dev = dev;
    return rhi_publish(&s->com, &swapchain_class);
}
