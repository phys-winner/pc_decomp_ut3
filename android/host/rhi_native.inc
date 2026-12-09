/* Native FD3D9DynamicRHI methods (UT3.exe), included by d3d9_device.c.
 *
 * UE3's D3D9 RHI sets state through thin virtual methods that make one D3D9 COM call per value: a
 * texture with its sampler state is SetTexture plus eight SetSamplerState calls, a blend state eleven
 * SetRenderState calls (research/d3d9-rhi-map-2026-11-08.md). Each COM call crosses a guest vtable,
 * an indirect-call site cache, a host thunk that decodes its arguments from the guest stack and the
 * device's COM lookup. These replacements read the RHI's state objects once and apply the same values,
 * into immutable native blocks at creation; changed blocks publish directly to the shared backend
 * shadow. Legacy setters invalidate the block cache and use that same storage. The draw methods (015979B0, 01597840) add the
 * RHI's three statistics counters and SetIndices, then encode one typed draw/state record.
 *
 * They act only on this file's GLES or direct Vulkan device. Mode 0/2 and mode-1 misses preserve the
 * lifted fallback for a DXVK device, recording, trace, invalid state, unsupported sampler/stream, or
 * non-finite bias. Mode 1 counts each fallback and takes the lifted path by default; only an existing
 * first-byte-'1' rhi-trap/rhi-strict switch enables counted draw quarantine. A tokenized BSS miss binds
 * native payloads. The
 * methods are reached only through the RHI's vtable (01BA8A24..01BA8AAC; UT3.exe has no direct call),
 * thiscall, and return the last result in EAX. EBX/ESI/EDI/EBP, x87 and XMM are untouched; ECX/EDX/flags
 * are scratch at a virtual call site.
 *
 * rhi-native: absent/1 = native (the default), 0 = original, 2 = original, then the device state and the
 * draw are compared with what the native mapping does ([rhi] mismatch lines). Exact mode keeps the originals.
 * Measured 2026-11-08 (WAR-Torlan, 32 bots, three pairs, build against the COM path of the build before): -2.2%
 * game-thread cycles and -4.6% instructions per frame; a paused scene is pixel-identical between the paths. */
#include "native_mode.inc"
#include "rhi_commands.h"
#define RHI_SLICE_IMPLEMENTATION
#include "rhi_slice.inc"
#undef RHI_SLICE_IMPLEMENTATION

extern void sub_01596C80(void), sub_01596FD0(void), sub_01596EA0(void), sub_01596E40(void), sub_01596900(void);
extern void sub_01597200(void), sub_01597230(void), sub_01596890(void), sub_01597E70(void), sub_01596D70(void);
extern void sub_01596DA0(void), sub_01596DD0(void), sub_015979B0(void), sub_01597840(void), sub_01597B50(void), sub_01597CD0(void);
extern void sub_01596990(void), sub_01596A00(void), sub_015970E0(void);

enum { RHI_SAMPLER, RHI_BLEND, RHI_STENCIL, RHI_DEPTH, RHI_RASTER, RHI_COLOR_ENABLE, RHI_COLOR_MASK, RHI_STREAM,
       RHI_SHADERS, RHI_VS_CONST, RHI_PS_CONST, RHI_VIEW_CONST, RHI_DRAW_INDEXED, RHI_DRAW, RHI_DRAW_UP, RHI_DRAW_INDEXED_UP,
       RHI_VIEWPORT, RHI_SCISSOR, RHI_RENDER_TARGET, RHI_COUNT };
static const char *const rhi_names[RHI_COUNT] = {
    "SetSamplerState", "SetBlendState", "SetStencilState", "SetDepthState", "SetRasterizerState",
    "SetColorWriteEnable", "SetColorWriteMask", "SetStreamSource", "SetBoundShaderState",
    "SetVertexShaderParameter", "SetPixelShaderParameter", "SetViewParameters", "DrawIndexedPrimitive", "DrawPrimitive",
    "DrawPrimitiveUP", "DrawIndexedPrimitiveUP", "SetViewport", "SetScissorRect", "SetRenderTarget" };
static uint64_t rhi_calls[RHI_COUNT], rhi_native_calls[RHI_COUNT], rhi_mismatches[RHI_COUNT];
enum { RHI_FB_VIEWPORT, RHI_FB_SCISSOR, RHI_FB_RT, RHI_FB_RENDER_STATE, RHI_FB_RASTER, RHI_FB_COLOR_WRITE,
       RHI_FB_SAMPLER, RHI_FB_STREAM, RHI_FB_SHADER_BIND, RHI_FB_CONSTANTS, RHI_FB_DRAW, RHI_FB_COUNT };
static const char *const rhi_fallback_names[RHI_FB_COUNT] = {
    "viewport", "scissor", "rt", "render_state", "raster", "color_write", "sampler", "stream",
    "shader_bind", "constants", "draw" };
static uint64_t rhi_native_fallbacks, rhi_native_fallback_kinds[RHI_FB_COUNT];
static int rhi_native_skip_pending;
static int rhi_native_skip_invalid_decl;
static __thread unsigned rhi_fallback_kind = RHI_FB_DRAW;
static void rhi_note_native_fallback(const char *reason);
static int rhi_native_lossy_skip_enabled(void);

/* Mode 1 is keyed by the registered native RHI instance, not its absent COM
 * device pointer. Modes 0/2 retain their original COM association check. */
static inline int rhi_native_context_matches(uint32_t rhi, const d3d_device *d)
{
    return rhi_context_lookup(rhi) && rhi_context_binding.guest == rhi &&
        rhi_context_binding.legacy == d;
}
static inline d3d_device *rhi_device(uint32_t rhi)
{
    d3d_device *const d = g_d3d_device;     /* the one device of this file; a DXVK device never matches it */
    if (!d || d->recording) return NULL;
    if (rhi_mode == 1) return rhi_native_context_matches(rhi, d) ? d : NULL;
    uint32_t device = MEM32(rhi + 0xC);
    if (device != d->com.guest) return NULL;
    if (rhi_context_binding.guest == rhi && rhi_context_binding.device == device &&
        rhi_context_binding.legacy == d) return d;
    return rhi_context_legacy(rhi, device, d->com.guest, d);
}

extern void sub_01592A90(void), sub_01592BA0(void);
static void rhi_shadow_bss_create(void)
{
    /* Hidden result storage is the first stack argument, not EAX's value.
     * Original returns wrapper+8 and retains its declaration/VS/PS itself. */
    uint32_t out = MEM32(g_esp + 4);
    sub_01592A90();
    uint32_t ref = MEM32(out);
    if (ref) rhi_refs_create(RHI_REF_BSS, ref - 8, ref, NULL, 20);
}
static void rhi_shadow_bss_destroy(void)
{
    /* All inlined W8 releases dispatch this virtual deleting destructor.
     * Invalidate before the original releases children and frees the wrapper. */
    rhi_shadow_retire(g_ecx, RHI_REF_BSS);
    sub_01592BA0();
}

/* Diagnose only after a guard has already selected the lifted path. */
static const char *rhi_trace_device_reason(uint32_t rhi)
{
    const d3d_device *d = g_d3d_device;
    if (rhi_mode != 1) return rhi_mode == 2 ? "compare-mode" : "original-mode";
    if (!d) return "no-device";
    if (!rhi_native_context_matches(rhi, d)) return "foreign-device";
    if (d->recording) return "stateblock-recording";
    return "unsupported-input";
}
#define RHI_TRACE_FALLBACK(reason) do { \
    if (rhi_mode == 1) { \
        if (rhi_slice_active()) rhi_slice_note(__func__, reason, g_ecx, g_esp, ARG(0), ARG(1)); \
        rhi_note_native_fallback(reason); \
    } \
    else { \
        if (__builtin_expect(rhi_trace_enabled, 0)) rhi_trace_fallback(reason); \
        do { extern int rhi_route_trap; \
            extern uint64_t rhi_route_legacy_fallbacks; \
            if (__builtin_expect(rhi_route_trap, 0)) \
                __atomic_fetch_add(&rhi_route_legacy_fallbacks, 1, __ATOMIC_RELAXED); \
        } while (0); \
    } \
} while (0)

