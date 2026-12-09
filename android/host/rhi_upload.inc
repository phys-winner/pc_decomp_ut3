/* RH13: typed frontends share the pitch/cache/conversion/upload kernels above.
 * Unlock publishes owned bytes before guest reuse; ordered destruction follows
 * uploads, and Vulkan image lifetime remains protected by vk_defer fences. */
static void texture_dirty(d3d_texture *t, uint32_t face, uint32_t level, const uint32_t *rect)
{
    RhiTexture *n = rhi_texture_find(t->com.guest);
    if (!n || face >= (uint32_t)t->faces || level >= t->levels) return;
    TextureDirty *d = n->dirty + face * t->levels + level;
    if (!rect) { d->valid = 2; return; }
    if (d->valid == 2) return;
    if (!d->valid) memcpy(d->rect, rect, sizeof d->rect);
    else for (unsigned i = 0; i < 4; ++i)
        d->rect[i] = i < 2 ? (rect[i] < d->rect[i] ? rect[i] : d->rect[i]) :
                            (rect[i] > d->rect[i] ? rect[i] : d->rect[i]);
    d->valid = 1;
}
static void texture_mark_mips(d3d_texture *t, uint32_t face, uint32_t level, const uint32_t *rect)
{
    uint32_t end = level ? level + 1 : t->levels;
    for (uint32_t l = level; l < end; ++l) {
        uint32_t r[4];
        if (rect) for (unsigned i = 0; i < 4; ++i) {
            uint32_t scale = 1u << (l - level);
            r[i] = (uint32_t)(((uint64_t)rect[i] + (i < 2 ? 0 : scale - 1)) / scale);
        }
        texture_dirty(t, face, l, rect ? r : NULL);
    }
}

static void texture_mark_surface(d3d_surface *s, const uint32_t *rect)
{
    texture_mark_mips(s->container, s->face, s->level, rect);
}

static uint32_t texture_add_dirty(d3d_texture *t, uint32_t face, uint32_t rect)
{
    if (face >= (uint32_t)t->faces) return D3DERR_INVALIDCALL;
    uint32_t r[4];
    if (rect) {
        for (unsigned i = 0; i < 4; ++i) r[i] = MEM32(rect + 4*i);
        if (r[0] >= r[2] || r[1] >= r[3] || r[2] > t->width || r[3] > t->height)
            return D3DERR_INVALIDCALL;
    }
    texture_mark_mips(t, face, 0, rect ? r : NULL);
    return D3D_OK;
}

static uint32_t texture_lock_native(d3d_texture *t, uint32_t face, uint32_t level,
    uint32_t out, uint32_t rect, uint32_t flags)
{
    if (!t || !out || level >= t->levels || face >= (uint32_t)t->faces) return D3DERR_INVALIDCALL;
    d3d_surface *s = texture_surface_view(t, face, level);
    if (!s || !s->fmt) return D3DERR_INVALIDCALL;
    uint32_t r[4] = {0, 0, s->width, s->height};
    if (rect) for (unsigned i = 0; i < 4; ++i) r[i] = MEM32(rect + 4*i);
    if (r[0] >= r[2] || r[1] >= r[3] || r[2] > s->width || r[3] > s->height ||
        ((flags & D3DLOCK_DISCARD) && (rect || (flags & D3DLOCK_READONLY))) ||
        (s->fmt->block_bytes && ((r[0] & 3u) || (r[1] & 3u) ||
          ((r[2] & 3u) && r[2] != s->width) || ((r[3] & 3u) && r[3] != s->height))))
        return D3DERR_INVALIDCALL;
    uint32_t result = texture_surface_lock(s, out, rect, flags);
    if (!result) {
        if (rhi_texture_trace_uploads) texture_lock_trace(flags);
        if (!(flags & (D3DLOCK_READONLY | D3DLOCK_NO_DIRTY_UPDATE)))
            texture_mark_surface(s, rect ? r : NULL);
    }
    return result;
}

