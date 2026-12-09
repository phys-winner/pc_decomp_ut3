#ifndef RHI_TARGET_GLES
/* RH14 producer views and ABI adapters. Included after rhi_return/check.
 * Backing storage is shared with the unmigrated texture/resolve consumers.
 * Dedicated resolve images retain a compatible 16-byte UE texture reference
 * for row-15 consumers; they share the single existing backend allocation. */
#define RHI_SURFACE_KIND ((RhiRefKind)8)
typedef struct RhiSurface RhiSurface;
typedef struct RhiSurfaceAlias {
    uint32_t guest;
    RhiSurface *view;
    struct RhiSurfaceAlias *next;
} RhiSurfaceAlias;
struct RhiSurface {
    RhiHandle handle;
    uint32_t guest, native_guest;
    d3d_surface *surface;
    RhiSurfaceAlias aliases[2];
};
/* Producer-only index. Remove both aliases before guest reuse; consumer
 * reclamation only frees views already unlinked here. Binds and ref operations
 * never take the shared identity registry's mutex. */
static RhiSurfaceAlias *rhi_surface_aliases[1024];
static unsigned rhi_surface_bucket(uint32_t guest)
{ return ((guest >> 2) * 2654435761u) >> 22; }
extern void sub_01594550(void), sub_01594A10(void), sub_0158BBD0(void);
extern void sub_0158D450(void), sub_0158D470(void), sub_0158D4A0(void), sub_01597250(void);
static RhiSurface *rhi_surface_find(uint32_t ref)
{
    for (RhiSurfaceAlias *a = rhi_surface_aliases[rhi_surface_bucket(ref)]; ref && a; a = a->next)
        if (a->guest == ref) return a->view;
    return NULL;
}
static void rhi_surface_reclaim(void *args)
{
    RhiSurface *v = *(RhiSurface **)args;
    rhi_refs_reclaim(v->handle);
    free(v);
}
extern void *rhi_token_lookup(uint32_t guest);
extern int rhi_token_owns(const void_com_object *object);
extern uint32_t rhi_token_release(void_com_object *object);
static void *rhi_target_host(uint32_t guest)
{
    void *found = rhi_token_lookup(guest);
    return found ? found : host_or_null(guest);
}
static RhiSurface *rhi_surface_adopt(uint32_t ref, int native_guest)
{
    if (!ref) return NULL;
    RhiSurface *v = rhi_surface_find(ref);
    if (v) return v;
    uint32_t guest = ref - 12;
    d3d_surface *surface = rhi_target_host(MEM32(guest + 8));
    if (!surface) return NULL;
    v = calloc(1, sizeof *v);
    if (!v) void_fatal("Native surface view allocation failed");
    v->guest = guest; v->surface = surface; v->native_guest = native_guest;
    v->handle = rhi_refs_create(RHI_SURFACE_KIND, guest, ref, v, 28);
    for (unsigned i = 0; i < 2; ++i) {
        RhiSurfaceAlias *a = &v->aliases[i];
        a->guest = i ? ref : guest; a->view = v;
        unsigned bucket = rhi_surface_bucket(a->guest);
        a->next = rhi_surface_aliases[bucket]; rhi_surface_aliases[bucket] = a;
    }
    return v;
}
static void rhi_target_compare(int match)
{
    rhi_target_count(RHI_TARGET_COMPARE);
    if (!match) {
        rhi_target_count(RHI_TARGET_MISMATCH);
        void_log("[rhi-target] attachment/clear mismatch");
    }
}
static void rhi_surface_drop_child(uint32_t child)
{
    if (!child || --MEM32(child + 4)) return;
    uint32_t sp = g_esp;
    g_ecx = child; g_esp = sp - 8;
    MEM32(g_esp) = RECOMP_RETADDR; MEM32(g_esp + 4) = 1;
    void_dispatch_find(MEM32(MEM32(child)))();
    g_esp = sp;
}
void rhi_target_destroy(void)
{
    uint32_t sp = g_esp, guest = g_ecx, dispose = ARG(0);
    RhiSurface *v = rhi_surface_find(guest);
    if (!v) { sub_0158BBD0(); return; }
    for (unsigned i = 0; i < 2; ++i) {
        RhiSurfaceAlias *a = &v->aliases[i];
        RhiSurfaceAlias **link = &rhi_surface_aliases[rhi_surface_bucket(a->guest)];
        while (*link && *link != a) link = &(*link)->next;
        if (*link) *link = a->next;
    }
    rhi_refs_retire(guest, RHI_SURFACE_KIND);
    if (!v->native_guest) {
        sub_0158BBD0();
    } else {
        /* Inlined UE W12 releases reach this deleting entry too. Remove aliases
         * before children/destruction can reuse the guest allocation. */
        for (unsigned i = 0; i < 4; ++i) rhi_surface_drop_child(MEM32(guest + 12 + 4*i));
        {
            void_com_object *owner = d3d_surface_owner(v->surface);
            if (rhi_token_owns(owner)) rhi_token_release(owner);
            else void_com_release(owner);
        }
        if (dispose & 1u) void_gfree(guest);
        rhi_return(sp, 4, guest);
    }
    d3d_rt_call(rhi_surface_reclaim, &v, sizeof v);
}
static uint32_t rhi_surface_wrap(d3d_surface *surface, uint32_t child, int cube, uint32_t owned)
{
    uint32_t guest = void_galloc(28);
    if (!guest) void_fatal("Native surface exhausted guest memory");
    memset(GPTR(guest), 0, 28);
    MEM32(guest) = 0x01BA894Cu;
    MEM32(guest + 4) = 1;
    MEM32(guest + 8) = surface->com.guest;
    if (child) {
        MEM32(guest + (cube ? 16 : 12)) = child;
        ++MEM32(child + 4);
        if (!owned) {
            MEM32(guest + (cube ? 24 : 20)) = child;
            ++MEM32(child + 4);
        }
    }
    if (owned) MEM32(guest + 20) = owned;
    rhi_surface_adopt(guest + 12, 1);
    return guest + 12;
}
/* Only native boot calls this. Each generation owns its own W12 wrapper:
 * outstanding guest refs keep the old surface alive across reset. */