#define RHI_STATE_FALLBACK(reason) do { \
    rhi_state_event(RHI_STATE_FALLBACK); \
    RHI_TRACE_FALLBACK(reason); \
} while (0)

/* Keep UE allocation/refcount/hidden-return semantics. Snapshot completed
 * descriptors once; deleting entries cover inlined release/count paths too. */
#define RHI_STATE_LIFETIME(name, kind, create, destroy) \
    extern void sub_##create(void), sub_##destroy(void); \
    static void rhi_##name##_create(void) { \
        uint32_t out = MEM32(g_esp + 4); \
        sub_##create(); \
        uint32_t ref = MEM32(out); \
        if (ref) rhi_state_create(kind, ref, (const uint32_t *)GPTR(ref)); \
    } \
    static void rhi_##name##_destroy(void) { \
        rhi_shadow_retire(g_ecx, kind); \
        sub_##destroy(); \
    }
RHI_STATE_LIFETIME(sampler, RHI_REF_SAMPLER, 01591440, 01591560)
RHI_STATE_LIFETIME(raster, RHI_REF_RASTER, 015915C0, 01591680)
RHI_STATE_LIFETIME(depth, RHI_REF_DEPTH, 015916E0, 01591770)
RHI_STATE_LIFETIME(stencil, RHI_REF_STENCIL, 015917D0, 015918D0)
RHI_STATE_LIFETIME(blend, RHI_REF_BLEND, 01591930, 01591A80)
#undef RHI_STATE_LIFETIME

/* thiscall return: EAX, then the return address and the arguments popped. */
static inline void rhi_return(uint32_t sp, uint32_t argument_bytes, uint32_t result)
{
    g_eax = result;
    g_esp = sp + 4u + argument_bytes;
}

/* Lossy containment is opt-in only. The existing switches use their
 * first-byte-'1' convention; absent/disabled switches preserve the lifted
 * setter and draw fallbacks. */
static int rhi_native_lossy_skip_enabled(void)
{
    static int enabled = -1;
    int cached = __atomic_load_n(&enabled, __ATOMIC_RELAXED);
    if (cached < 0) {
        char path[1100];
        const char *dir = void_data_dir();
        const char *switches[] = {"rhi-trap", "rhi-strict"};
        cached = 0;
        if (dir && dir[0]) for (unsigned i = 0; i < sizeof switches / sizeof switches[0]; ++i) {
            FILE *file;
            snprintf(path, sizeof path, "%s/%s", dir, switches[i]);
            file = fopen(path, "rb");
            if (file) {
                int value = fgetc(file);
                fclose(file);
                if (value == '1') { cached = 1; break; }
            }
        }
        __atomic_store_n(&enabled, cached, __ATOMIC_RELAXED);
    }
    return cached;
}

static void rhi_note_native_fallback(const char *reason)
{
    (void)reason;
    ++rhi_native_fallbacks;
    ++rhi_native_fallback_kinds[rhi_fallback_kind < RHI_FB_COUNT ? rhi_fallback_kind : RHI_FB_DRAW];
    if (rhi_native_lossy_skip_enabled()) rhi_native_skip_pending = 1;
}

static void rhi_native_bad_decl(void)
{
    rhi_fallback_kind = RHI_FB_SHADER_BIND;
    RHI_STATE_FALLBACK("unknown-declaration-token");
    rhi_native_skip_invalid_decl = 1;
}

static __attribute__((noinline, cold)) void rhi_mismatch(int which, const char *what, uint32_t index, uint32_t have,
                                                         uint32_t want)
{
    if (rhi_mismatches[which]++ < 8)
        void_log("[rhi] mismatch %s: %s %u is %08X, the native mapping sets %08X", rhi_names[which], what, index,
                 have, want);
}

static inline void rhi_check(int which, const char *what, uint32_t index, uint32_t have, uint32_t want)
{
    if (__builtin_expect(have != want, 0)) rhi_mismatch(which, what, index, have, want);
}

static void rhi_check_viewport(int which, const d3d_device *d, const uint32_t vp[6])
{
    for (unsigned i = 0; i < 4; ++i)
        rhi_check(which, "viewport", i, d->st.viewport[i], vp[i]);
    uint32_t z[2];
    memcpy(z, d->st.viewport_z, sizeof z);
    for (unsigned i = 0; i < 2; ++i)
        rhi_check(which, "viewport Z", i, z[i], vp[i + 4]);
}

/* Producer aliases keep binds free of registry locks; clear QA scopes are TLS. */
#include "rhi_targets.inc"
#define RHI_COPY_PRODUCER
#include "rhi_copy.inc"
#undef RHI_COPY_PRODUCER

static void rhi_set_viewport(void)
{
    rhi_fallback_kind = RHI_FB_VIEWPORT;
    uint32_t sp = g_esp, rhi = g_ecx, x = ARG(0), y = ARG(1);
    uint32_t vp[] = {x, y, ARG(3) - x, ARG(4) - y, ARG(2), ARG(5)};
    d3d_device *d = vp[2] && vp[3] && rhi_mode ? rhi_device(rhi) : NULL;
    ++rhi_calls[RHI_VIEWPORT];
    if (rhi_mode != 1 || !d) {
        RHI_TRACE_FALLBACK(rhi_mode != 1 ? rhi_trace_device_reason(rhi) : !vp[2] || !vp[3] ? "empty-viewport" : rhi_trace_device_reason(rhi));
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 24, D3D_OK); return; }
        sub_01596990();
        if (rhi_mode == 2 && d) rhi_check_viewport(RHI_VIEWPORT, d, vp);
        return;
    }
    ++rhi_native_calls[RHI_VIEWPORT];
    api_set_viewport(d, vp);
    rhi_return(sp, 24, D3D_OK);
}

static void rhi_set_scissor(void)
{
    rhi_fallback_kind = RHI_FB_SCISSOR;
    uint32_t sp = g_esp, rhi = g_ecx;
    /* 01596A04 masks the enable word when the engine's scissor override is set. */
    uint32_t enabled = MEM32(0x01DEE008u) ? 0 : ARG(0);
    uint32_t rect[] = {ARG(1), ARG(2), ARG(3), ARG(4)};
    d3d_device *d = rhi_mode ? rhi_device(rhi) : NULL;
    ++rhi_calls[RHI_SCISSOR];
    if (rhi_mode != 1 || !d) {
        RHI_STATE_FALLBACK(rhi_trace_device_reason(rhi));
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 20, D3D_OK); return; }
        sub_01596A00();
        if (rhi_mode == 2 && d) {
            rhi_check(RHI_SCISSOR, "enable", 174, d->st.rs[174], enabled);
            if (enabled) {
                uint32_t want[] = {rect[0], rect[1], rect[2] - rect[0], rect[3] - rect[1]};
                for (unsigned i = 0; i < 4; ++i)
                    rhi_check(RHI_SCISSOR, "scissor", i, d->st.scissor[i], want[i]);
            }
        }
        return;
    }
    ++rhi_native_calls[RHI_SCISSOR];
    if (__builtin_expect(rhi_trace_enabled, 0)) {
        uint32_t want[] = {rect[0], rect[1], rect[2] - rect[0], rect[3] - rect[1]};
        int changed = d->st.rs[174] != enabled || (enabled && memcmp(d->st.scissor, want, sizeof want));
        rhi_state_count(changed ? RHI_STATE_APPLY : RHI_STATE_SKIP);
    }
    if (enabled) api_set_scissor(d, rect);
    api_set_render_state(d, 174, enabled);
    rhi_return(sp, 20, D3D_OK);
}