static uint32_t texture_lock_checked(d3d_texture *t, uint32_t face, uint32_t level,
    uint32_t out, uint32_t rect, uint32_t flags)
{
    uint32_t pitch = 0, offset = 0, prior = 0, size = 0, box[4] = {0};
    int persistent = 0;
    int valid = t && t->fmt && out && face < (uint32_t)t->faces && level < t->levels;
    if (valid) {
        uint32_t w = t->width >> level, h = t->height >> level;
        uint32_t index = face*t->levels + level;
        if (!w) w = 1;
        if (!h) h = 1;
        box[2] = w; box[3] = h;
        if (rect) for (unsigned i = 0; i < 4; ++i) box[i] = MEM32(rect + i*4);
        const d3d_surface *s = t->surfaces[index];
        uint32_t unit = t->fmt->block_bytes ? 4 : 1;
        uint32_t bytes = t->fmt->block_bytes ? t->fmt->block_bytes : t->fmt->bits / 8;
        pitch = ((w + unit - 1) / unit) * bytes;
        size = pitch * ((h + unit - 1) / unit);
        offset = box[1]/unit * pitch + box[0]/unit * bytes;
        persistent = (s && s->sysmem) || t->sysmem;
        prior = s && s->sysmem ? s->sysmem : t->sysmem ? t->sysmem[index] : 0;
        valid = !(s && s->locked) && box[0] < box[2] && box[1] < box[3] && box[2] <= w && box[3] <= h &&
            (!(flags & D3DLOCK_DISCARD) || (!rect && !(flags & D3DLOCK_READONLY))) &&
            !(box[0] % unit || box[1] % unit || (box[2] % unit && box[2] != w) || (box[3] % unit && box[3] != h));
    }
    uint32_t result = texture_lock_native(t, face, level, out, rect, flags);
    int equal = result == (valid ? D3D_OK : D3DERR_INVALIDCALL);
    if (valid && !result) {
        const d3d_surface *s = t->surfaces[face*t->levels + level];
        uint32_t address = MEM32(out + 4) - offset;
        equal = s && MEM32(out) == pitch && address == s->lock_mem && void_vm_readable(address, size) &&
            s->locked == (persistent ? 1 : 2) && s->lock_flags == flags && s->lock_whole == !rect &&
            !memcmp(s->lock_rect, box, sizeof box) && (!prior || address == prior) &&
            (!t->sysmem || address == t->sysmem[face*t->levels + level]);
    }
    rhi_texture_check(equal);
    return result;
}

static uint32_t (*texture_lock_route)(d3d_texture *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) = texture_lock_native;
uint32_t rhi_texture_lock(d3d_texture *t, uint32_t face, uint32_t level, uint32_t out, uint32_t rect, uint32_t flags)
{
    return texture_lock_route(t, face, level, out, rect, flags);
}
uint32_t rhi_texture_unlock(d3d_texture *t, uint32_t face, uint32_t level)
{
    if (!t || level >= t->levels || face >= (uint32_t)t->faces) return D3DERR_INVALIDCALL;
    d3d_surface *s = t->surfaces[face * t->levels + level];
    return s ? texture_surface_unlock(s) : D3DERR_INVALIDCALL;
}
/* UpdateSurface uses source pitch and never borrows the destination lock. */
typedef struct {
    uint32_t mem, offset, x, y, w, h;
} TextureSurfaceCopy;

static uint32_t surface_copy_memory(const d3d_surface *s)
{
    if (s->sysmem) return s->sysmem;
    const d3d_texture *t = s->container;
    return t && t->sysmem ? t->sysmem[s->face * t->levels + s->level] : 0;
}

static int surface_copy_supported(const d3d_surface *src, const d3d_surface *dst)
{
    return src && dst && src->fmt && dst->fmt && src->format == dst->format &&
        src->pool == D3DPOOL_SYSTEMMEM && dst->pool == D3DPOOL_DEFAULT &&
        !src->locked && !dst->locked && !src->multisample && !dst->multisample &&
        !src->fmt->depth && !((src->usage | dst->usage) & D3DUSAGE_DEPTHSTENCIL) &&
        (!src->container || src->container->target != GL_TEXTURE_3D) &&
        (dst->container ? dst->container->target != GL_TEXTURE_3D && TEX_RT(dst->container)->has_gl &&
            (!dst->container->native || dst->container->cache_active) : SURF_RT(dst)->has_gl);
}

static uint32_t texture_rect_offset(const d3d_format *f, uint32_t x, uint32_t y, uint32_t pitch)
{
    return f->block_bytes ? y/4 * pitch + x/4 * f->block_bytes : y * pitch + x * (f->bits / 8);
}