void rhi_boot_backbuffer(uint32_t rhi, d3d_surface *surface)
{
    uint32_t old = MEM32(rhi + 0x10);
    RhiSurface *view = old ? rhi_surface_find(old) : NULL;
    if (surface && view && view->surface == surface) return;
    uint32_t next = 0;
    if (surface) {
        void_com_addref(d3d_surface_owner(surface));
        next = rhi_surface_wrap(surface, 0, 0, 0) - 12;
    }
    MEM32(rhi + 0x10) = next;
    rhi_surface_drop_child(old);
}
/* Private resolve child: exactly the UE texture ref layout used by resolve
 * consumers (+8 interface, +12 flags). This is not a second texture allocation
 * or a dependency on the general texture-identity migration. Its virtual
 * destructor also makes legacy/inlined releases safe after rhi-flip. */
static void rhi_target_owned_texture_destroy(void)
{
    uint32_t sp = g_esp, guest = g_ecx, dispose = ARG(0);
    {
        void *object = rhi_token_lookup(MEM32(guest + 8));
        if (object) rhi_token_release(object);
        else void_com_release(rhi_target_host(MEM32(guest + 8)));
    }
    if (dispose & 1u) void_gfree(guest);
    rhi_return(sp, 4, guest);
}
static uint32_t rhi_target_owned_texture(d3d_texture *texture)
{
    static uint32_t table;
    if (!table) {
        table = void_galloc(4);
        if (!table) void_fatal("Native resolve vtable exhausted guest memory");
        MEM32(table) = void_thunk(rhi_target_owned_texture_destroy, strdup("RHI.ResolveTexture.Destroy"));
    }
    uint32_t guest = void_galloc(16);
    if (!guest) void_fatal("Native resolve child exhausted guest memory");
    MEM32(guest) = table; MEM32(guest + 4) = 1;
    MEM32(guest + 8) = d3d_wrap_texture(texture); MEM32(guest + 12) = 0;
    return guest;
}
/* Pure expectations from 0158B990 / 01594430 / 015944C0 and the
 * +070/+074 allocation branches. Never allocate a diagnostic resource. */