static void rhi_set_render_target(void)
{
    rhi_fallback_kind = RHI_FB_RT;
    uint32_t sp = g_esp, rhi = g_ecx;
    d3d_device *d = rhi_mode ? rhi_device(rhi) : NULL;
    ++rhi_calls[RHI_RENDER_TARGET];
    if (!d || d3d_trace_active()) {
        RHI_TRACE_FALLBACK(!d ? rhi_trace_device_reason(rhi) : "d3d-trace");
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 8, D3D_OK); return; }
        sub_015970E0(); return;
    }

    /* FSurfaceRHIRef points 12 bytes into the surface object. */
    uint32_t color = ARG(0) ? ARG(0) - 0xCu : 0;
    uint32_t depth = ARG(1) ? ARG(1) - 0xCu : 0;
    uint32_t backbuffer = MEM32(rhi + 0x10);
    if (!color) {
        if (!backbuffer || depth) {
            RHI_TRACE_FALLBACK("missing-color-or-depth-only");
            if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 8, D3D_OK); return; }
            sub_015970E0(); return;
        }
        color = backbuffer;
    }
    uint32_t color_surface = MEM32(color + 8);
    if (!color_surface) {
        RHI_TRACE_FALLBACK("missing-color-surface");
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 8, D3D_OK); return; }
        sub_015970E0(); return;
    }
    uint32_t depth_surface = depth ? MEM32(depth + 8) : 0;
    RhiSurface *cv = rhi_surface_find(color + 12), *dv = depth ? rhi_surface_find(depth + 12) : NULL;
    RhiAttachmentRecord attachments = {.depth = dv ? dv->surface : host_or_null(depth_surface)};
    memcpy(attachments.color, d->rt, sizeof attachments.color);
    attachments.color[0] = cv ? cv->surface : host_or_null(color_surface);
    if (rhi_slice_active() && (!attachments.color[0] || (depth && !attachments.depth))) {
        RHI_TRACE_FALLBACK(!attachments.color[0] ? "unknown-color-token" : "unknown-depth-token");
        rhi_return(sp, 8, D3DERR_INVALIDCALL); return;
    }
    attachments.backbuffer = d->backbuffer;
    uint32_t view = color == backbuffer ? MEM32(rhi + 0x20) : 0;
    uint32_t vp[6] = {0};
    if (view) {
        vp[2] = MEM32(view + 0x10);
        vp[3] = MEM32(view + 0x14);
        vp[5] = MEM32(0x017343D8u);
    }
    if (rhi_mode == 2) {
        RHI_TRACE_FALLBACK("compare-mode");
        uint64_t before = rhi_mismatches[RHI_RENDER_TARGET];
        sub_015970E0();
        rhi_target_count(RHI_TARGET_SWITCH);
        const d3d_surface *rt = d->rt[0];
        rhi_check(RHI_RENDER_TARGET, "color surface", 0, rt ? rt->com.guest : 0,
            attachments.color[0] ? attachments.color[0]->com.guest : 0);
        rhi_check(RHI_RENDER_TARGET, "depth surface", 0, d->ds ? d->ds->com.guest : 0,
            attachments.depth ? attachments.depth->com.guest : 0);
        for (unsigned i = 0; i < 16; ++i)
            rhi_check(RHI_RENDER_TARGET, "texture bound", i, d->st.textures[i] != NULL, 0);
        const d3d_surface *candidate = attachments.color[0];
        uint32_t full[6] = {0, 0, candidate ? candidate->width : 1, candidate ? candidate->height : 1, 0, 0x3F800000u};
        rhi_check_viewport(RHI_RENDER_TARGET, d, view ? vp : full);
        for (unsigned i = 0; i < 4; ++i)
            rhi_check(RHI_RENDER_TARGET, "scissor", i, d->st.scissor[i], full[i]);
        rhi_target_compare(before == rhi_mismatches[RHI_RENDER_TARGET]);
        return;
    }
    ++rhi_native_calls[RHI_RENDER_TARGET];
    for (unsigned i = 0; i < 16; ++i)
        if (d->st.textures[i]) api_set_texture(d, i, 0);
    int changed = bind_surface(&d->rt[0], attachments.color[0]);
    changed |= bind_surface(&d->ds, attachments.depth);
    if (changed) d->fbo_dirty = 1;
    set_default_viewport(d, attachments.color[0]);
    rhi_target_count(RHI_TARGET_SWITCH);
    if (view) api_set_viewport(d, vp);
    rhi_return(sp, 8, D3D_OK);
}

/* Render-state lists: the D3DRENDERSTATETYPE and the dword of the RHI state object (counted from the
 * pointer the RHI passes, which is 8 bytes into the object) in the original's call order. */
typedef struct { uint8_t state, field; } rhi_rs;
static const rhi_rs rhi_blend[11] = {   /* 01596FD0 */
    {27, 0}, {171, 1}, {19, 2}, {20, 3}, {206, 4}, {209, 5}, {207, 6}, {208, 7}, {15, 8}, {25, 9}, {24, 10} };
static const rhi_rs rhi_stencil[13] = { /* 01596EA0 */
    {52, 0}, {56, 2}, {53, 3}, {54, 4}, {55, 5}, {185, 1}, {189, 6}, {186, 7}, {187, 8}, {188, 9}, {58, 10},
    {59, 11}, {57, 12} };
static const rhi_rs rhi_depth[3] = {    /* 01596E40 */
    {7, 0}, {14, 1}, {23, 2} };

static void rhi_render_states(int which, void_fn original, const rhi_rs *list, unsigned count)
{
    const uint32_t sp = g_esp, rhi = g_ecx, object = MEM32(sp + 4);
    d3d_device *d;
    rhi_fallback_kind = RHI_FB_RENDER_STATE;
    ++rhi_calls[which];
    if (rhi_mode != 1 || !object || !(d = rhi_device(rhi))) {
        RHI_STATE_FALLBACK(rhi_mode != 1 ? rhi_trace_device_reason(rhi) : !object ? "null-state" : rhi_trace_device_reason(rhi));
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(g_esp, 4, D3D_OK); return; }
        original();
        if (rhi_mode == 2 && object && (d = rhi_device(rhi))) {
            RhiRefKind kind = which == RHI_BLEND ? RHI_REF_BLEND : which == RHI_STENCIL ? RHI_REF_STENCIL : RHI_REF_DEPTH;
            rhi_state_event(RHI_STATE_LOOKUP);
            const RhiStateBlock *b = rhi_state_find(object, kind);
            for (unsigned i = 0; i < count; ++i) {
                unsigned state = b ? b->state[i] : list[i].state;
                uint32_t value = b ? b->value[i] : MEM32(object + 4u * list[i].field);
                rhi_check(which, "render state", state, d->st.rs[state], value);
            }
        }
        return;
    }
    RhiRefKind kind = which == RHI_BLEND ? RHI_REF_BLEND : which == RHI_STENCIL ? RHI_REF_STENCIL : RHI_REF_DEPTH;
    if (!rhi_state_apply(d, object, kind, 0)) {
        RHI_STATE_FALLBACK("unregistered-state");
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 4, D3D_OK); return; }
        original();
        return;
    }
    ++rhi_native_calls[which];
    rhi_return(sp, 4, D3D_OK);
}

static void rhi_set_blend_state(void) { rhi_render_states(RHI_BLEND, sub_01596FD0, rhi_blend, 11); }
static void rhi_set_stencil_state(void) { rhi_render_states(RHI_STENCIL, sub_01596EA0, rhi_stencil, 13); }
static void rhi_set_depth_state(void) { rhi_render_states(RHI_DEPTH, sub_01596E40, rhi_depth, 3); }

/* 01596900: FILLMODE, CULLMODE, DEPTHBIAS = DepthBias + the global bias at 01DF1368 (addss, in that
 * operand order), SLOPESCALEDEPTHBIAS. */
#define RHI_DEPTH_BIAS_OFFSET 0x01DF1368u
static int rhi_raster_bias(uint32_t object, uint32_t *bits)
{
    float bias, offset, sum;
    const uint32_t a = MEM32(object + 8), b = MEM32(RHI_DEPTH_BIAS_OFFSET);
    memcpy(&bias, &a, 4);
    memcpy(&offset, &b, 4);
    sum = bias + offset;
    if (!isfinite(bias) || !isfinite(offset) || !isfinite(sum)) return 0;   /* NaN payloads: the original */
    memcpy(bits, &sum, 4);
    return 1;
}