static int surface_copy_plan(d3d_surface *src, uint32_t rect, d3d_surface *dst, uint32_t point, TextureSurfaceCopy *copy)
{
    if (!surface_copy_supported(src, dst)) return 0;
    uint32_t mem = surface_copy_memory(src);
    if (!mem) return 0;
    uint32_t r[4] = {0, 0, src->width, src->height};
    if (rect) for (unsigned i = 0; i < 4; ++i) r[i] = MEM32(rect + 4*i);
    uint32_t x = point ? MEM32(point) : 0, y = point ? MEM32(point + 4) : 0;
    if (r[0] >= r[2] || r[1] >= r[3] || r[2] > src->width || r[3] > src->height ||
        x > dst->width || y > dst->height || r[2] - r[0] > dst->width - x || r[3] - r[1] > dst->height - y)
        return 0;
    uint32_t w = r[2] - r[0], h = r[3] - r[1];
    if (src->fmt->block_bytes && (((r[0] | r[1] | x | y) & 3u) ||
        ((w & 3u) && (r[2] != src->width || x+w != dst->width)) ||
        ((h & 3u) && (r[3] != src->height || y+h != dst->height)))) return 0;
    *copy = (TextureSurfaceCopy){mem, texture_rect_offset(src->fmt, r[0], r[1], src->pitch), x, y, w, h};
    return 1;
}

uint32_t rhi_texture_update_surface(d3d_surface *src, uint32_t rect, d3d_surface *dst, uint32_t point)
{
    TextureSurfaceCopy c;
    /* The lifted-facing device returns success even for a rejected copy. */
    if (!surface_copy_plan(src, rect, dst, point, &c)) return D3D_OK;
    const d3d_format *f = src->fmt;
    const uint8_t *data = GPTR(c.mem + c.offset);
    if (dst->container) {
        d3d_texture_upload_rect(dst->container, dst->face, dst->level, c.x, c.y, c.w, c.h, data, src->pitch);
        texture_mark_mips(dst->container, dst->face, 0, NULL);
    } else {
        uint32_t rows = d3d_format_rows(f, c.h), row = d3d_format_pitch(f, c.w);
        uint32_t bytes = dst->pitch * (rows - 1u) + row;
        if (texture_upload_comparison == 2) {
            texture_observe_intent((RhiTextureUpload){(d3d_texture *)dst,0,0,c.x,c.y,c.w,c.h,src->pitch}, f, 1, data);
            texture_expect_record(f, 1);
        }
        surface_upload_args *a = d3d_rt_begin(run_surface_upload, sizeof *a + bytes);
        *a = (surface_upload_args){dst, c.x, c.y, c.w, c.h};
        memset(a + 1, 0, bytes);
        for (uint32_t i = 0; i < rows; ++i) memcpy((uint8_t *)(a+1) + i*dst->pitch, data + i*src->pitch, row);
        if (texture_upload_comparison == 2)
            texture_observe_record((RhiTextureUpload){(d3d_texture *)a->s,0,0,a->x,a->y,a->w,a->h,dst->pitch}, f, 1, a + 1, 0);
        if (rhi_texture_trace_uploads) rhi_texture_event(RHI_TEX_BYTES, bytes);
        d3d_rt_commit();
    }
    return D3D_OK;
}

static uint32_t texture_mip_dim(uint32_t size, uint32_t level)
{
    uint32_t dim = size >> level;
    return dim ? dim : 1;
}

static int texture_copy_supported(const d3d_texture *src, const d3d_texture *dst)
{
    return src && dst && src->rtype == dst->rtype && src->faces == dst->faces && src->format == dst->format &&
        src->fmt && dst->fmt && !src->fmt->depth && src->pool == D3DPOOL_SYSTEMMEM &&
        dst->pool == D3DPOOL_DEFAULT && src->sysmem && TEX_RT(dst)->has_gl &&
        (!dst->native || dst->cache_active) &&
        (!(src->usage & D3DUSAGE_AUTOGENMIPMAP) || (dst->usage & D3DUSAGE_AUTOGENMIPMAP));
}

static int texture_copy_chain(d3d_texture *src, d3d_texture *dst, uint32_t *skip, uint32_t *count)
{
    if (!texture_copy_supported(src, dst)) return 0;
    *count = (dst->usage & D3DUSAGE_AUTOGENMIPMAP) ? 1 : dst->levels;
    if (src->levels < *count) return 0;
    *skip = src->levels - *count;
    if ((dst->usage & D3DUSAGE_AUTOGENMIPMAP) && src->width == dst->width &&
        src->height == dst->height && src->depth == dst->depth) *skip = 0;
    for (uint32_t l = 0; l < *count; ++l) {
        uint32_t sl = *skip + l;
        if (texture_mip_dim(src->width, sl) != texture_mip_dim(dst->width, l) ||
            texture_mip_dim(src->height, sl) != texture_mip_dim(dst->height, l) ||
            texture_mip_dim(src->depth, sl) != texture_mip_dim(dst->depth, l)) return 0;
    }
    return 1;
}

