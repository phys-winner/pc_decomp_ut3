/* RH16. Guest W8 layout/ABI: functions_0693.c:10108..11400. Only cold
 * creation/reset/teardown still enter 0158BC90's legacy host bootstrap.
 * +0A0 is a guest-only global read and stays lifted. No direct C-to-C callers
 * of the operation/deleting entries exist in this executable. */
/* EndDrawingViewport's device calls, from the IDirect3DDevice9 table in
 * d3d9_device.c: SetVertexShader 0x170, SetStreamSource 0x190, SetIndices
 * 0x1A0, SetPixelShader 0x1AC, EndScene 0xA8. SetVertexDeclaration (0x15C)
 * and SetFVF (0x164) are not in that sequence, so declaration and FVF stay.
 * Indices are cleared. Stream frequencies are not. */
#ifndef RHI_PRESENT_DRAW_UNBOUND
#define RHI_PRESENT_DRAW_UNBOUND
static int rhi_present_draw_unbound(const d3d_device *d)
{
    if (d->ds || d->st.vs || d->st.ps) return 0;
    for (unsigned i = 0; i < 16; ++i)
        if (d->st.textures[i] || d->st.streams[i] || d->st.stream_offset[i] || d->st.stream_stride[i]) return 0;
    return 1;
}
#endif
#ifdef RHI_VIEWPORT_BACKEND
enum {
    RHI_PRESENT_MISS_SIZE, RHI_PRESENT_MISS_INTERVAL, RHI_PRESENT_MISS_AHEAD,
    RHI_PRESENT_MISS_FRAME, RHI_PRESENT_MISS_UNBOUND, RHI_PRESENT_MISS_SCENE,
    RHI_PRESENT_MISS_MISSING, RHI_PRESENT_MISS_RETURN, RHI_PRESENT_MISS_IDENTITY,
    RHI_PRESENT_MISS_FIELDS
};
static uint64_t rhi_present_counts[RHI_PRESENT_COUNTERS];
static uint64_t rhi_present_field_misses[RHI_PRESENT_MISS_FIELDS];
static _Thread_local int rhi_present_observations;
static void rhi_present_field_miss(int field)
{
    if (!__builtin_expect(rhi_trace_enabled, 0) || field < 0 || field >= RHI_PRESENT_MISS_FIELDS) return;
    __atomic_fetch_add(&rhi_present_field_misses[field], 1, __ATOMIC_RELAXED);
}
void rhi_present_note_return(int ok)
{ if (!ok) rhi_present_field_miss(RHI_PRESENT_MISS_RETURN); }
void rhi_present_note_missing(int ok)
{ if (!ok) rhi_present_field_miss(RHI_PRESENT_MISS_MISSING); }
void rhi_present_compare_begin(const RhiPresentRecord *candidate)
{ rhi_present_candidate = candidate; rhi_present_observations = 0; }
int rhi_present_compare_end(void)
{
    rhi_present_candidate = NULL;
    return rhi_present_observations == 1;
}
static void rhi_present_observe_legacy(d3d_device *d, const present_args *a, uint32_t frames_ahead)
{
    const RhiPresentRecord *want = rhi_present_candidate;
    RhiPresentRecord have = {0};
    if (!rhi_viewport_observe_present(d, &have)) {
        ++rhi_present_observations; rhi_present_field_miss(RHI_PRESENT_MISS_MISSING);
        rhi_present_compare(0); return;
    }
    have.backbuffer = d->backbuffer; have.auto_depth = d->auto_depth;
    have.backing_width = d->backbuffer->width; have.backing_height = d->backbuffer->height;
    have.interval = d->pp[13]; have.frames_ahead = frames_ahead; have.frame = a->frame;
    have.discard_depth = !!(d->pp[11] & 2u); have.discard_color = d->pp[6] == 1;
    have.scene_open = !!d->in_scene;
    have.unbound = rhi_present_draw_unbound(d);
    ++rhi_present_observations;
    rhi_present_compare(rhi_present_equal(want, &have));
}
void rhi_present_event(unsigned event, uint64_t amount)
{
    if (!__builtin_expect(rhi_trace_enabled, 0) || event >= RHI_PRESENT_COUNTERS) return;
    if (event == RHI_PRESENT_AHEAD) {
        uint64_t old = __atomic_load_n(&rhi_present_counts[event], __ATOMIC_RELAXED);
        while (old < amount && !__atomic_compare_exchange_n(&rhi_present_counts[event], &old,
            amount, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
    } else __atomic_fetch_add(&rhi_present_counts[event], amount, __ATOMIC_RELAXED);
}
void rhi_present_compare(int match)
{
    __atomic_fetch_add(&rhi_present_counts[RHI_PRESENT_COMPARE], 1, __ATOMIC_RELAXED);
    if (!match) __atomic_fetch_add(&rhi_present_counts[RHI_PRESENT_MISMATCH], 1, __ATOMIC_RELAXED);
}
void rhi_present_trace(void)
{
    uint64_t n[RHI_PRESENT_COUNTERS];
    for (unsigned i = 0; i < RHI_PRESENT_COUNTERS; ++i)
        n[i] = __atomic_load_n(&rhi_present_counts[i], __ATOMIC_RELAXED);
    if (!rhi_trace_enabled) {
        void_log("[rhi-present] presents=%llu skipped=%llu waits=%llu frames-ahead=%llu compares=%llu mismatches=%llu (cumulative; ahead is maximum limit)",
            (unsigned long long)n[0], (unsigned long long)n[1], (unsigned long long)n[2],
            (unsigned long long)n[3], (unsigned long long)n[4], (unsigned long long)n[5]);
        return;
    }
    uint64_t m[RHI_PRESENT_MISS_FIELDS];
    for (unsigned i = 0; i < RHI_PRESENT_MISS_FIELDS; ++i)
        m[i] = __atomic_load_n(&rhi_present_field_misses[i], __ATOMIC_RELAXED);
    void_log("[rhi-present] presents=%llu skipped=%llu waits=%llu frames-ahead=%llu compares=%llu mismatches=%llu mismatch-size=%llu mismatch-interval=%llu mismatch-ahead=%llu mismatch-frame=%llu mismatch-unbound=%llu mismatch-scene=%llu mismatch-missing=%llu mismatch-return=%llu mismatch-identity=%llu (cumulative; ahead is maximum limit)",
        (unsigned long long)n[0], (unsigned long long)n[1], (unsigned long long)n[2],
        (unsigned long long)n[3], (unsigned long long)n[4], (unsigned long long)n[5],
        (unsigned long long)m[RHI_PRESENT_MISS_SIZE], (unsigned long long)m[RHI_PRESENT_MISS_INTERVAL],
        (unsigned long long)m[RHI_PRESENT_MISS_AHEAD], (unsigned long long)m[RHI_PRESENT_MISS_FRAME],
        (unsigned long long)m[RHI_PRESENT_MISS_UNBOUND], (unsigned long long)m[RHI_PRESENT_MISS_SCENE],
        (unsigned long long)m[RHI_PRESENT_MISS_MISSING], (unsigned long long)m[RHI_PRESENT_MISS_RETURN],
        (unsigned long long)m[RHI_PRESENT_MISS_IDENTITY]);
}
int rhi_present_equal(const RhiPresentRecord *a, const RhiPresentRecord *b)
{
    int size = a->width == b->width && a->height == b->height &&
        a->backing_width == b->backing_width && a->backing_height == b->backing_height;
    int interval = a->interval == b->interval;
    int ahead = a->frames_ahead == b->frames_ahead;
    int frame = a->frame == b->frame;
    int unbound = a->unbound == b->unbound;
    int scene = a->scene_open == b->scene_open;
    int identity = a->viewport == b->viewport && a->generation == b->generation &&
        a->backbuffer == b->backbuffer && a->auto_depth == b->auto_depth &&
        a->discard_depth == b->discard_depth && a->discard_color == b->discard_color;
    if (__builtin_expect(rhi_trace_enabled, 0) && !(size && interval && ahead && frame && unbound && scene && identity)) {
        if (!size) rhi_present_field_miss(RHI_PRESENT_MISS_SIZE);
        if (!interval) rhi_present_field_miss(RHI_PRESENT_MISS_INTERVAL);
        if (!ahead) rhi_present_field_miss(RHI_PRESENT_MISS_AHEAD);
        if (!frame) rhi_present_field_miss(RHI_PRESENT_MISS_FRAME);
        if (!unbound) rhi_present_field_miss(RHI_PRESENT_MISS_UNBOUND);
        if (!scene) rhi_present_field_miss(RHI_PRESENT_MISS_SCENE);
        if (!identity) rhi_present_field_miss(RHI_PRESENT_MISS_IDENTITY);
    }
    return size && interval && ahead && frame && unbound && scene && identity;
}
typedef struct { present_args timing; RhiPresentRecord record; } RhiPresentCommand;
static void rhi_present_run(void *data)
{
    const RhiPresentCommand *a = data;
    d3d_rt_mirror_frame(a->timing.frame);
    present_game_cpu_ns = a->timing.game_cpu_ns;
    present_query_sleep_ns = a->timing.query_sleep_ns;
    present_game_stats = a->timing.stats;
    int ok = d3d_vk_active ? rhi_vk_present_record(&a->record) : gl_present_kernel(RDEV, &a->record);
    rhi_present_event(ok ? RHI_PRESENT_PRESENTS : RHI_PRESENT_SKIPPED, 1);
    d3d_rt_mirror_frame(a->timing.frame + 1);
    d3d_rt_frame_done();
}
void rhi_present_submit(d3d_device *d, const RhiPresentRecord *record)
{
    static uint32_t logged_frame;
    if (d->frame - logged_frame >= 300) { d3d_query_log(d->frame - logged_frame); logged_frame = d->frame; }
    struct timespec cpu;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &cpu);
    RhiPresentCommand a = {.timing = {d->frame,
        (uint64_t)cpu.tv_sec * 1000000000ull + (uint64_t)cpu.tv_nsec, d3d_query_sleep_ns(), {0}}, .record = *record};
    d3d_rt_stats(&a.timing.stats);
    d3d_rt_sync_state(d);
    d3d_rt_frame_queued();
    d3d_rt_call(rhi_present_run, &a, sizeof a);
    d3d_rt_flush();
    rhi_present_event(RHI_PRESENT_AHEAD, record->frames_ahead);
    d3d_rt_frame_wait((int)record->frames_ahead);
    if (__builtin_expect(rhi_trace_enabled, 0)) {
        d3d_rt_stats_t after;
        d3d_rt_stats(&after);
        rhi_present_event(RHI_PRESENT_WAITS, after.frame_waits - a.timing.stats.frame_waits);
    }
}
static void rhi_present_direct(d3d_device *d)
{
    RhiPresentRecord a;
    if (rhi_viewport_describe_present(d, &a)) rhi_present_submit(d, &a);
    else d3d_gl_present_legacy(d); /* direct startup movie before RHI association */
}
static void rhi_present_legacy_compare(d3d_device *d)
{
    RhiPresentRecord a;
    if (rhi_present_candidate || !rhi_viewport_describe_present(d, &a)) {
        d3d_gl_present_checked(d); return;
    }
    /* Direct loading/movie presents have no EndDrawingViewport QA scope. */
    rhi_present_compare_begin(&a);
    d3d_gl_present_checked(d);
    rhi_present_compare(rhi_present_compare_end());
}
#else
extern void sub_015961E0(void), sub_01595D20(void), sub_015960A0(void);
extern void sub_015962D0(void), sub_01596460(void), sub_01595FD0(void);
extern void sub_01595D80(void), sub_015972D0(void);
extern int void_d3d_scene_open;
extern void ut3_adpf_work_end(void);
extern void d3d_rhi_present(void);
extern void void_postfx_present(uint32_t);

#define RHI_VIEWPORT_KIND ((RhiRefKind)19)
typedef struct RhiViewport {
    struct RhiViewport *next;
    RhiHandle identity;
    uint32_t guest, rhi, width, height, fullscreen, backbuffer;
    uint64_t generation, backing_identity;
    d3d_surface *backing;
    uint32_t window_serial, backing_guest;
} RhiViewport;
static RhiViewport *rhi_viewports;
static uint32_t rhi_viewport_present_guest;

static RhiViewport *rhi_viewport_find(uint32_t guest)
{
    for (RhiViewport *v = rhi_viewports; v; v = v->next)
        if (v->guest == guest) return v;
    return NULL;
}
static RhiViewport *rhi_viewport_adopt(uint32_t guest, uint32_t rhi)
{
    if (!guest) return NULL;
    RhiViewport *v = rhi_viewport_find(guest);
    if (!v) {
        v = calloc(1, sizeof *v);
        if (!v) void_fatal("Native viewport allocation failed");
        v->guest = guest; v->rhi = rhi;
        v->identity = rhi_refs_create(RHI_VIEWPORT_KIND, guest, guest + 8, v, 28);
        v->next = rhi_viewports; rhi_viewports = v;
    }
    uint32_t w = MEM32(guest + 0x10), h = MEM32(guest + 0x14);
    uint32_t fs = MEM32(guest + 0x18), bb = MEM32(rhi + 0x10);
    d3d_surface *backing = g_d3d_device ? g_d3d_device->backbuffer : NULL;
    RhiSurface *surface = bb ? rhi_surface_adopt(bb + 12, 0) : NULL;
    uint64_t backing_identity = surface ? surface->handle : 0;
    uint32_t backing_guest = bb ? MEM32(bb + 8) : 0, window_serial = rhi_present_window_serial();
    if (!v->generation || w != v->width || h != v->height || fs != v->fullscreen || bb != v->backbuffer ||
        backing != v->backing || backing_identity != v->backing_identity ||
        backing_guest != v->backing_guest || window_serial != v->window_serial) {
        ++v->generation;
        v->width = w; v->height = h; v->fullscreen = fs; v->backbuffer = bb;
        v->backing = backing; v->backing_identity = backing_identity;
        v->backing_guest = backing_guest; v->window_serial = window_serial;
    }
    return v;
}
static d3d_device *rhi_viewport_device(uint32_t rhi)
{
    /* Mode 1 is the SL2 instance, not RHI+0xC. Recording stays on the COM path.
     * Modes 0 and 2 still require the stored com.guest (rhi_context_accept). */
    if (rhi_mode == 1) {
        if (!rhi_context_lookup(rhi) || !g_d3d_device || g_d3d_device->recording) return NULL;
        if (MEM32(rhi + 0xC) != g_d3d_device->com.guest) return NULL;
        return g_d3d_device;
    }
    if (!g_d3d_device) return NULL;
    return rhi_context_accept(rhi, MEM32(rhi + 0xC), g_d3d_device->com.guest, g_d3d_device, rhi_mode);
}
extern void rhi_present_note_return(int ok);
extern void rhi_present_note_missing(int ok);
static int rhi_viewport_unbound(const d3d_device *d)
{ return rhi_present_draw_unbound(d); }
static RhiPresentRecord rhi_viewport_record(const RhiViewport *v, const d3d_device *d)
{
    return (RhiPresentRecord){.viewport = v->identity, .generation = v->generation,
        .backbuffer = d->backbuffer, .auto_depth = d->auto_depth,
        .width = v->width, .height = v->height,
        .backing_width = d->backbuffer->width, .backing_height = d->backbuffer->height,
        .interval = d->pp[13], .frames_ahead = 1,
        .frame = d->frame, .discard_depth = !!(d->pp[11] & 2u), .discard_color = d->pp[6] == 1,
        .scene_open = !!d->in_scene, .unbound = rhi_mode == 2 ? rhi_viewport_unbound(d) : 0};
}
int rhi_viewport_describe_present(d3d_device *d, RhiPresentRecord *out)
{
    if ((rhi_mode != 1 && rhi_mode != 2) || rhi_context_binding.legacy != d) return 0;
    for (RhiViewport *v = rhi_viewports; v; v = v->next)
        if (v->rhi == rhi_context_binding.guest &&
            (!rhi_viewport_present_guest || v->guest == rhi_viewport_present_guest)) {
            v = rhi_viewport_adopt(v->guest, v->rhi);
            *out = rhi_viewport_record(v, d); return 1;
        }
    return 0;
}
int rhi_viewport_observe_present(d3d_device *d, RhiPresentRecord *out)
{
    if (!rhi_viewport_describe_present(d, out)) return 0;
    RhiViewport *v = rhi_viewport_find(rhi_viewport_present_guest);
    if (!v) v = rhi_viewports;
    if (!v) return 0;
    out->viewport = rhi_refs_borrow(v->guest, RHI_VIEWPORT_KIND);
    out->width = MEM32(v->guest + 0x10); out->height = MEM32(v->guest + 0x14);
    return 1;
}
void rhi_viewport_create(void)
{
    uint32_t sp = g_esp, rhi = g_ecx, out = ARG(0);
    uint32_t window = ARG(1), w = ARG(2), h = ARG(3), fs = ARG(4);
    sub_015961E0(); /* guest allocator/list and the permitted initial bootstrap */
    uint32_t ref = MEM32(out);
    if (ref) { rhi_device(rhi); rhi_viewport_adopt(ref - 8, rhi); }
    if (rhi_mode == 2) rhi_present_compare(g_esp == sp + 24 && g_eax == out && ref &&
        MEM32(ref) == rhi && MEM32(ref + 4) == window && MEM32(ref + 8) == w &&
        MEM32(ref + 12) == h && MEM32(ref + 16) == fs && MEM32(ref - 4) == 1);
}
void rhi_viewport_resize(void)
{
    uint32_t sp = g_esp, rhi = g_ecx, ref = ARG(0), w = ARG(1), h = ARG(2), fs = ARG(3);
    sub_01595D20(); /* reset/resource notifications remain in the cold bootstrap */
    for (RhiViewport *v = rhi_viewports; v; v = v->next)
        if (v->rhi == rhi) ++v->generation;
    if (ref) { rhi_device(rhi); rhi_viewport_adopt(ref - 8, rhi); }
    if (rhi_mode == 2) rhi_present_compare(g_esp == sp + 20 && ref &&
        MEM32(ref + 8) == w && MEM32(ref + 12) == h && MEM32(ref + 16) == fs);
}
void rhi_viewport_destroy(void)
{
    uint32_t guest = g_ecx;
    RhiViewport **link = &rhi_viewports;
    while (*link && (*link)->guest != guest) link = &(*link)->next;
    RhiViewport *v = *link;
    if (v) {
        *link = v->next;
        if (rhi_viewport_present_guest == guest) rhi_viewport_present_guest = 0;
        rhi_refs_retire(guest, RHI_VIEWPORT_KIND);
        rhi_refs_reclaim(v->identity); /* no queued record holds the side table */
        free(v);
    }
    sub_015960A0(); /* original removes the guest list and runs cold device update */
}
int rhi_viewport_scene_open(void)
{ return void_d3d_scene_open; } /* canonical for both native and direct movie callers */

static uint32_t rhi_viewport_scope(uint32_t *saved_sp)
{
    *saved_sp = g_esp; g_esp -= 64;
    uint32_t scope = g_esp + 16, stat = 0x578;
    void_call_guest_this(0x004050E0u, scope, 1, &stat);
    return scope;
}
static void rhi_viewport_scope_end(uint32_t scope, uint32_t sp, uint32_t pop)
{
    void_call_guest_this(0x00405190u, scope, 0, NULL);
    g_esp = sp + 4 + pop;
}
static void rhi_viewport_drop(uint32_t guest)
{
    if (!guest || --MEM32(guest + 4)) return;
    uint32_t one = 1;
    void_call_guest_this(MEM32(MEM32(guest)), guest, 1, &one);
}
void rhi_viewport_backbuffer(void)
{
    uint32_t sp = g_esp, rhi = g_ecx, out = ARG(0), bb = MEM32(rhi + 0x10);
    d3d_device *d = rhi_viewport_device(rhi);
    if (!d || rhi_mode != 1) {
        uint32_t count = bb ? MEM32(bb + 4) : 0;
        sub_01595FD0();
        if (rhi_mode == 2) rhi_present_compare(g_eax == out && g_esp == sp + 12 &&
            MEM32(out) == (bb ? bb + 12 : 0) && (!bb || MEM32(bb + 4) == count + 1));
        return;
    }
    MEM32(out) = bb ? bb + 12 : 0;
    if (bb) { rhi_surface_adopt(bb + 12, 0); ++MEM32(bb + 4); }
    rhi_return(sp, 8, out);
}
extern int rhi_boot_native_enabled(void);
void rhi_viewport_begin(void)
{
    uint32_t sp = g_esp, rhi = g_ecx, ref = ARG(0), guest = ref ? ref - 8 : 0;
    d3d_device *d = rhi_viewport_device(rhi);
    /* The NVIDIA-only config call is not a phone capability. Keep its exact
     * assertion/config/error behavior instead of guessing its return value. */
    if (!d || !guest || MEM32(rhi + 0x20) || MEM32(0x01E19058u) == 0x10DEu || rhi_mode == 3) {
        if (rhi_boot_native_enabled())
            void_fatal("[rhi-boot] BeginDrawingViewport cannot use legacy device: rhi=%08X ref=%08X active=%08X vendor=%08X bound=%u",
                rhi, ref, MEM32(rhi + 0x20), MEM32(0x01E19058u), !!d);
        sub_015962D0(); return;
    }
    RhiViewport *v = rhi_viewport_adopt(guest, rhi);
    rhi_viewport_present_guest = guest;
    if (rhi_mode == 2) {
        uint32_t count = MEM32(guest + 4);
        sub_015962D0();
        int match = g_esp == sp + 8 && MEM32(rhi + 0x20) == guest && MEM32(guest + 4) == count + 1 &&
            d->in_scene && rhi_viewport_scene_open() && d->rt[0] == d->backbuffer && !d->ds &&
            d->st.viewport[2] == v->width && d->st.viewport[3] == v->height;
        for (unsigned i = 0; i < 16; ++i) match &= !d->st.textures[i];
        rhi_present_compare(match); return;
    }
    uint32_t scope = rhi_viewport_scope(&sp);
    MEM32(rhi + 0x20) = guest; ++MEM32(guest + 4);
    d->in_scene = void_d3d_scene_open = 1;
    void_call_guest(0x00E47600u, 0, NULL, 0);
    int32_t anisotropy = (int32_t)MEM32(0x01DED89Cu);
    uint32_t aniso = anisotropy < 1 ? 1u : anisotropy >= 16 ? 16u : (uint32_t)anisotropy;
    for (unsigned i = 0; i < 16; ++i) {
        api_set_sampler_state(d, i, 10, aniso);
        if (d->st.textures[i]) api_set_texture(d, i, 0);
    }
    if (bind_surface(&d->rt[0], d->backbuffer) | bind_surface(&d->ds, NULL)) d->fbo_dirty = 1;
    set_default_viewport(d, d->backbuffer);
    uint32_t vp[6] = {0, 0, v->width, v->height, 0, MEM32(0x017343D8u)};
    api_set_viewport(d, vp);
    rhi_viewport_scope_end(scope, sp, 4);
}
static void rhi_viewport_sync(uint32_t rhi, uint32_t scratch, int issue)
{
    uint32_t guest = MEM32(rhi + 0x54);
    if (!guest) return;
    d3d_query *backend = host_or_null(guest);
    if (!backend || backend->type != 8) void_fatal("Native viewport has a foreign frame event");
    RhiQuery event = {.backend = backend}; /* typed view of bootstrap's one event */
    if (issue) { rhi_query_issue(&event, 1); return; }
    MEM32(scratch) = 0;
    do {
        if (!rhi_query_available(&event)) rhi_present_event(RHI_PRESENT_WAITS, 1);
        if (!rhi_query_wait_data(rhi, &event, scratch, 4, 1)) break;
    } while (!MEM32(scratch));
}
void rhi_viewport_end(void)
{
    uint32_t sp = g_esp, rhi = g_ecx, ref = ARG(0), present = ARG(1);
    uint32_t guest = ref ? ref - 8 : 0;
    d3d_device *d = rhi_viewport_device(rhi);
    if (!d || !guest || MEM32(rhi + 0x20) != guest || rhi_mode == 3) {
        if (rhi_boot_native_enabled())
            void_fatal("[rhi-boot] EndDrawingViewport cannot use legacy device: rhi=%08X ref=%08X active=%08X present=%u lock=%u bound=%u",
                rhi, ref, MEM32(rhi + 0x20), present, ARG(2), !!d);
        sub_01596460(); return;
    }
    RhiViewport *v = rhi_viewport_adopt(guest, rhi);
    rhi_viewport_present_guest = guest;
    uint32_t countdown = MEM32(0x01DEB44Cu), old_frame = d->frame;
    if (rhi_mode == 2) {
        RhiPresentRecord want = rhi_viewport_record(v, d);
        uint32_t guest_refs = MEM32(guest + 4), frequencies[16];
        memcpy(frequencies, d->st.stream_freq, sizeof frequencies);
        want.scene_open = 0; want.unbound = 1;
        int should_present = !countdown && !!present;
        if (should_present) rhi_present_compare_begin(&want);
        sub_01596460(); /* one original EndScene/Present/event sequence */
        int observed = !should_present || rhi_present_compare_end();
        RhiPresentRecord have = {0};
        observed &= rhi_viewport_observe_present(d, &have);
        have.width = MEM32(guest + 0x10); have.height = MEM32(guest + 0x14);
        have.frame = old_frame;
        int fields_ok = observed && rhi_present_equal(&want, &have);
        /* SetIndices(NULL) runs before Present. Frequencies stay. */
        int ret_ok = !MEM32(rhi + 0x20) && !rhi_viewport_scene_open() && g_esp == sp + 16 &&
            MEM32(guest + 4) == guest_refs - 1 && !d->st.indices &&
            !memcmp(frequencies, d->st.stream_freq, sizeof frequencies) &&
            d->frame == old_frame + (!countdown && !!present);
        rhi_present_note_missing(observed);
        rhi_present_note_return(ret_ok);
        rhi_present_compare(fields_ok && ret_ok);
        return;
    }
    uint32_t scope = rhi_viewport_scope(&sp);
    MEM32(rhi + 0x20) = 0; rhi_viewport_drop(guest);
    api_set_render_target(d, 0, d->backbuffer->com.guest);
    api_set_depth_surface(d, 0);
    for (unsigned i = 0; i < 16; ++i) {
        api_set_texture(d, i, 0);
        api_set_stream_source(d, i, 0, 0, 0);
    }
    /* Same releases as the original: indices, VS and PS. Declaration and FVF stay. */
    api_set_indices(d, 0); api_set_vertex_shader(d, 0); api_set_pixel_shader(d, 0);
    d->in_scene = void_d3d_scene_open = 0;
    if (countdown) {
        MEM32(0x01DEB44Cu) = countdown - 1;
        if (countdown == 1) {
            uint32_t one = 1; MEM32(0x01DF2394u) = 1;
            void_call_guest(0x00CFD650u, 1, &one, 0);
        }
    } else if (present) {
        RhiPresentRecord record = rhi_viewport_record(v, d);
        d3d_rhi_present();
        void_postfx_present(d->com.guest);
        ut3_adpf_work_end();
        rhi_present_submit(d, &record);
        rhi_buffer_collect(); ++d->frame;
        d3d_gl_frame_pace();
        if (recomp_yield_hook) recomp_yield_hook();
    } else rhi_present_event(RHI_PRESENT_SKIPPED, 1);
    rhi_viewport_sync(rhi, scope + 8, 0);
    rhi_viewport_sync(rhi, scope + 8, 1);
    if (MEM32(0x01D18F60u)) {
        rhi_viewport_sync(rhi, scope + 8, 0);
        uint64_t count = ((uint64_t)MEM32(0x01DBDD54u) << 32 | MEM32(0x01DBDD50u)) + 1;
        MEM32(0x01DBDD50u) = (uint32_t)count; MEM32(0x01DBDD54u) = (uint32_t)(count >> 32);
        uint32_t out = scope + 8;
        void_call_guest(MEM32(0x01729120u), 1, &out, 1);
        MEM32(0x01D18F60u) = 0;
        MEM32(0x01D18F68u) = MEM32(out) - MEM32(0x01D18F64u);
    }
    rhi_viewport_scope_end(scope, sp, 12);
}
void rhi_viewport_tick(void)
{
    /* Game-thread validation/reset policy belong to the permitted bootstrap. */
    uint32_t rhi = g_ecx, reset = MEM32(rhi + 0x24);
    sub_01595D80();
    for (RhiViewport *v = rhi_viewports; v; v = v->next) {
        if (reset && v->rhi == rhi) ++v->generation;
        rhi_viewport_adopt(v->guest, v->rhi);
    }
}
void rhi_viewport_memory(void)
{
    uint32_t sp = g_esp;
    d3d_device *d = rhi_viewport_device(g_ecx);
    if (!d || rhi_mode != 1) {
        sub_015972D0();
        if (d && rhi_mode == 2) rhi_present_compare(g_esp == sp + 4 && g_eax == 1024);
        return;
    }
    /* Same fixed capability as dev_GetAvailableTextureMem, in MiB. */
    rhi_return(sp, 0, 1024);
}
#endif