static void rhi_set_rasterizer_state(void)
{
    rhi_fallback_kind = RHI_FB_RASTER;
    const uint32_t sp = g_esp, rhi = g_ecx, object = MEM32(sp + 4);
    uint32_t bias = 0;
    d3d_device *d;
    ++rhi_calls[RHI_RASTER];
    if (rhi_mode != 1 || !object || !(d = rhi_device(rhi))) {
        RHI_STATE_FALLBACK(rhi_mode != 1 ? rhi_trace_device_reason(rhi) : !object ? "null-state" : !rhi_raster_bias(object, &bias) ? "nonfinite-bias" : rhi_trace_device_reason(rhi));
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 4, D3D_OK); return; }
        sub_01596900();
        if (rhi_mode == 2 && object && (d = rhi_device(rhi))) {
            rhi_state_event(RHI_STATE_LOOKUP);
            const RhiStateBlock *b = rhi_state_find(object, RHI_REF_RASTER);
            RhiStateBlock live = {0};
            if (!b) { rhi_state_decode(&live, RHI_REF_RASTER, GPTR(object)); b = &live; }
            if (rhi_state_bias(b, MEM32(RHI_DEPTH_BIAS_OFFSET), &bias))
                for (unsigned i = 0; i < b->count; ++i)
                    rhi_check(RHI_RASTER, "render state", b->state[i], d->st.rs[b->state[i]], i == 2 ? bias : b->value[i]);
        }
        return;
    }
    if (!rhi_state_apply(d, object, RHI_REF_RASTER, MEM32(RHI_DEPTH_BIAS_OFFSET))) {
        RHI_STATE_FALLBACK("unregistered-or-nonfinite-raster");
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 4, D3D_OK); return; }
        sub_01596900();
        return;
    }
    ++rhi_native_calls[RHI_RASTER];
    rhi_return(sp, 4, D3D_OK);
}

/* +0BC uses an initializer rather than an immutable object. Share publication,
 * retaining the exact original finite float addition and enum fallbacks. */
extern void sub_015912C0(void);
static void rhi_set_rasterizer_immediate(void)
{
    rhi_fallback_kind = RHI_FB_RASTER;
    uint32_t sp = g_esp, object = MEM32(sp + 4), bias;
    d3d_device *d = rhi_device(g_ecx);
    if (!d || !object || !rhi_raster_bias(object, &bias)) {
        RHI_STATE_FALLBACK("immediate-raster-legacy");
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 4, D3D_OK); return; }
        sub_015912C0(); return;
    }
    uint32_t fill = MEM32(object), cull = MEM32(object + 4);
    uint32_t values[] = {fill < 2 ? fill + 1 : 3, cull == 1 ? 2 : cull == 2 ? 3 : 1,
        MEM32(object + 8), MEM32(object + 12)};
    RhiStateBlock b = {0};
    rhi_state_decode(&b, RHI_REF_RASTER, values);
    if (rhi_mode != 1) {
        RHI_STATE_FALLBACK("immediate-raster-compare"); sub_015912C0();
        if (rhi_mode == 2) for (unsigned i = 0; i < b.count; ++i)
            rhi_check(RHI_RASTER, "immediate render state", b.state[i], d->st.rs[b.state[i]], i == 2 ? bias : b.value[i]);
        return;
    }
    rhi_states(d)->render[3] = (RhiBinding){0};
    rhi_state_publish(d, &b, bias);
    rhi_state_event(RHI_STATE_APPLY);
    rhi_return(sp, 4, D3D_OK);
}

/* 01597200 COLORWRITEENABLE = bEnable ? 0xF : 0; 01597230 COLORWRITEENABLE = mask & 0xF. */
static void rhi_color_write(int which, void_fn original, uint32_t value)
{
    rhi_fallback_kind = RHI_FB_COLOR_WRITE;
    const uint32_t sp = g_esp, rhi = g_ecx;
    d3d_device *d;
    ++rhi_calls[which];
    if (rhi_mode != 1 || !(d = rhi_device(rhi))) {
        RHI_STATE_FALLBACK(rhi_trace_device_reason(rhi));
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 4, D3D_OK); return; }
        original();
        if (rhi_mode == 2 && (d = rhi_device(rhi))) rhi_check(which, "render state", 168, d->st.rs[168], value);
        return;
    }
    ++rhi_native_calls[which];
    rhi_state_event(d->st.rs[168] == value ? RHI_STATE_SKIP : RHI_STATE_APPLY);
    api_set_render_state(d, 168, value);
    rhi_return(sp, 4, D3D_OK);
}
static void rhi_set_color_write_enable(void) { rhi_color_write(RHI_COLOR_ENABLE, sub_01597200, MEM32(g_esp + 4) ? 0xFu : 0u); }
static void rhi_set_color_write_mask(void) { rhi_color_write(RHI_COLOR_MASK, sub_01597230, MEM32(g_esp + 4) & 0xFu); }

/* 01596C80 (Frequency, TextureIndex, ?, SamplerState, Texture): SetTexture(TextureIndex, the texture's
 * IDirect3DBaseTexture9 at Texture - 4), then SRGBTEXTURE = Texture[0] & 1 and MAGFILTER, MINFILTER,
 * MIPFILTER, ADDRESSU, ADDRESSV, ADDRESSW, MIPMAPLODBIAS from SamplerState[0..6]. */
static const uint8_t rhi_sampler_types[7] = { 5, 6, 7, 1, 2, 3, 8 };

static inline void rhi_set_sampler_state_impl(int trace_texture)
{
    rhi_fallback_kind = RHI_FB_SAMPLER;
    const uint32_t sp = g_esp, rhi = g_ecx, sampler = MEM32(sp + 8), state = MEM32(sp + 16), texture = MEM32(sp + 20);
    d3d_device *d;
    ++rhi_calls[RHI_SAMPLER];
    if (rhi_mode != 1 || !state || !texture || sampler_slot(sampler) < 0 || d3d_trace_active() || !(d = rhi_device(rhi))) {
        RHI_STATE_FALLBACK(rhi_mode != 1 ? rhi_trace_device_reason(rhi) : !state ? "null-state" : !texture ? "null-texture" : sampler_slot(sampler) < 0 ? "sampler-range" : d3d_trace_active() ? "d3d-trace" : rhi_trace_device_reason(rhi));
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 0x14, D3D_OK); return; }
        sub_01596C80();
        if (rhi_mode == 2 && state && texture && sampler_slot(sampler) >= 0 && (d = rhi_device(rhi))) {
            const int slot = sampler_slot(sampler);
            const uint32_t guest = MEM32(texture - 4);
            const void_com_object *bound = (const void_com_object *)d->st.textures[slot];
            rhi_check(RHI_SAMPLER, "texture of sampler", sampler, bound ? bound->guest : 0, guest);
            rhi_check(RHI_SAMPLER, "SRGBTEXTURE of sampler", sampler, d->st.ss[slot][11], MEM32(texture) & 1u);
            rhi_state_event(RHI_STATE_LOOKUP);
            const RhiStateBlock *b = rhi_state_find(state, RHI_REF_SAMPLER);
            for (unsigned i = 0; i < 7; ++i)
                rhi_check(RHI_SAMPLER, "sampler state", rhi_sampler_types[i], d->st.ss[slot][rhi_sampler_types[i]],
                          b ? b->value[i] : MEM32(state + 4u * i));
        }
        return;
    }
    RhiStateCache *cache = rhi_states(d);
    int slot = sampler_slot(sampler);
    uint32_t guest = MEM32(texture - 4), srgb = MEM32(texture) & 1u;
    if (cache->sampler[slot].guest == state && cache->texture[slot] == guest && cache->srgb[slot] == srgb) {
        ++rhi_native_calls[RHI_SAMPLER];
        rhi_state_event(RHI_STATE_SKIP);
        rhi_return(sp, 0x14, D3D_OK);
        return;
    }
    /* Texture changes do not require resolving an unchanged immutable sampler.
     * Its identity is invalidated on destruction and by legacy state writes. */
    RhiStateBlock *b = NULL;
    if (cache->sampler[slot].guest != state) {
        rhi_state_event(RHI_STATE_LOOKUP);
        b = rhi_state_find(state, RHI_REF_SAMPLER);
        if (!b) {
            RHI_STATE_FALLBACK("unregistered-sampler");
            if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 0x14, D3D_OK); return; }
            sub_01596C80(); return;
        }
    }
    RhiBinding sampler_binding = b ? (RhiBinding){state, b->handle} : cache->sampler[slot];
    if (trace_texture) api_set_texture_traced(d, sampler, guest);
    else api_set_texture(d, sampler, guest);
    for (unsigned i = 0; b && i < b->count; ++i) {
        unsigned type = b->state[i];
        if (d->st.ss[slot][type] != b->value[i]) {
            d->st.ss[slot][type] = b->value[i];
            DIRTY(d, d->st.ss[slot][type]);
        }
    }
    if (d->st.ss[slot][11] != srgb) { d->st.ss[slot][11] = srgb; DIRTY(d, d->st.ss[slot][11]); }
    cache->sampler[slot] = sampler_binding;
    cache->texture[slot] = guest; cache->srgb[slot] = srgb;
    ++rhi_native_calls[RHI_SAMPLER];
    rhi_state_event(RHI_STATE_APPLY);
    rhi_return(sp, 0x14, D3D_OK);
}
static void rhi_set_sampler_state(void) { rhi_set_sampler_state_impl(0); }
static void rhi_set_sampler_state_traced(void) { rhi_set_sampler_state_impl(1); }