typedef struct {
    uint32_t child, source_count, source_refs, w, h, format, usage, samples, face;
    int cube, dedicated;
    d3d_texture *source;
} RhiTargetDescription;
static void rhi_target_check_creation(const RhiTargetDescription *e, uint32_t out, uint32_t sp)
{
    uint32_t ref = MEM32(out), base = ref ? ref - 12 : 0;
    d3d_surface *s = base ? rhi_target_host(MEM32(base + 8)) : NULL;
    int match = s && g_eax == out && g_esp == sp + 32;
    if (!match) { rhi_target_compare(0); return; }
    uint32_t owned = e->dedicated && e->child ? MEM32(base + 20) : 0;
    const uint32_t children[4] = {e->cube ? 0 : e->child, e->cube ? e->child : 0,
        owned ? owned : e->cube ? 0 : e->child, e->cube && !owned ? e->child : 0};
    match = MEM32(base) == 0x01BA894Cu && MEM32(base + 4) == 1;
    for (unsigned i = 0; i < 4; ++i) match &= MEM32(base + 12 + 4*i) == children[i];
    if (e->child) match &= MEM32(e->child + 4) == e->source_count + (e->dedicated ? 1u : 2u);
    if (e->source) match &= e->source->com.refs == (int)e->source_refs + !e->dedicated;
    if (e->child && !e->dedicated) {
        match &= s->container == e->source && s->face == e->face && s->level == 0;
    } else {
        match &= s->width == e->w && s->height == e->h && s->format == e->format &&
            s->usage == e->usage && s->pool == D3DPOOL_DEFAULT && s->multisample == e->samples;
        if (e->child) {
            d3d_texture *t = owned ? rhi_target_host(MEM32(owned + 8)) : NULL;
            match &= owned && MEM32(owned + 4) == 1 && MEM32(owned + 12) == 0;
            match &= t && s->container == t && !s->face && !s->level;
            if (t) match &= t->rtype == D3DRTYPE_TEXTURE && t->width == e->w && t->height == e->h &&
                t->depth == 1 && t->levels == 1 && t->usage == e->usage && t->format == e->format &&
                t->pool == D3DPOOL_DEFAULT && t->com.refs == 2;
        } else match &= !s->container;
    }
    rhi_target_compare(match);
}
/* +070: hidden out, width, height, UE format, resolve texture, flags, name.
 * +074: hidden out, size, UE format, resolve cube, face, flags, name. */