static int texture_copy_rect(const d3d_texture *t, uint32_t level, const TextureDirty *d, uint32_t r[4])
{
    if (d && !d->valid) return 0;
    uint32_t w = texture_mip_dim(t->width, level), h = texture_mip_dim(t->height, level);
    r[0] = r[1] = 0; r[2] = w; r[3] = h;
    if (d && d->valid == 1 && t->target != GL_TEXTURE_3D) {
        memcpy(r, d->rect, sizeof d->rect);
        if (t->fmt->block_bytes) {
            r[0] &= ~3u; r[1] &= ~3u;
            r[2] = (r[2] + 3u) & ~3u; r[3] = (r[3] + 3u) & ~3u;
        }
        if (r[2] > w) r[2] = w;
        if (r[3] > h) r[3] = h;
    }
    return r[0] < r[2] && r[1] < r[3];
}

uint32_t rhi_texture_update(d3d_texture *src, d3d_texture *dst)
{
    uint32_t skip, count;
    if (!texture_copy_chain(src, dst, &skip, &count)) return D3DERR_INVALIDCALL;
    RhiTexture *n = rhi_texture_find(src->com.guest);
    RhiTexture *target = (RhiTexture *)dst;
    unsigned faces = 0;
    for (uint32_t face = 0; face < (uint32_t)src->faces; ++face)
        for (uint32_t l = 0; l < count; ++l) {
            uint32_t index = face * src->levels + skip + l, r[4];
            if (src->sysmem[index] && texture_copy_rect(src, skip+l, n ? n->dirty + index : NULL, r))
                faces |= 1u << face;
        }
    if (!faces) return D3D_OK;

    for (uint32_t face = 0; face < (uint32_t)src->faces; ++face) {
        if (!(faces & (1u << face))) continue;
        uint32_t base = face * src->levels + skip;
        /* Preflight a complete dirty face as a batch. Direct producers can
         * also qualify one mip at a time in texture_cache_native. */
        const utx_entry *entry = NULL;
        const d3d_native_format *native = NULL;
        if (count == dst->levels && texture_cache_eligible(dst) &&
            !(target->raw_faces & ~(1u << face)) && !(d3d_vk_active && d3d_vk_original_texture(dst->fmt))) {
            for (uint32_t l = 0; l < count; ++l) {
                uint32_t r[4], w = texture_mip_dim(dst->width, l), h = texture_mip_dim(dst->height, l);
                if (!src->sysmem[base+l] || !texture_copy_rect(src, skip+l, n ? n->dirty + base+l : NULL, r) ||
                    r[0] || r[1] || r[2] != w || r[3] != h) { entry = NULL; break; }
                const uint8_t *data = GPTR(src->sysmem[base+l]);
                if (!l) entry = void_texture_cache_find(dst->format, w, h, count, data, d3d_format_pitch(dst->fmt, w));
                if (!entry || !texture_cache_matches(dst, entry, l, w, h, data)) { entry = NULL; break; }
            }
            native = texture_cache_format(entry);
            if (native && dst->cache_active && dst->native != native) native = NULL;
        }
        if (native) {
            if (dst->cached_faces[face] != entry) texture_cache_install(dst, face, entry, native);
            target->raw_faces &= ~(1u << face);
            target->candidate[face] = entry;
            target->verified_mips[face] = UINT32_MAX >> (32 - count);
        }
        for (uint32_t l = 0; l < count; ++l) {
            uint32_t index = base + l, mem = src->sysmem[index], r[4];
            if (!mem || !texture_copy_rect(src, skip+l, n ? n->dirty + index : NULL, r)) continue;
            uint32_t pitch = d3d_format_pitch(src->fmt, texture_mip_dim(src->width, skip+l));
            const uint8_t *data = GPTR(mem + texture_rect_offset(src->fmt, r[0], r[1], pitch));
            if (!native) {
                d3d_texture_upload_rect(dst, face, l, r[0], r[1], r[2]-r[0], r[3]-r[1], data, pitch);
            } else if (texture_upload_comparison == 2) {
                texture_observe_intent((RhiTextureUpload){dst,face,l,r[0],r[1],r[2]-r[0],r[3]-r[1],pitch}, src->fmt, 1, data);
            }
        }
    }
    if (n) memset(n->dirty, 0, (size_t)src->faces * src->levels * sizeof *n->dirty);
    return D3D_OK;
}