/* 01596890 (StreamIndex, VertexBuffer, Stride, bUseInstanceIndex, NumVerticesPerInstance, NumInstances):
 * SetStreamSource(StreamIndex, VertexBuffer - 4 or 0, 0, Stride), then SetStreamSourceFreq(StreamIndex,
 * INSTANCEDATA|1 with bUseInstanceIndex, else INDEXEDDATA|NumInstances above one instance, else 1). */
static inline uint32_t rhi_stream_frequency(uint32_t instance_index, uint32_t instances)
{
    return instance_index ? 0x80000001u : instances > 1 ? (instances | 0x40000000u) : 1u;
}

static void rhi_set_stream_source(void)
{
    rhi_fallback_kind = RHI_FB_STREAM;
    const uint32_t sp = g_esp, rhi = g_ecx, stream = MEM32(sp + 4), buffer = MEM32(sp + 8), stride = MEM32(sp + 12);
    const uint32_t frequency = rhi_stream_frequency(MEM32(sp + 16), MEM32(sp + 24));
    const uint32_t guest = buffer ? buffer - 4u : 0;
    d3d_device *d;
    ++rhi_calls[RHI_STREAM];
    if (rhi_mode != 1 || stream >= 16 || !(d = rhi_device(rhi))) {
        RHI_STATE_FALLBACK(rhi_mode != 1 ? rhi_trace_device_reason(rhi) : stream >= 16 ? "stream-range" : rhi_trace_device_reason(rhi));
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 0x18, D3D_OK); return; }
        sub_01596890();
        if (rhi_mode == 2 && stream < 16 && (d = rhi_device(rhi))) {
            const void_com_object *bound = (const void_com_object *)d->st.streams[stream];
            rhi_check(RHI_STREAM, "buffer of stream", stream, bound ? bound->guest : 0, guest);
            rhi_check(RHI_STREAM, "offset of stream", stream, d->st.stream_offset[stream], 0);
            rhi_check(RHI_STREAM, "stride of stream", stream, d->st.stream_stride[stream], stride);
            rhi_check(RHI_STREAM, "frequency of stream", stream, d->st.stream_freq[stream], frequency);
        }
        return;
    }
    ++rhi_native_calls[RHI_STREAM];
    if (bound_stream[stream] == guest && !d->st.stream_offset[stream] &&
        d->st.stream_stride[stream] == stride && d->st.stream_freq[stream] == frequency) {
        rhi_state_event(RHI_STATE_SKIP);
    } else {
        api_set_stream_source(d, stream, guest, 0, stride);
        api_set_stream_source_freq(d, stream, frequency);
        rhi_state_event(RHI_STATE_APPLY);
    }
    rhi_return(sp, 0x18, D3D_OK);
}

/* 01597E70 (BoundShaderState): SetVertexDeclaration, SetVertexShader, SetPixelShader from its
 * VertexDeclaration, VertexShader and PixelShader (the original asserts without a declaration and
 * builds the default pixel shader without one: both stay with it). */
static void rhi_set_bound_shader_state(void)
{
    rhi_fallback_kind = RHI_FB_SHADER_BIND;
    const uint32_t sp = g_esp, rhi = g_ecx, object = MEM32(sp + 4);
    if (rhi_producer.bss.guest != object || !rhi_producer.bss.handle) {
        rhi_state_event(RHI_STATE_LOOKUP);
        rhi_refs_bind_changed(&rhi_producer.bss, object, RHI_REF_BSS);
    }
    d3d_device *cached = rhi_mode == 1 ? rhi_device(rhi) : NULL;
    if (object && rhi_producer.bss.handle && cached && rhi_states(cached)->bss == object) {
        ++rhi_calls[RHI_SHADERS]; ++rhi_native_calls[RHI_SHADERS];
        rhi_state_event(RHI_STATE_SKIP);
        rhi_return(sp, 4, D3D_OK);
        return;
    }
    const uint32_t decl = object ? MEM32(object) : 0, vs = object ? MEM32(object + 4) : 0;
    const uint32_t ps = object ? MEM32(object + 8) : 0;
    d3d_device *d;
    ++rhi_calls[RHI_SHADERS];
    if (rhi_mode == 1 && rhi_token_active() && rhi_shader_token_on() && object && decl &&
        !rhi_shader_decl_known(decl)) {
        /* Unknown token refs never reach a COM host/vtable. Count the bad bind
         * and consume the next native draw even when lossy trapping is off. */
        rhi_native_bad_decl();
        rhi_return(sp, 4, D3D_OK);
        return;
    }
    if (rhi_mode == 1 && rhi_token_active() && rhi_shader_token_on() && cached && object && decl && ps) {
        /* Unregistered BSS still binds its guest ABI payloads through native
         * setters; the shader-token hook owns the missing-PS default chain. */
        api_set_vertex_declaration(cached, decl);
        api_set_vertex_shader(cached, vs);
        api_set_pixel_shader(cached, ps);
        rhi_states(cached)->bss = 0;
        rhi_return(sp, 4, D3D_OK);
        return;
    }
    if (rhi_mode != 1 || !decl || !ps || !(d = cached)) {
        RHI_STATE_FALLBACK(rhi_mode != 1 ? rhi_trace_device_reason(rhi) : !decl ? "missing-declaration" : !ps ? "missing-default-ps" : rhi_trace_device_reason(rhi));
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 4, D3D_OK); return; }
        sub_01597E70();
        if (rhi_mode == 2 && decl && ps && (d = rhi_device(rhi))) {
            const void_com_object *o;
            o = (const void_com_object *)d->st.decl; rhi_check(RHI_SHADERS, "declaration", 0, o ? o->guest : 0, decl);
            o = (const void_com_object *)d->st.vs; rhi_check(RHI_SHADERS, "vertex shader", 0, o ? o->guest : 0, vs);
            o = (const void_com_object *)d->st.ps; rhi_check(RHI_SHADERS, "pixel shader", 0, o ? o->guest : 0, ps);
        }
        return;
    }
    ++rhi_native_calls[RHI_SHADERS];
    api_set_vertex_declaration(d, decl);
    api_set_vertex_shader(d, vs);
    api_set_pixel_shader(d, ps);
    rhi_states(d)->bss = rhi_producer.bss.handle ? object : 0;
    rhi_state_event(RHI_STATE_APPLY);
    rhi_return(sp, 4, D3D_OK);
}

/* Keep the port7 binder available for RH11 legacy objects after a mode flip. */
static void rhi_shader_activate(void)
{
    rhi_target_install();
    rhi_viewport_install(rhi_mode);
    rhi_ui_install(rhi_mode);
    rhi_shader_init(&rhi_mode, rhi_shader_invalidate_bindings, rhi_set_bound_shader_state);
}

/* 01596D70 / 01596DA0 (Shader, BufferIndex, BaseIndex, NumBytes, NewValue):
 * Set{Vertex,Pixel}ShaderConstantF(BaseIndex >> 4, NewValue, (NumBytes + 15) >> 4). */
