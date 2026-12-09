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
#ifndef RHI_TEXTURE_HOOKS
static void native_texture_destroy(void_com_object *o);
/* RH12 canonical texture allocation and producer-only alias index.
 * The d3d_texture_rt prefix is a borrowed backend view, not a second image.
 * Resolve/readback and COM compatibility interfaces use the same allocation. */
#define RHI_TEXTURE_KIND ((RhiRefKind)9)
typedef struct TextureAlias {
    uint32_t guest;
    struct RhiTexture *texture;
    struct TextureAlias *next;
} TextureAlias;
typedef struct { uint32_t rect[4]; int valid; } TextureDirty;
struct RhiTexture {
    d3d_texture_rt storage;
    RhiHandle handle;
    TextureDirty *dirty;
    unsigned raw_faces;
    const utx_entry *candidate[6];
    uint32_t verified_mips[6];
    TextureAlias aliases[2];
};
typedef struct TextureWrapper {
    TextureAlias aliases[2];
    int native;
} TextureWrapper;
static TextureAlias *texture_aliases[1024];
static int texture_mode;
int rhi_texture_trace_uploads;
static uint64_t texture_counts[RHI_TEX_COUNTERS];
static unsigned texture_bucket(uint32_t guest) { return ((guest >> 2) * 2654435761u) >> 22; }
void rhi_texture_event(unsigned event, uint64_t count)
{
    if (event < RHI_TEX_COUNTERS && (event >= RHI_TEX_COMPARE ? texture_mode == 2 : rhi_texture_trace_uploads))
        __atomic_fetch_add(&texture_counts[event], count, __ATOMIC_RELAXED);
}
void rhi_texture_check(int equal)
{
    rhi_texture_event(RHI_TEX_COMPARE, 1);
    if (!equal) rhi_texture_event(RHI_TEX_MISMATCH, 1);
}
void rhi_texture_counters(uint64_t out[RHI_TEX_COUNTERS])
{
    for (unsigned i = 0; i < RHI_TEX_COUNTERS; ++i)
        out[i] = __atomic_load_n(&texture_counts[i], __ATOMIC_RELAXED);
}
void rhi_texture_trace(void)
{
    if (!rhi_trace_enabled) return;
    uint64_t c[RHI_TEX_COUNTERS]; rhi_texture_counters(c);
    void_log("[rhi-texture] creates=%llu locks=%llu discard=%llu readonly=%llu nooverwrite=%llu upload-bytes=%llu conversions=%llu binds=%llu compare=%llu mismatch=%llu legacy-difference=%llu",
        (unsigned long long)c[0], (unsigned long long)c[1], (unsigned long long)c[2],
        (unsigned long long)c[3], (unsigned long long)c[4], (unsigned long long)c[5],
        (unsigned long long)c[6], (unsigned long long)c[7], (unsigned long long)c[8], (unsigned long long)c[9],
        (unsigned long long)c[RHI_TEX_LEGACY_DIFFERENCE]);
}
static TextureAlias *texture_alias(uint32_t guest)
{
    for (TextureAlias *a = texture_aliases[texture_bucket(guest)]; guest && a; a = a->next)
        if (a->guest == guest) return a;
    return NULL;
}
RhiTexture *rhi_texture_find(uint32_t guest)
{
    TextureAlias *a = texture_alias(guest);
    return a ? a->texture : NULL;
}
static void texture_link(TextureAlias *a, uint32_t guest, RhiTexture *t)
{
    unsigned bucket = texture_bucket(guest);
    a->guest = guest; a->texture = t; a->next = texture_aliases[bucket]; texture_aliases[bucket] = a;
}
static void texture_unlink(TextureAlias *a)
{
    TextureAlias **p = &texture_aliases[texture_bucket(a->guest)];
    while (*p && *p != a) p = &(*p)->next;
    if (*p) *p = a->next;
}
static void texture_register(d3d_texture *t)
{
    if (rhi_texture_find(t->com.guest)) return;
    RhiTexture *n = (RhiTexture *)t;
    n->dirty = calloc((size_t)t->faces * t->levels, sizeof *n->dirty);
    if (!n->dirty) void_fatal("Native texture dirty allocation failed");
    for (unsigned i = 0; i < (unsigned)t->faces * t->levels; ++i) n->dirty[i].valid = 2;
    n->handle = rhi_refs_create(RHI_TEXTURE_KIND, t->com.guest, t->com.guest + 4, n, 16);
    texture_link(n->aliases, t->com.guest, n);
    texture_link(n->aliases + 1, t->com.guest + 4, n);
    if (rhi_texture_trace_uploads) rhi_texture_event(RHI_TEX_CREATE, 1);
}
static void texture_retire(d3d_texture *t)
{
    RhiTexture *n = rhi_texture_find(t->com.guest);
    if (!n) return;
    texture_unlink(n->aliases); texture_unlink(n->aliases + 1);
    rhi_refs_retire(t->com.guest, RHI_TEXTURE_KIND);
}
static void texture_reclaim(d3d_texture *t)
{
    if (t->com.destroy == native_texture_destroy) {
        RhiTexture *n = (RhiTexture *)t;
        if (n->handle) rhi_refs_reclaim(n->handle);
        free(n->dirty);
    }
}
struct d3d_texture *rhi_texture_resolve(uint32_t guest)
{
    RhiTexture *n = rhi_texture_find(guest);
    return n ? &n->storage.t : guest ? rhi_guest_object(guest) : NULL;
}
void rhi_texture_ref_set(void **slot, void *object)
{
    if (*slot == object) return;
    if (object) void_com_addref(object);
    void *old = *slot; *slot = object;
    if (old) {
        void_com_object *owner = old;
        if (rhi_token_owns(owner)) rhi_token_release(owner);
        else void_com_release(owner);
    }
}
void rhi_texture_adopt_wrapper(uint32_t ref, int native)
{
    if (!ref || rhi_texture_find(ref)) return;
    RhiTexture *n = rhi_texture_find(MEM32(ref - 4));
    if (!n) return;
    TextureWrapper *w = calloc(1, sizeof *w);
    if (!w) void_fatal("Native texture wrapper allocation failed");
    w->native = native;
    texture_link(w->aliases, ref - 12, n);
    texture_link(w->aliases + 1, ref, n);
}
uint32_t rhi_texture_wrapper(d3d_texture *t, uint32_t table, uint32_t flags)
{
    uint32_t base = void_galloc(16);
    if (!base) void_fatal("Native texture exhausted guest memory");
    MEM32(base) = table; MEM32(base + 4) = 1;
    MEM32(base + 8) = d3d_wrap_texture(t); MEM32(base + 12) = flags & 1u;
    rhi_texture_adopt_wrapper(base + 12, 1);
    return base + 12;
}
int rhi_texture_delete(uint32_t base, uint32_t dispose)
{
    TextureAlias *a = texture_alias(base);
    if (!a || a == a->texture->aliases || a == a->texture->aliases + 1) return 0;
    TextureWrapper *w = (TextureWrapper *)a;
    d3d_texture *t = &a->texture->storage.t;
    int native = w->native;
    texture_unlink(w->aliases); texture_unlink(w->aliases + 1); free(w);
    if (!native) return 0;
    if (rhi_token_owns(&t->com)) rhi_token_release(&t->com);
    else void_com_release(&t->com);
    if (dispose & 1u) void_gfree(base);
    else MEM32(base) = 0x019C1BF8u; /* final base vtable in the three lifted destructor bodies */
    return 1;
}
/* QA snapshots row payloads before any upload, stripping padding. Logical
 * spans are a multiset; physical records also preserve queue order. */