/* The independent reference walks bottom-up and uses block coordinates. It
 * records original rows before the native producer consumes dirty state. */
static uint32_t texture_model_update(d3d_texture *src, d3d_texture *dst)
{
    if (!src || !dst || src->pool != D3DPOOL_SYSTEMMEM || !src->sysmem ||
        dst->pool != D3DPOOL_DEFAULT || !TEX_RT(dst)->has_gl || !src->fmt || !dst->fmt ||
        src->fmt->depth || src->format != dst->format || src->rtype != dst->rtype || src->faces != dst->faces ||
        (dst->native && !dst->cache_active)) return D3DERR_INVALIDCALL;
    int autogen = !!(dst->usage & D3DUSAGE_AUTOGENMIPMAP);
    uint32_t count = autogen ? 1 : dst->levels;
    if (src->levels < count || ((src->usage & D3DUSAGE_AUTOGENMIPMAP) && !autogen))
        return D3DERR_INVALIDCALL;
    uint32_t end = src->levels;
    if (autogen && src->width == dst->width && src->height == dst->height && src->depth == dst->depth) end = 1;
    for (uint32_t i = 1; i <= count; ++i) {
        uint32_t sw, sh, dw, dh;
        level_dims(src->width, src->height, end-i, &sw, &sh);
        level_dims(dst->width, dst->height, count-i, &dw, &dh);
        uint32_t sd = src->depth >> (end-i), dd = dst->depth >> (count-i);
        if (sw != dw || sh != dh || (sd ? sd : 1) != (dd ? dd : 1)) return D3DERR_INVALIDCALL;
    }
    RhiTexture *n = rhi_texture_find(src->com.guest);
    const uint32_t unit = src->fmt->block_bytes ? 4 : 1;
    const uint32_t bytes = src->fmt->block_bytes ? src->fmt->block_bytes : src->fmt->bits / 8;
    for (uint32_t face = 0; face < (uint32_t)src->faces; ++face)
        for (uint32_t i = 1; i <= count; ++i) {
            uint32_t level = end-i, index = face*src->levels + level;
            const TextureDirty *d = n ? n->dirty + index : NULL;
            if (!src->sysmem[index] || (d && !d->valid)) continue;
            uint32_t w, h;
            level_dims(src->width, src->height, level, &w, &h);
            uint32_t x = 0, y = 0, right = w, bottom = h;
            if (d && d->valid == 1 && src->rtype != D3DRTYPE_VOLUMETEXTURE) {
                x = d->rect[0]/unit*unit;
                y = d->rect[1]/unit*unit;
                uint64_t r = ((uint64_t)d->rect[2]+unit-1)/unit*unit;
                uint64_t b = ((uint64_t)d->rect[3]+unit-1)/unit*unit;
                right = r < w ? (uint32_t)r : w;
                bottom = b < h ? (uint32_t)b : h;
            }
            if (x >= right || y >= bottom) continue;
            uint32_t pitch = ((w+unit-1)/unit)*bytes, depth = src->depth >> level;
            const uint8_t *ptr = GPTR(src->sysmem[index]);
            ptr += y/unit*pitch + x/unit*bytes;
            texture_add_span(&texture_qa.model, (RhiTextureUpload){dst,face,count-i,x,y,right-x,bottom-y,pitch},
                src->fmt, depth ? depth : 1, ptr, 0);
        }
    return D3D_OK;
}

uint32_t rhi_texture_update_checked(d3d_texture *src, d3d_texture *dst)
{
    texture_qa.result = texture_model_update(src, dst);
    /* A rejected call may pass nonsensical sizes to the old producer. Even
     * on success, capture it only when destination rows fit the source. */
    int safe = !texture_qa.result;
    if (safe) for (uint32_t l = 0; l < src->levels && l < dst->levels; ++l)
        if (texture_mip_dim(src->width,l) < texture_mip_dim(dst->width,l) ||
            texture_mip_dim(src->height,l) < texture_mip_dim(dst->height,l) ||
            texture_mip_dim(src->depth,l) < texture_mip_dim(dst->depth,l)) safe = 0;
    if (safe) {
        TextureUploadRoute route = texture_upload_route;
        texture_upload_route = texture_capture_legacy;
        texture_upload_comparison = 1;
        d3d_update_texture(src, dst);
        texture_upload_route = route;
    } else texture_qa.legacy_unsafe = 1;
    texture_upload_comparison = 2;
    uint32_t result = rhi_texture_update(src, dst);
    texture_upload_compare_end(result);
    return result;
}