extern int rhi_boot_native_enabled(void);
static void rhi_target_create_fallback(int cube, void_fn original, const char *reason)
{
    if (rhi_boot_native_enabled()) {
        uint32_t pf = ARG(cube ? 2 : 3) & 255u;
        void_fatal("[rhi-boot] %s cannot use legacy device: %s rhi=%08X out=%08X size=%ux%u pf=%u df=%08X resolve=%08X face=%u flags=%08X name=%08X",
            cube ? "CreateTargetableCubeSurface" : "CreateTargetableSurface", reason, g_ecx,
            ARG(0), ARG(1), cube ? ARG(1) : ARG(2), pf, MEM32(0x01D19F40u + 36u * pf),
            ARG(cube ? 3 : 4), cube ? ARG(4) : 0, ARG(5), ARG(6));
    }
    uint32_t out = ARG(0);
    original();
    if (rhi_mode) rhi_surface_adopt(MEM32(out), 0);
}
static void rhi_target_create(int cube, void_fn original)
{
    uint32_t sp = g_esp, out = ARG(0), flags = ARG(5);
    uint32_t format = ARG(cube ? 2 : 3) & 255u;
    uint32_t resolve = ARG(cube ? 3 : 4), child = resolve ? resolve - 12 : 0;
    uint32_t w = ARG(1), h = cube ? w : ARG(2);
    d3d_device *d = rhi_mode == 1 || rhi_mode == 2 ? rhi_device(g_ecx) : NULL;
    uint32_t df = MEM32(0x01D19F40u + 36u * format);
    int depth = cube ? format == 12 : format == 11 || format == 12 || format == 13 || format == 20;
    /* Preserve original assertions/error handling on invalid combinations.
     * Mode 2 runs one original allocation and adopts only its view. */
    int standalone = !cube && !resolve && (flags & 1u);
    if (!d || d3d_trace_active() || ((flags & 2u) && resolve) ||
        (!resolve && !standalone) || (format == 11u && cube)) {
        rhi_target_create_fallback(cube, original, "unbound-recording-trace-or-invalid-combination");
        return;
    }
    if (rhi_mode == 2) {
        RhiTargetDescription e = {.child = child, .w = w, .h = h, .format = df,
            .usage = depth ? D3DUSAGE_DEPTHSTENCIL : D3DUSAGE_RENDERTARGET,
            .samples = !resolve && !depth ? flags & 2u : 0,
            .face = cube && ARG(4) >= 1 && ARG(4) <= 5 ? ARG(4) : 0,
            .cube = cube, .dedicated = !!(flags & 1u)};
        if (child) {
            e.source_count = MEM32(child + 4);
            e.source = rhi_target_host(MEM32(child + 8));
            if (e.source) e.source_refs = e.source->com.refs;
        }
        original();
        rhi_target_check_creation(&e, out, sp);
        rhi_surface_adopt(MEM32(out), 0);
        return;
    }
    d3d_surface *surface = NULL;
    uint32_t owned = 0;
    if (resolve && !(flags & 1u)) {
        d3d_texture *texture = rhi_target_host(MEM32(child + 8));
        uint32_t face = cube && ARG(4) >= 1 && ARG(4) <= 5 ? ARG(4) : 0;
        if (texture) surface = rhi_target_host(d3d_texture_surface(texture, face, 0));
        if (!surface) { rhi_target_create_fallback(cube, original, "resolve-surface-unavailable"); return; }
        void_com_addref(d3d_surface_owner(surface));
    } else {
        if (!d3d_format_find(df) || !w || !h || (!resolve && !depth && !(flags & 2u))) {
            rhi_target_create_fallback(cube, original, "unsupported-format-size-or-standalone"); return;
        }
        uint32_t usage = depth ? D3DUSAGE_DEPTHSTENCIL : D3DUSAGE_RENDERTARGET;
        if (resolve) {
            d3d_texture *texture = d3d_texture_new(d, D3DRTYPE_TEXTURE, w, h, 1, 1, usage, df, D3DPOOL_DEFAULT);
            if (!texture) { rhi_target_create_fallback(cube, original, "resolve-texture-allocation"); return; }
            owned = rhi_target_owned_texture(texture);
            surface = rhi_target_host(d3d_texture_surface(texture, 0, 0));
            if (!surface) void_fatal("Native resolve surface unavailable");
            void_com_addref(d3d_surface_owner(surface));
        } else surface = d3d_surface_new(d, w, h, df, usage, D3DPOOL_DEFAULT, depth ? 0 : flags & 2u);
    }
    MEM32(out) = rhi_surface_wrap(surface, child, cube, owned);
    rhi_return(sp, 28, out);
}
void rhi_target_create2d(void) { rhi_target_create(0, sub_01594550); }
void rhi_target_createcube(void) { rhi_target_create(1, sub_01594A10); }
static void rhi_surface_ref(int delta, void_fn original)
{
    uint32_t sp = g_esp, ref = ARG(0);
    RhiSurface *v = rhi_surface_find(ref);
    if (!v || (rhi_mode != 1 && rhi_mode != 2)) { original(); return; }
    if (rhi_mode == 2) {
        uint32_t guest = v->guest, count = MEM32(guest + 4) + (uint32_t)delta;
        uint32_t children[4], child_counts[4];
        for (unsigned i = 0; i < 4; ++i) {
            children[i] = MEM32(guest + 12 + 4*i);
            child_counts[i] = children[i] ? MEM32(children[i] + 4) : 0;
        }
        original(); /* Exactly one lifted W12 operation, including its destructor. */
        int match = g_esp == sp + 8 && g_eax == (delta == 0 ? count : count ? ref : guest);
        if (count) match &= rhi_surface_find(ref) == v && MEM32(guest + 4) == count;
        else match &= !rhi_surface_find(ref) && !rhi_surface_find(guest);
        for (unsigned i = 0; i < 4; ++i) if (children[i]) {
            unsigned releases = 0;
            if (!count) for (unsigned j = 0; j < 4; ++j) releases += children[j] == children[i];
            /* A child reaching zero has already been freed by the original. */
            if (child_counts[i] > releases)
                match &= MEM32(children[i] + 4) == child_counts[i] - releases;
        }
        rhi_target_compare(match);
        return;
    }
    uint32_t count = MEM32(v->guest + 4) + (uint32_t)delta;
    MEM32(v->guest + 4) = count;
    if (!count && delta <= 0) {
        g_ecx = v->guest; MEM32(sp + 4) = 1;
        rhi_target_destroy();
        if (!delta) g_eax = 0;
    } else rhi_return(sp, 4, delta == 0 ? count : ref);
}
void rhi_target_addref(void) { rhi_surface_ref(1, sub_0158D450); }
void rhi_target_release(void) { rhi_surface_ref(-1, sub_0158D470); }
void rhi_target_refcount(void) { rhi_surface_ref(0, sub_0158D4A0); }
/* Match cvttss2si followed by signed clamp, including NaN/overflow -> 0. */
static uint32_t rhi_clear_channel(float value, float scale)
{
    float scaled = value * scale;
    if (!(scaled >= 0.0f) || scaled >= 2147483648.0f) return 0;
    return scaled >= 255.0f ? 255u : (uint32_t)scaled;
}
static RhiClearRecord rhi_clear_decode(uint32_t sp)
{
    uint32_t pointer = MEM32(sp + 8), color = 0;
    float scale; uint32_t bits = MEM32(0x017527A4u); memcpy(&scale, &bits, 4);
    const unsigned shift[] = {16, 8, 0, 24};
    for (unsigned i = 0; i < 4; ++i) {
        float value; bits = MEM32(pointer + 4*i); memcpy(&value, &bits, 4);
        color |= rhi_clear_channel(value, scale) << shift[i];
    }
    RhiClearRecord a = {.flags = (!!MEM32(sp + 4)) | (!!MEM32(sp + 12) << 1) |
        (!!MEM32(sp + 20) << 2), .color = color, .stencil = MEM32(sp + 24), .native = 1};
    bits = MEM32(sp + 16); memcpy(&a.z, &bits, 4);
    return a;
}
/* A queue wait may yield guest-machine ownership to another guest thread. */
static __thread RhiClearRecord rhi_clear_expected;
static __thread int rhi_clear_comparing, rhi_clear_observed;
void rhi_target_compare_clear(const RhiClearRecord *a)
{
    if (!rhi_clear_comparing) return;
    ++rhi_clear_observed;
    rhi_target_compare(a->count == rhi_clear_expected.count && a->flags == rhi_clear_expected.flags &&
        a->color == rhi_clear_expected.color && a->stencil == rhi_clear_expected.stencil &&
        !memcmp(&a->z, &rhi_clear_expected.z, sizeof a->z));
}
void rhi_target_clear(void)
{
    uint32_t sp = g_esp;
    d3d_device *d = rhi_mode ? rhi_device(g_ecx) : NULL;
    if (!d || d3d_trace_active() || !rhi_mode || rhi_mode == 3) {
        if (rhi_boot_native_enabled())
            void_fatal("[rhi-boot] Clear cannot use legacy device: rhi=%08X color=%u rgba=%08X depth=%u z=%08X stencil=%u value=%u bound=%u",
                g_ecx, ARG(0), ARG(1), ARG(2), ARG(3), ARG(4), ARG(5), !!d);
        sub_01597250(); return;
    }
    RhiClearRecord a = rhi_clear_decode(sp);
    if (rhi_mode == 2) {
        rhi_clear_expected = a; rhi_clear_observed = 0; rhi_clear_comparing = 1;
        sub_01597250();
        rhi_clear_comparing = 0;
        rhi_target_compare(rhi_clear_observed == 1);
        return;
    }
    d3d_gl_clear(d, 0, 0, a.flags, a.color, a.z, a.stencil);
    rhi_return(sp, 24, D3D_OK);
}
int rhi_target_mode(void) { return __atomic_load_n(&rhi_mode, __ATOMIC_RELAXED); }