static void rhi_shader_parameter(int which, void_fn original, int pixel)
{
    rhi_fallback_kind = RHI_FB_CONSTANTS;
    const uint32_t sp = g_esp, rhi = g_ecx;
    const uint32_t start = MEM32(sp + 12) >> 4, count = (MEM32(sp + 16) + 15u) >> 4, data = MEM32(sp + 20);
    d3d_device *d;
    ++rhi_calls[which];
    if (rhi_mode != 1 || (pixel && d3d_trace_active()) || !(d = rhi_device(rhi))) {
        RHI_TRACE_FALLBACK(rhi_mode != 1 ? rhi_trace_device_reason(rhi) : pixel && d3d_trace_active() ? "d3d-trace" : rhi_trace_device_reason(rhi));
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 0x14, D3D_OK); return; }
        original();
        if (rhi_mode == 2 && (d = rhi_device(rhi)) && start <= (pixel ? 224u : 256u) &&
            count <= (pixel ? 224u : 256u) - start) {
            /* The lifted call rounds NumBytes; compare its entire final vector,
             * including bytes beyond NumBytes, against canonical storage. */
            const uint8_t *have = rhi_constant_bytes(d->constants, pixel ? 3 : 0, start);
            if (memcmp(have, GPTR(data), (size_t)count * 16))
                rhi_mismatch(which, "constants from register", start, 0, 0);
        }
        return;
    }
    ++rhi_native_calls[which];
    rhi_return(sp, 0x14, pixel ? api_set_ps_constants(d, start, data, count) : api_set_vs_constants(d, start, data, count));
}
static void rhi_set_vertex_shader_parameter(void) { rhi_shader_parameter(RHI_VS_CONST, sub_01596D70, 0); }
static void rhi_set_pixel_shader_parameter(void) { rhi_shader_parameter(RHI_PS_CONST, sub_01596DA0, 1); }

/* 01596DD0 (View, ViewProjectionMatrix, ViewOrigin): vertex c0..c3 = the matrix, c4 = the origin,
 * pixel c2 = View + 480, c1 = View + 496. */
static void rhi_set_view_parameters(void)
{
    rhi_fallback_kind = RHI_FB_CONSTANTS;
    const uint32_t sp = g_esp, rhi = g_ecx, view = MEM32(sp + 4), matrix = MEM32(sp + 8), origin = MEM32(sp + 12);
    d3d_device *d;
    ++rhi_calls[RHI_VIEW_CONST];
    if (rhi_mode != 1 || d3d_trace_active() || !(d = rhi_device(rhi))) {
        RHI_TRACE_FALLBACK(rhi_mode != 1 ? rhi_trace_device_reason(rhi) : d3d_trace_active() ? "d3d-trace" : rhi_trace_device_reason(rhi));
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_return(sp, 0xC, D3D_OK); return; }
        sub_01596DD0();
        if (rhi_mode == 2 && (d = rhi_device(rhi))) {
            const RhiConstantData *c = d->constants->data;
            if (memcmp(c->vs_f[0], GPTR(matrix), 64) || memcmp(c->vs_f[4], GPTR(origin), 16) ||
                memcmp(c->ps_f[2], GPTR(view + 480), 16) || memcmp(c->ps_f[1], GPTR(view + 496), 16))
                rhi_mismatch(RHI_VIEW_CONST, "view constants", 0, 0, 0);
        }
        return;
    }
    ++rhi_native_calls[RHI_VIEW_CONST];
    api_set_vs_constants(d, 0, matrix, 4);
    api_set_vs_constants(d, 4, origin, 1);
    api_set_ps_constants(d, 2, view + 480, 1);
    rhi_return(sp, 0xC, api_set_ps_constants(d, 1, view + 496, 1));
}

/* ---- draws. 015979B0 RHIDrawIndexedPrimitive(IndexBuffer, PrimitiveType, BaseVertexIndex, MinIndex, NumVertices,
 * StartIndex, NumPrimitives) and 01597840 RHIDrawPrimitive(PrimitiveType, BaseVertexIndex, NumPrimitives): the
 * STAT counters DrawPrimitiveCalls 0x579, RHITriangles 0x57A, RHILines 0x57B (a TMap<int> find as 00B65BD0 and
 * InterlockedExchangeAdd at the value + 12, the host's being a plain add), a device-lost test if
 * GParanoidDeviceLostChecking is set (the GLES device is never lost: its TestCooperativeLevel answers D3D_OK),
 * then SetIndices (buffer - 4 or 0, as the stream sources) and the draw with the primitive type mapped:
 * 0 triangles (4), 1 strip (5), 2 lines (2). The original asserts on a missing counter or an unknown type:
 * those take the original. */
#define RHI_STATS_MAP 0x01DCE1F4u
#define RHI_DEVICE_LOST_CHECKING 0x01D1341Cu

/* The pair found last for each counter: it stays valid while the map's pair array is the one it was found in and
 * its key is still there (a rehash moves the array or the pairs; the original walk is the fallback). */
typedef struct { uint32_t pairs, pair; } rhi_stat_slot;

static inline uint32_t rhi_stat_find(uint32_t key, rhi_stat_slot *slot)
{
    const uint32_t pairs = MEM32(RHI_STATS_MAP);
    if (pairs == slot->pairs && pairs && MEM32(slot->pair + 4) == key) return MEM32(slot->pair + 8);
    const uint32_t hash = MEM32(RHI_STATS_MAP + 0xC);
    if (!hash || (int32_t)MEM32(RHI_STATS_MAP + 4) <= 0) return 0;
    uint32_t id = MEM32(hash + ((MEM32(RHI_STATS_MAP + 0x10) - 1u) & key) * 4u);
    while (id != UINT32_MAX) {
        const uint32_t pair = pairs + id * 12u;
        if (MEM32(pair + 4) == key) {
            slot->pairs = pairs;
            slot->pair = pair;
            return MEM32(pair + 8);
        }
        id = MEM32(pair);
    }
    return 0;
}

static inline int rhi_draw_stats(uint32_t type, uint32_t primitives)
{
    static rhi_stat_slot slots[3];
    const uint32_t calls = rhi_stat_find(0x579u, &slots[0]), triangles = rhi_stat_find(0x57Au, &slots[1]), lines = rhi_stat_find(0x57Bu, &slots[2]);
    if (!calls || !triangles || !lines) return 0;
    MEM32(calls + 12) += 1u;
    MEM32(triangles + 12) += type != 2 ? primitives : 0;
    MEM32(lines + 12) += type == 2 ? primitives : 0;
    return 1;
}

static inline uint32_t rhi_primitive_type(uint32_t type) { return type == 0 ? 4u : type == 1 ? 5u : type == 2 ? 2u : 0; }

/* Mode 2: after the original ran, what its COM draw did against what the native path would draw. */
static int rhi_skip_pending_draw(uint32_t sp, uint32_t bytes);
static void rhi_skip_current_draw(uint32_t sp, uint32_t bytes);
static void rhi_check_draw(int which, uint32_t hits_before, uint32_t primitive, uint32_t base, uint32_t min_index,
                           uint32_t start, uint32_t count, uint32_t indexed)
{
    const rhi_draw_seen *s = &rhi_seen_draw;
    if (s->hits != hits_before + 1u) { rhi_mismatch(which, "COM draw calls", 0, s->hits - hits_before, 1); return; }
    rhi_check(which, "primitive", 0, s->primitive, primitive);
    rhi_check(which, "base vertex", 0, s->base, base);
    rhi_check(which, "min index", 0, s->min_index, min_index);
    rhi_check(which, "start", 0, s->start, start);
    rhi_check(which, "count", 0, s->count, count);
    rhi_check(which, "indexed", 0, s->indexed, indexed);
}