typedef struct TextureUploadReference {
    struct TextureUploadReference *next;
    RhiTextureUpload span;
    uint32_t rows, row, encoding;
    int matched;
    uint8_t bytes[];
} TextureUploadReference;
typedef struct { TextureUploadReference *first, *last; } TextureUploadList;
static struct {
    TextureUploadList model, legacy, native, expected, emitted;
    uint32_t result;
    int legacy_unsafe;
} texture_qa;
static int texture_upload_comparison; /* 1: legacy capture, 2: native submit */
static const TextureUploadReference *texture_intent;

static void texture_add_span(TextureUploadList *list, RhiTextureUpload span, const d3d_format *f,
    uint32_t slices, const void *vp, uint32_t encoding)
{
    uint32_t rows = f ? d3d_format_rows(f, span.h) * slices : 1;
    uint32_t row = f ? d3d_format_pitch(f, span.w) : span.pitch;
    TextureUploadReference *ref = malloc(sizeof *ref + (size_t)row * rows);
    if (!ref) void_fatal("Native texture comparison allocation failed");
    *ref = (TextureUploadReference){.span = span, .rows = rows, .row = row, .encoding = encoding};
    const uint8_t *data = vp;
    for (uint32_t i = 0; i < rows; ++i)
        memcpy(ref->bytes + (size_t)i * row, data + (size_t)i * span.pitch, row);
    if (list->last) list->last->next = ref;
    else list->first = ref;
    list->last = ref;
}