static void texture_model_surface(d3d_surface *src, uint32_t rect, d3d_surface *dst, uint32_t point)
{
    if (!src || !dst || src->pool != D3DPOOL_SYSTEMMEM || dst->pool != D3DPOOL_DEFAULT ||
        src->multisample || dst->multisample || src->locked || dst->locked ||
        !src->fmt || !dst->fmt || src->format != dst->format || src->fmt->depth ||
        ((src->usage | dst->usage) & D3DUSAGE_DEPTHSTENCIL) ||
        (src->container && src->container->rtype == D3DRTYPE_VOLUMETEXTURE)) return;
    const d3d_texture *t = dst->container;
    if (t ? t->rtype == D3DRTYPE_VOLUMETEXTURE || !TEX_RT(t)->has_gl || (t->native && !t->cache_active)
          : !SURF_RT(dst)->has_gl) return;
    uint32_t mem = surface_copy_memory(src);
    if (!mem) return;
    uint32_t l = rect ? MEM32(rect) : 0, u = rect ? MEM32(rect+4) : 0;
    uint32_t r = rect ? MEM32(rect+8) : src->width, b = rect ? MEM32(rect+12) : src->height;
    uint32_t x = point ? MEM32(point) : 0, y = point ? MEM32(point+4) : 0;
    uint64_t right = (uint64_t)x + r-l, bottom = (uint64_t)y + b-u;
    if (l >= r || u >= b || r > src->width || b > src->height || right > dst->width || bottom > dst->height) return;
    uint32_t unit = src->fmt->block_bytes ? 4 : 1;
    if (l%unit || u%unit || x%unit || y%unit ||
        (r%unit && r != src->width) || (b%unit && b != src->height) ||
        (right%unit && right != dst->width) || (bottom%unit && bottom != dst->height)) return;
    uint32_t bytes = src->fmt->block_bytes ? src->fmt->block_bytes : src->fmt->bits/8;
    const uint8_t *data = GPTR(mem);
    data += u/unit*src->pitch + l/unit*bytes;
    RhiTextureUpload span = {(d3d_texture *)(t ? (const void *)t : (const void *)dst),
        t ? dst->face : 0, t ? dst->level : 0, x,y,r-l,b-u,src->pitch};
    texture_add_span(&texture_qa.model, span, src->fmt, 1, data, 0);
}

uint32_t rhi_texture_update_surface_checked(d3d_surface *src, uint32_t rect, d3d_surface *dst, uint32_t point)
{
    texture_model_surface(src, rect, dst, point);
    if (src && dst && (!src->sysmem || (src->fmt && dst->fmt && src->format == dst->format &&
        dst->pitch <= src->pitch && dst->height <= src->height))) {
        uint32_t saved = dst->lock_mem;
        TextureUploadRoute route = texture_upload_route;
        texture_upload_route = texture_capture_legacy;
        texture_upload_comparison = 1;
        d3d_update_surface(src, rect, dst, point);
        texture_upload_route = route;
        dst->lock_mem = saved;
    } else texture_qa.legacy_unsafe = 1;
    texture_upload_comparison = 2;
    uint32_t result = rhi_texture_update_surface(src, rect, dst, point);
    texture_upload_compare_end(result);
    return result;
}

void rhi_texture_configure(int mode)
{
    texture_mode = mode;
    texture_mark_write = mode ? texture_mark_surface : NULL;
    texture_upload_route = mode == 2 ? texture_upload_checked : mode ? texture_upload_native : texture_upload_legacy;
    texture_lock_route = mode == 2 ? texture_lock_checked : texture_lock_native;
    surface_methods[13] = mode ? surf_LockRectNative : surf_LockRect;
    texture_methods[19] = mode ? tex_LockRectNative : tex_LockRect;
    texture_methods[20] = mode ? tex_UnlockRectNative : tex_UnlockRect;
    texture_methods[21] = mode ? tex_AddDirtyRectNative : tex_AddDirtyRect;
    cube_methods[19] = mode ? cube_LockRectNative : cube_LockRect;
    cube_methods[20] = mode ? cube_UnlockRectNative : cube_UnlockRect;
    cube_methods[21] = mode ? cube_AddDirtyRectNative : cube_AddDirtyRect;
}

void rhi_texture_enable_trace(void)
{
    if (!texture_mode) return;
    rhi_texture_trace_uploads = 1;
    if (texture_mode == 1) texture_upload_route = texture_upload_traced;
}