static void rhi_draw_indexed_primitive(void)
{
    rhi_fallback_kind = RHI_FB_DRAW;
    const uint32_t sp = g_esp, rhi = g_ecx, buffer = MEM32(sp + 4), type = MEM32(sp + 8);
    const uint32_t base = MEM32(sp + 12), min_index = MEM32(sp + 16), start = MEM32(sp + 24), count = MEM32(sp + 28);
    const uint32_t primitive = rhi_primitive_type(type), guest = buffer ? buffer - 4u : 0;
    d3d_device *d = rhi_mode ? rhi_device(rhi) : NULL;
    RhiDrawRecord draw = {primitive, count, base, min_index, start, MEM32(sp + 20), RHI_DRAW_INDEXED_BIT, 0};
    ++rhi_calls[RHI_DRAW_INDEXED];
    if (rhi_skip_pending_draw(sp, 0x1C)) return;
    if (rhi_mode != 1 || !primitive || !d || !rhi_draw_stats(type, count)) {
        const uint32_t hits = rhi_seen_draw.hits;
        if (rhi_mode == 2 && primitive && d)
            rhi_draw_compare_begin(d, &draw, host_or_null(guest));
        RHI_TRACE_FALLBACK(rhi_mode != 1 ? rhi_trace_device_reason(rhi) : !primitive ? "primitive-type" : !rhi_device(rhi) ? rhi_trace_device_reason(rhi) : "missing-stat-counter");
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_skip_current_draw(sp, 0x1C); return; }
        sub_015979B0();
        if (rhi_mode == 2 && primitive && d) rhi_draw_compare_end(d);
        if (rhi_mode == 2 && primitive && (d = rhi_device(rhi))) {
            const void_com_object *bound = (const void_com_object *)d->st.indices;
            rhi_check(RHI_DRAW_INDEXED, "index buffer", 0, bound ? bound->guest : 0, guest);
            rhi_check_draw(RHI_DRAW_INDEXED, hits, primitive, base, min_index, start, count, 1);
        }
        return;
    }
    ++rhi_native_calls[RHI_DRAW_INDEXED];
    api_set_indices(d, guest);
    if (count && !rhi_buffer_bindings_unlocked(d, 1)) {
        rhi_slice_note(__func__, "locked-buffer-bindings", rhi, guest, primitive, count);
        rhi_return(sp, 0x1C, D3DERR_INVALIDCALL); return;
    }
    rhi_draw_submit(d, &draw);
    rhi_return(sp, 0x1C, D3D_OK);
}

static void rhi_draw_primitive(void)
{
    rhi_fallback_kind = RHI_FB_DRAW;
    const uint32_t sp = g_esp, rhi = g_ecx, type = MEM32(sp + 4), base = MEM32(sp + 8), count = MEM32(sp + 12);
    const uint32_t primitive = rhi_primitive_type(type);
    d3d_device *d = rhi_mode ? rhi_device(rhi) : NULL;
    RhiDrawRecord draw = {primitive, count, 0, 0, base, 0, 0, 0};
    ++rhi_calls[RHI_DRAW];
    if (rhi_skip_pending_draw(sp, 0x0C)) return;
    if (rhi_mode != 1 || !primitive || !d || !rhi_draw_stats(type, count)) {
        const uint32_t hits = rhi_seen_draw.hits;
        if (rhi_mode == 2 && primitive && d) rhi_draw_compare_begin(d, &draw, d->st.indices);
        RHI_TRACE_FALLBACK(rhi_mode != 1 ? rhi_trace_device_reason(rhi) : !primitive ? "primitive-type" : !rhi_device(rhi) ? rhi_trace_device_reason(rhi) : "missing-stat-counter");
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_skip_current_draw(sp, 0x0C); return; }
        sub_01597840();
        if (rhi_mode == 2 && primitive && d) rhi_draw_compare_end(d);
        if (rhi_mode == 2 && primitive && (d = rhi_device(rhi))) rhi_check_draw(RHI_DRAW, hits, primitive, 0, 0, base, count, 0);
        return;
    }
    ++rhi_native_calls[RHI_DRAW];
    if (count && !rhi_buffer_bindings_unlocked(d, 0)) {
        rhi_slice_note(__func__, "locked-buffer-bindings", rhi, base, primitive, count);
        rhi_return(sp, 0xC, D3DERR_INVALIDCALL); return;
    }
    rhi_draw_submit(d, &draw);
    rhi_return(sp, 0xC, D3D_OK);
}

/* 01597B50 DrawPrimitiveUP(PrimitiveType, NumPrimitives, VertexData, VertexDataStride) and 01597CD0
 * DrawIndexedPrimitiveUP(PrimitiveType, MinVertexIndex, NumVertices, NumPrimitives, IndexData, IndexDataStride,
 * VertexData, VertexDataStride): the statistics as above, SetStreamSourceFreq(0, 1), then the D3D9 UP draw (the
 * device's UP draw with the post-effects hook and the stream unbinding); the index format is INDEX16 for a stride
 * of two bytes, else INDEX32. */
/* Shared state mutation: QA executes this same native reset on a shadow. */
static void rhi_up_reset_state(d3d_device *d, uint32_t count, int indexed, int shadow)
{
    if (!count) return;
    if (d->st.streams[0]) {
        if (shadow) d->st.streams[0] = NULL;
        else { bind_ref(&d->st.streams[0], NULL); DIRTY(d, d->st.streams[0]); }
    }
    if (d->st.stream_offset[0]) {
        d->st.stream_offset[0] = 0;
        if (!shadow) DIRTY(d, d->st.stream_offset[0]);
    }
    if (d->st.stream_stride[0]) {
        d->st.stream_stride[0] = 0;
        if (!shadow) DIRTY(d, d->st.stream_stride[0]);
    }
    if (!shadow) bound_stream[0] = rhi_producer.streams[0] = 0;
    if (indexed) {
        if (d->st.indices) {
            if (shadow) d->st.indices = NULL;
            else { if (rhi_mode) rhi_buffer_ref_set(&d->st.indices, NULL); else bind_ref(&d->st.indices, NULL); DIRTY(d, d->st.indices); }
        }
        if (!shadow) bound_indices = rhi_producer.indices = 0;
    }
}
static uint64_t rhi_native_skipped_draws;
static int rhi_skip_pending_draw(uint32_t sp, uint32_t bytes)
{
    if (rhi_mode != 1 || (!rhi_native_skip_invalid_decl &&
        (!rhi_native_skip_pending || !rhi_native_lossy_skip_enabled()))) return 0;
    rhi_slice_note("rhi_skip_pending_draw", rhi_native_skip_invalid_decl ?
        "invalid-declaration" : "pending-setter-fallback", g_ecx, sp, bytes, 0);
    int invalid_decl = rhi_native_skip_invalid_decl;
    rhi_native_skip_pending = 0;
    rhi_native_skip_invalid_decl = 0;
    if (!invalid_decl) {
        rhi_fallback_kind = RHI_FB_DRAW;
        rhi_note_native_fallback("pending-setter-fallback");
        rhi_native_skip_pending = 0;
    }
    ++rhi_native_skipped_draws;
    rhi_return(sp, bytes, D3D_OK);
    return 1;
}
static void rhi_skip_current_draw(uint32_t sp, uint32_t bytes)
{
    rhi_slice_note("rhi_skip_current_draw", "unsupported-draw", g_ecx, sp, bytes, 0);
    rhi_native_skip_pending = 0;
    ++rhi_native_skipped_draws;
    rhi_return(sp, bytes, D3D_OK);
}
static void rhi_up_set_frequency(d3d_device *d, int shadow)
{
    if (!shadow) api_set_stream_source_freq(d, 0, 1);
    else if (!d->recording) d->st.stream_freq[0] = 1;
}
/* An invalid-declaration UP draw returns before submit. Apply the same
 * stream, index, and frequency cleanup as rhi_up_native_submit, or the next
 * draw inherits the user-pointer binding. Lossy setter skips are unchanged. */