static int texture_same_span(RhiTextureUpload a, RhiTextureUpload b)
{
    return a.t == b.t && a.face == b.face && a.level == b.level && a.x == b.x &&
        a.y == b.y && a.w == b.w && a.h == b.h;
}

static int texture_same_reference(const TextureUploadReference *a, const TextureUploadReference *b)
{
    return texture_same_span(a->span, b->span) && a->rows == b->rows &&
        a->row == b->row && a->encoding == b->encoding &&
        !memcmp(a->bytes, b->bytes, (size_t)a->row * a->rows);
}

static int texture_same_list(TextureUploadList a, TextureUploadList b, int ordered)
{
    for (TextureUploadReference *r = a.first; r; r = r->next) r->matched = 0;
    for (TextureUploadReference *r = b.first; r; r = r->next) {
        TextureUploadReference *e = a.first;
        while (e && (e->matched || !texture_same_reference(e, r))) {
            if (ordered) return 0;
            e = e->next;
        }
        if (!e) return 0;
        if (ordered) a.first = e->next;
        e->matched = 1;
    }
    for (TextureUploadReference *r = a.first; r; r = r->next)
        if (!r->matched) return 0;
    return 1;
}

static void texture_free_list(TextureUploadList list)
{
    while (list.first) {
        TextureUploadReference *next = list.first->next;
        free(list.first);
        list.first = next;
    }
}

static void texture_upload_compare_end(uint32_t result)
{
    rhi_texture_check(result == texture_qa.result);
    rhi_texture_check(texture_same_list(texture_qa.model, texture_qa.native, 0));
    rhi_texture_check(texture_same_list(texture_qa.expected, texture_qa.emitted, 1));
    if (texture_qa.legacy_unsafe || !texture_same_list(texture_qa.model, texture_qa.legacy, 0))
        rhi_texture_event(RHI_TEX_LEGACY_DIFFERENCE, 1);
    texture_free_list(texture_qa.model);
    texture_free_list(texture_qa.legacy);
    texture_free_list(texture_qa.native);
    texture_free_list(texture_qa.expected);
    texture_free_list(texture_qa.emitted);
    memset(&texture_qa, 0, sizeof texture_qa);
    texture_intent = NULL;
    texture_upload_comparison = 0;
}

static void texture_observe_intent(RhiTextureUpload span, const d3d_format *f,
    uint32_t slices, const void *data)
{
    texture_add_span(&texture_qa.native, span, f, slices, data, 0);
    texture_intent = texture_qa.model.first;
    while (texture_intent && !texture_same_span(texture_intent->span, span))
        texture_intent = texture_intent->next;
}

static void texture_expect_record(const d3d_format *f, uint32_t slices)
{
    if (!texture_intent) return;
    RhiTextureUpload span = texture_intent->span;
    span.pitch = texture_intent->row;
    texture_add_span(&texture_qa.expected, span, f, slices, texture_intent->bytes, 0);
}

static void texture_observe_record(RhiTextureUpload span, const d3d_format *f,
    uint32_t slices, const void *data, uint32_t encoding)
{
    texture_add_span(&texture_qa.emitted, span, f, slices, data, encoding);
}

#else /* RHI_TEXTURE_HOOKS: d3d9_device.c, after rhi_native.inc */
extern void sub_015938E0(void), sub_01593F30(void), sub_01594070(void);
extern void sub_015933F0(void), sub_01593460(void), sub_015934A0(void), sub_01593500(void);
extern void sub_01594230(void), sub_015941B0(void), sub_015941F0(void);
/* W12 aliases for base Texture, Texture2D, Cube and SharedTexture2D. */
extern void sub_0158D4D0(void), sub_0158D4F0(void), sub_0158D520(void);
extern void sub_0158D550(void), sub_0158D570(void), sub_0158D5A0(void);
extern void sub_0158D5D0(void), sub_0158D5F0(void), sub_0158D620(void);
extern void sub_0158D650(void), sub_0158D670(void), sub_0158D6A0(void);