#else

/* GLES consumes the same clear values and ordered logical attachment views.
 * glClearBuffer respects indexed colour masks and stencil masks: override them
 * explicitly, then invalidate raster state so the next draw restores D3D state. */
#ifndef RHI_GOPT_NOTE
#define RHI_GOPT_NOTE(kind) ((void)0)
#endif
static int rhi_clear_covers_surface(const d3d_surface *s, const int32_t r[4])
{
    return s && r[0] <= 0 && r[1] <= 0 && r[2] >= (int32_t)s->width && r[3] >= (int32_t)s->height;
}
static int rhi_gl_clear_whole(d3d_device *d, const RhiClearRecord *a, const int32_t r[4])
{
    int requested = 0, cleared = 0;
    if (a->flags & 1u) {
        ++requested;
        if (d->rt[0]) {
            ++cleared;
            for (unsigned i = 0; i < 4; ++i)
                if (d->rt[i] && !rhi_clear_covers_surface(d->rt[i], r)) return 0;
        }
    }
    if (a->flags & 2u) {
        ++requested;
        if (d->ds) { ++cleared; if (!rhi_clear_covers_surface(d->ds, r)) return 0; }
    }
    if (a->flags & 4u) {
        ++requested;
        if (d->ds && d->ds->fmt && d->ds->fmt->stencil) {
            ++cleared;
            if (!rhi_clear_covers_surface(d->ds, r)) return 0;
        }
    }
    return requested >= 2 && requested == cleared;
}
static int rhi_gl_clear_coalesced(d3d_device *d, const RhiClearRecord *a, const int32_t r[4])
{
    if (!probe_full_clear && !rhi_gl_clear_whole(d, a, r)) return 0;
    GLbitfield mask = 0;
    if ((a->flags & 1u) && d->rt[0]) {
        mask |= GL_COLOR_BUFFER_BIT;
        glClearColor(((a->color >> 16) & 255) / 255.0f, ((a->color >> 8) & 255) / 255.0f,
            (a->color & 255) / 255.0f, (a->color >> 24) / 255.0f);
    }
    if ((a->flags & 2u) && d->ds) { mask |= GL_DEPTH_BUFFER_BIT; glClearDepthf(a->z); }
    if ((a->flags & 4u) && d->ds && d->ds->fmt && d->ds->fmt->stencil) {
        mask |= GL_STENCIL_BUFFER_BIT;
        glClearStencil((GLint)a->stencil);
    }
    if (!mask) return 0;
    if (probe_full_clear) {
        if (!probe_clear_whole(d, mask, r)) return 0;
        probe_clear_issue(d, mask);
    } else {
        ui_scissor(d, r[0], r[1], r[2] - r[0], r[3] - r[1]);
        glClear(mask);
    }
    RHI_GOPT_NOTE(RHI_GOPT_CLEAR);
    return 1;
}
static void rhi_gl_clear_area(d3d_device *d, const RhiClearRecord *a, const int32_t r[4])
{
    ui_scissor(d, r[0], r[1], r[2] - r[0], r[3] - r[1]);
    if ((a->flags & 1u) && d->rt[0]) {
        float c[] = {((a->color >> 16) & 255) / 255.0f, ((a->color >> 8) & 255) / 255.0f,
            (a->color & 255) / 255.0f, (a->color >> 24) / 255.0f};
        /* GLES stores linear target bytes; the established shader epilogue
         * implements SRGBWRITEENABLE. Clears match the legacy packed values. */
        for (unsigned i = 0; i < 4; ++i) if (d->rt[i]) {
            glClearBufferfv(GL_COLOR, (GLint)i, c);
            RHI_GOPT_NOTE(RHI_GOPT_CLEAR_BUFFER);
        }
    }
    int depth = (a->flags & 2u) && d->ds;
    int stencil = (a->flags & 4u) && d->ds && d->ds->fmt && d->ds->fmt->stencil;
    if (depth && stencil) {
        glClearBufferfi(GL_DEPTH_STENCIL, 0, a->z, (GLint)a->stencil);
        RHI_GOPT_NOTE(RHI_GOPT_CLEAR_BUFFER);
    } else if (depth) {
        glClearBufferfv(GL_DEPTH, 0, &a->z);
        RHI_GOPT_NOTE(RHI_GOPT_CLEAR_BUFFER);
    } else if (stencil) {
        GLint value = (GLint)a->stencil;
        glClearBufferiv(GL_STENCIL, 0, &value);
        RHI_GOPT_NOTE(RHI_GOPT_CLEAR_BUFFER);
    }
}
static void rhi_gl_clear_record(d3d_device *d, const RhiClearRecord *a, const int32_t *rects)
{
    raster_state_valid = 0;
    d3d_gl_bind_targets(d);
    if ((a->flags & 1u) && d->rt[0]) {
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        for (unsigned i = 1; i < 4; ++i) glColorMaski(i, GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    if ((a->flags & 2u) && d->ds) glDepthMask(GL_TRUE);
    if ((a->flags & 4u) && d->ds && d->ds->fmt && d->ds->fmt->stencil) glStencilMask(0xff);
    int32_t bounds[4] = {(int32_t)d->st.viewport[0], (int32_t)d->st.viewport[1],
        (int32_t)(d->st.viewport[0] + d->st.viewport[2]), (int32_t)(d->st.viewport[1] + d->st.viewport[3])};
    if (d->st.rs[174]) {
        int32_t scissor[4] = {(int32_t)d->st.scissor[0], (int32_t)d->st.scissor[1],
            (int32_t)(d->st.scissor[0] + d->st.scissor[2]), (int32_t)(d->st.scissor[1] + d->st.scissor[3])};
        rhi_clear_intersect(bounds, bounds, scissor);
    }
    glEnable(GL_SCISSOR_TEST);
    uint32_t n = a->count && rects ? a->count : 1;
    for (uint32_t i = 0; i < n; ++i) {
        int32_t r[4];
        if (rhi_clear_intersect(r, bounds, a->count && rects ? rects + 4*i : NULL) &&
            !rhi_gl_clear_coalesced(d, a, r)) rhi_gl_clear_area(d, a, r);
    }
    glDisable(GL_SCISSOR_TEST);
}
#endif