static void rhi_up_abandon_invalid_decl(d3d_device *d, uint32_t count, int indexed)
{
    if (rhi_mode != 1 || !rhi_native_skip_invalid_decl || !d) return;
    rhi_up_set_frequency(d, 0);
    rhi_up_reset_state(d, count, indexed, 0);
}
static int rhi_up_reset_matches(const d3d_device *d, const d3d_device *shadow)
{
    return d->st.stream_freq[0] == shadow->st.stream_freq[0] &&
        d->st.streams[0] == shadow->st.streams[0] &&
        d->st.stream_offset[0] == shadow->st.stream_offset[0] &&
        d->st.stream_stride[0] == shadow->st.stream_stride[0] &&
        d->st.indices == shadow->st.indices;
}
static uint32_t rhi_up_native_submit(d3d_device *d, const RhiDrawRecord *a,
    uint32_t data, uint32_t stride, uint32_t indices, int index32, int shadow)
{
    rhi_up_set_frequency(d, shadow);
    if (shadow) {
        rhi_copy_observe_draw(d,a,data,stride,indices,index32);
        rhi_up_compare_begin(a, data, stride, indices, index32);
    }
    else if (!rhi_copy_draw_enabled || !rhi_copy_intercept_draw(d,a,data,stride,indices,index32)) {
        if (!rhi_up_submit(d, a, data, stride, indices, index32))
            rhi_slice_note(__func__, "invalid-up-data", data, stride, indices, a->primitives);
    }
    rhi_up_reset_state(d, a->primitives, !!(a->flags & RHI_DRAW_INDEXED_BIT), shadow);
    /* The lifted D3D9 entry points also drop rejected draws and return OK. */
    return D3D_OK;
}
static void rhi_up_compare_lifted(d3d_device *d, const RhiDrawRecord *draw,
    uint32_t data, uint32_t stride, uint32_t indices, int index32, void (*original)(void))
{
    d3d_device shadow = *d;
    rhi_up_native_submit(&shadow, draw, data, stride, indices, index32, 1);
    original();
    rhi_up_compare_end(rhi_up_reset_matches(d, &shadow));
}
static void rhi_draw_primitive_up(void)
{
    rhi_fallback_kind = RHI_FB_DRAW;
    const uint32_t sp = g_esp, rhi = g_ecx, type = MEM32(sp + 4), count = MEM32(sp + 8), data = MEM32(sp + 12), stride = MEM32(sp + 16);
    const uint32_t primitive = rhi_primitive_type(type);
    d3d_device *d = rhi_mode ? rhi_device(rhi) : NULL;
    RhiDrawRecord draw = {primitive, count, 0, 0, 0, 0, 0, 0};
    ++rhi_calls[RHI_DRAW_UP];
    if (__builtin_expect(rhi_trace_enabled, 0)) rhi_up_event(RHI_UP_CALLS, 1);
    rhi_up_abandon_invalid_decl(d, count, 0);
    if (rhi_skip_pending_draw(sp, 0x10)) return;
    if (rhi_mode != 1 || !primitive || !d || !rhi_draw_stats(type, count)) {
        RHI_TRACE_FALLBACK(rhi_mode != 1 ? rhi_trace_device_reason(rhi) : !primitive ? "primitive-type" : !rhi_device(rhi) ? rhi_trace_device_reason(rhi) : "missing-stat-counter");
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_skip_current_draw(sp, 0x10); return; }
        if (rhi_mode == 2 && primitive && d)
            rhi_up_compare_lifted(d, &draw, data, stride, 0, 0, sub_01597B50);
        else sub_01597B50();
        return;
    }
    ++rhi_native_calls[RHI_DRAW_UP];
    rhi_return(sp, 0x10, rhi_up_native_submit(d, &draw, data, stride, 0, 0, 0));
}

static void rhi_draw_indexed_primitive_up(void)
{
    rhi_fallback_kind = RHI_FB_DRAW;
    const uint32_t sp = g_esp, rhi = g_ecx, type = MEM32(sp + 4), min_index = MEM32(sp + 8), vertices = MEM32(sp + 12);
    const uint32_t count = MEM32(sp + 16), indices = MEM32(sp + 20), format = MEM32(sp + 24) != 2 ? 102u : 101u;
    const uint32_t data = MEM32(sp + 28), stride = MEM32(sp + 32), primitive = rhi_primitive_type(type);
    d3d_device *d = rhi_mode ? rhi_device(rhi) : NULL;
    RhiDrawRecord draw = {primitive, count, 0, min_index, 0, vertices, RHI_DRAW_INDEXED_BIT, 0};
    ++rhi_calls[RHI_DRAW_INDEXED_UP];
    if (__builtin_expect(rhi_trace_enabled, 0)) rhi_up_event(RHI_UP_CALLS, 1);
    rhi_up_abandon_invalid_decl(d, count, 1);
    if (rhi_skip_pending_draw(sp, 0x20)) return;
    if (rhi_mode != 1 || !primitive || !d || !rhi_draw_stats(type, count)) {
        RHI_TRACE_FALLBACK(rhi_mode != 1 ? rhi_trace_device_reason(rhi) : !primitive ? "primitive-type" : !rhi_device(rhi) ? rhi_trace_device_reason(rhi) : "missing-stat-counter");
        if (rhi_mode == 1 && rhi_native_lossy_skip_enabled()) { rhi_skip_current_draw(sp, 0x20); return; }
        if (rhi_mode == 2 && primitive && d)
            rhi_up_compare_lifted(d, &draw, data, stride, indices, format == 102, sub_01597CD0);
        else sub_01597CD0();
        return;
    }
    ++rhi_native_calls[RHI_DRAW_INDEXED_UP];
    rhi_return(sp, 0x20, rhi_up_native_submit(d, &draw, data, stride, indices, format == 102, 0));
}

/* Pixel comparison of the two paths on one running scene (QA only): with userdata/rhi-flip present when the
 * game starts, the file is read once per 30 frames: 0 = the COM path, anything else = the native path. */
static int rhi_flip;

void d3d_rhi_present(void);
void d3d_rhi_present(void)
{
    static uint32_t divider;
    if (!rhi_flip || ++divider < 30) return;
    divider = 0;
    char path[1100];
    snprintf(path, sizeof path, "%s/rhi-flip", void_data_dir());
    FILE *file = fopen(path, "rb");
    const int value = file ? fgetc(file) : '1';
    if (file) fclose(file);
    const int mode = value == '0' ? 3 : 1;   /* 3: the handlers stay registered and take the original */
    if (mode != rhi_mode) {
        void_log("[native-rhi] flip: mode %d", mode);
        __atomic_store_n(&rhi_mode, mode, __ATOMIC_RELAXED);
        rhi_target_configure(mode);
    }
}

/* Per-frame interval: existing fields stay in place; fallback-kind deltas are appended. */
void d3d_rhi_log(uint32_t frames);
void d3d_rhi_log(uint32_t frames)
{
    static uint64_t last[RHI_COUNT], last_native[RHI_COUNT];
    static uint64_t last_fallbacks, last_skipped_draws, last_fallback_kinds[RHI_FB_COUNT];
    if (!frames) return;
    char line[1280];
    size_t used = (size_t)snprintf(line, sizeof line, "[rhi] calls per frame (native):");
    for (int i = 0; i < RHI_COUNT && used < sizeof line - 128; ++i) {
        used += (size_t)snprintf(line + used, sizeof line - used, " %s %.0f (%.0f)", rhi_names[i],
                                 (double)(rhi_calls[i] - last[i]) / frames,
                                 (double)(rhi_native_calls[i] - last_native[i]) / frames);
        last[i] = rhi_calls[i];
        last_native[i] = rhi_native_calls[i];
    }
    static uint64_t last_decl_reject, last_decl_offthread;
    uint64_t decl_reject = rhi_shader_decl_rejects();
    uint64_t decl_offthread = rhi_shader_decl_offthread();
    used += (size_t)snprintf(line + used, sizeof line - used, " native_fallbacks=%llu native_skipped_draws=%llu decl_reject=%llu decl_offthread=%llu",
        (unsigned long long)(rhi_native_fallbacks - last_fallbacks),
        (unsigned long long)(rhi_native_skipped_draws - last_skipped_draws),
        (unsigned long long)(decl_reject - last_decl_reject),
        (unsigned long long)(decl_offthread - last_decl_offthread));
    last_fallbacks = rhi_native_fallbacks;
    last_skipped_draws = rhi_native_skipped_draws;
    last_decl_reject = decl_reject;
    last_decl_offthread = decl_offthread;
    for (unsigned i = 0; i < RHI_FB_COUNT && used < sizeof line - 40; ++i) {
        used += (size_t)snprintf(line + used, sizeof line - used, " fb_%s=%llu", rhi_fallback_names[i],
            (unsigned long long)(rhi_native_fallback_kinds[i] - last_fallback_kinds[i]));
        last_fallback_kinds[i] = rhi_native_fallback_kinds[i];
    }
    void_log("%s", line);
    rhi_slice_log();
}

#include "rhi_viewport.inc"

#include "rhi_ui.inc"