extern int rhi_boot_native_enabled(void);
static void rhi_texture_create_fallback(int cube, int shared, void_fn original, const char *reason)
{
    if (rhi_boot_native_enabled()) {
        uint32_t pf = ARG(cube ? 2 : 3) & 255u;
        void_fatal("[rhi-boot] %s cannot use legacy device: %s rhi=%08X out=%08X size=%ux%u pf=%u df=%08X levels=%u flags=%08X bulk=%08X shared=%08X",
            cube ? "CreateTextureCube" : shared ? "CreateSharedTexture2D" : "CreateTexture2D", reason,
            g_ecx, ARG(0), ARG(1), cube ? ARG(1) : ARG(2), pf, MEM32(0x01D19F40u + 36u * pf),
            ARG(cube ? 3 : 4), ARG(cube ? 4 : shared ? 6 : 5), ARG(cube ? 5 : 6), shared ? ARG(5) : 0);
    }
    original();
}
static void rhi_create_texture(int cube, int shared, void_fn original)
{
    const uint32_t sp = g_esp, rhi = g_ecx, out = ARG(0);
    d3d_device *d = rhi_mode ? rhi_device(rhi) : NULL;
    if (!d) { rhi_texture_create_fallback(cube, shared, original, "unbound-or-recording"); return; }
    /* 00402D80 / 00403090 push hidden out first. Shared adds its ignored
     * memory ref before flags. Bulk-data/trailing args are unused by this PE. */
    const uint32_t w = ARG(1), h = cube ? w : ARG(2);
    const uint32_t format = MEM32(0x01D19F40u + 36u * (ARG(cube ? 2 : 3) & 255u));
    const uint32_t levels = ARG(cube ? 3 : 4), flags = ARG(cube ? 4 : shared ? 6 : 5);
    const uint32_t usage = (flags & 2 ? 1u : 0u) | (flags & 4 ? 2u : 0u);
    const uint32_t pool = flags & 6 ? 0u : 1u;
    const uint32_t table = cube ? 0x01BAAFFCu : shared ? 0x01BAB000u : 0x01BAAFF8u;
    if (rhi_mode != 1) {
        original();
        if (rhi_mode == 2) {
            uint32_t ref = MEM32(out), base = ref ? ref - 12 : 0;
            d3d_texture *t = base ? rhi_texture_resolve(MEM32(base + 8)) : NULL;
            uint32_t full = 1, m = w > h ? w : h;
            while (m > 1) { ++full; m >>= 1; }
            uint32_t nlevels = !levels || levels > full ? full : levels;
            rhi_texture_check(t && t->rtype == (cube ? D3DRTYPE_CUBETEXTURE : D3DRTYPE_TEXTURE) &&
                t->width == w && t->height == h && t->depth == 1 && t->levels == nlevels &&
                t->format == format && t->usage == usage && t->pool == pool &&
                MEM32(base) == table && MEM32(base + 4) == 1 &&
                (MEM32(ref) & 3u) == (flags & 1u) && t->com.refs == 1 &&
                g_eax == out && g_esp == sp + 4 + (cube ? 24u : 28u));
            rhi_texture_adopt_wrapper(ref, 0);
        }
        return;
    }
    d3d_texture *t = d3d_texture_new(d, cube ? D3DRTYPE_CUBETEXTURE : D3DRTYPE_TEXTURE,
        w, h, 1, levels, usage, format, pool);
    if (!t) { rhi_texture_create_fallback(cube, shared, original, "unsupported-format-size-or-allocation"); return; }
    MEM32(out) = rhi_texture_wrapper(t, table, flags);
    rhi_return(sp, cube ? 24 : 28, out);
}
static void rhi_create_texture2d(void) { rhi_create_texture(0, 0, sub_015938E0); }
static void rhi_create_shared_texture(void) { rhi_create_texture(0, 1, sub_01593F30); }
static void rhi_create_cube_texture(void) { rhi_create_texture(1, 0, sub_01594070); }
static void rhi_delete_texture(void_fn original)
{
    uint32_t sp = g_esp, base = g_ecx;
    if (!rhi_texture_delete(base, ARG(0))) { original(); return; }
    rhi_return(sp, 4, base);
}
static void rhi_delete_texture2d(void) { rhi_delete_texture(sub_015941B0); }
static void rhi_delete_cube_texture(void) { rhi_delete_texture(sub_015941F0); }
static void rhi_delete_shared_texture(void) { rhi_delete_texture(sub_01594230); }
static void rhi_lock_texture(int cube, void_fn original)
{
    uint32_t sp = g_esp, ref = ARG(0), face = cube ? ARG(1) : 0, level = ARG(cube ? 2 : 1);
    uint32_t pitch_out = ARG(cube ? 4 : 3);
    d3d_texture *t = ref && rhi_texture_find(ref) ? rhi_texture_resolve(ref) : NULL;
    if (!t || level >= t->levels || face >= (uint32_t)t->faces) { original(); return; }
    uint32_t flags = cube ? 0 : 0x800u | (ARG(2) ? 0u : D3DLOCK_READONLY) |
        (MEM32(ref) & 2u ? D3DLOCK_DISCARD : 0u);
    if (rhi_mode != 1) {
        original();
        if (rhi_mode == 2) {
            d3d_surface *s = t->surfaces[face * t->levels + level];
            rhi_texture_check(s && s->locked && s->lock_flags == flags && s->lock_whole &&
                MEM32(pitch_out) == d3d_format_pitch(t->fmt, s->width) && g_eax == s->lock_mem &&
                g_esp == sp + 4 + (cube ? 24u : 20u));
        }
        return;
    }
    uint32_t locked = sp - 8;
    if (rhi_texture_lock(t, face, level, locked, 0, flags)) void_fatal("Native RHI texture lock failed");
    MEM32(pitch_out) = MEM32(locked);
    rhi_return(sp, cube ? 24 : 20, MEM32(locked + 4));
}
static void rhi_lock_texture2d(void) { rhi_lock_texture(0, sub_015933F0); }
static void rhi_lock_cube_texture(void) { rhi_lock_texture(1, sub_015934A0); }
static void rhi_unlock_texture(int cube, void_fn original)
{
    uint32_t sp = g_esp, ref = ARG(0), face = cube ? ARG(1) : 0, level = ARG(cube ? 2 : 1);
    d3d_texture *t = ref && rhi_texture_find(ref) ? rhi_texture_resolve(ref) : NULL;
    if (!t || rhi_mode != 1) {
        original();
        if (t && rhi_mode == 2 && face < (uint32_t)t->faces && level < t->levels) {
            d3d_surface *s = t->surfaces[face * t->levels + level];
            rhi_texture_check(s && !s->locked && !s->lock_mem && !g_eax &&
                g_esp == sp + 4 + (cube ? 16u : 12u));
        }
        return;
    }
    uint32_t result = rhi_texture_unlock(t, face, level);
    if (result) void_fatal("Native RHI texture unlock failed");
    rhi_return(sp, cube ? 16 : 12, result);
}
static void rhi_unlock_texture2d(void) { rhi_unlock_texture(0, sub_01593460); }
static void rhi_unlock_cube_texture(void) { rhi_unlock_texture(1, sub_01593500); }
static void rhi_texture_ref(int delta, void_fn original)
{
    uint32_t sp = g_esp, ref = ARG(0);
    if (!ref || !rhi_texture_find(ref)) { original(); return; }
    uint32_t base = ref - 12, before = MEM32(base + 4);
    if (rhi_mode != 1) {
        original();
        if (rhi_mode == 2) {
            uint32_t count = before + delta;
            rhi_texture_check(g_esp == sp + 8 &&
                (!count ? !rhi_texture_find(ref) : MEM32(base + 4) == count) &&
                g_eax == (delta ? (count ? ref : base) : before) &&
                MEM32(sp + 4) == (delta < 0 && !count ? 1u : ref));
        }
        return;
    }
    uint32_t count = before + delta;
    if (delta) MEM32(base + 4) = count;
    if (!count) {
        uint32_t saved = g_ecx;
        g_ecx = base; g_esp = sp - 8; MEM32(g_esp) = RECOMP_RETADDR; MEM32(g_esp + 4) = 1;
        void_dispatch_find(MEM32(MEM32(base)))();
        g_ecx = saved;
    }
    if (delta < 0 && !count) MEM32(sp + 4) = 1; /* original tail-call argument */
    rhi_return(sp, 4, delta ? (count ? ref : base) : count);
}
#define TEXTURE_REFS(prefix, add, remove, count) \
static void prefix##_add(void) { rhi_texture_ref(1, add); } \
static void prefix##_remove(void) { rhi_texture_ref(-1, remove); } \
static void prefix##_count(void) { rhi_texture_ref(0, count); }
TEXTURE_REFS(rhi_base_texture, sub_0158D4D0, sub_0158D4F0, sub_0158D520)
TEXTURE_REFS(rhi_2d_texture, sub_0158D550, sub_0158D570, sub_0158D5A0)
TEXTURE_REFS(rhi_cube_texture, sub_0158D5D0, sub_0158D5F0, sub_0158D620)
TEXTURE_REFS(rhi_shared_texture, sub_0158D650, sub_0158D670, sub_0158D6A0)
#undef TEXTURE_REFS
#endif
