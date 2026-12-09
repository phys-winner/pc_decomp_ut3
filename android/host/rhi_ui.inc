/* RH17. ABI authority: generated/ut3/functions_0387.c:E0B360, E0B480.
 * This is a UE RHI producer, not a D3D device caller: by-value texture ref,
 * pointer to a BINKFRAMEPLANE, row count on stack, source byte pitch in EBX.
 * E0B480 uses tightly packed source rows; descriptor+4 is NOT this ABI's pitch.
 * Keep RH13's canonical lock/upload/lifetime and stock YUV shaders unchanged. */
int rhi_token_active(void);
void *rhi_token_lookup(uint32_t guest);
extern void_fn void_dispatch_find(uint32_t va);
static void_fn rhi_ui_original_plane, rhi_ui_original_unlock;
extern void __real_sub_00E0B360(void) __attribute__((weak));
static void rhi_texture_ref(int delta, void_fn original);
extern void sub_0158D570(void);
static _Atomic uint64_t rhi_ui_counts[RHI_UI_COUNTERS];
static _Thread_local struct {
    RhiUIPlaneRecord want;
    uint32_t ref;
    unsigned observed;
    int armed, equal, tick_depth, tick_uploads;
    unsigned records;
} rhi_ui_qa;

void rhi_ui_event(unsigned event, uint64_t amount)
{
    if (event < RHI_UI_COUNTERS && (rhi_trace_enabled ||
        event == RHI_UI_COMPARE || event == RHI_UI_MISMATCH || event == RHI_UI_EXPECTED))
        atomic_fetch_add_explicit(&rhi_ui_counts[event], amount, memory_order_relaxed);
}
void rhi_ui_counters(uint64_t out[RHI_UI_COUNTERS])
{
    for (unsigned i = 0; i < RHI_UI_COUNTERS; ++i)
        out[i] = atomic_load_explicit(&rhi_ui_counts[i], memory_order_relaxed);
}
void rhi_ui_movie_tick(int begin)
{
    if (!rhi_trace_enabled || (rhi_mode != 1 && rhi_mode != 2)) return;
    if (begin) {
        if (!rhi_ui_qa.tick_depth++) rhi_ui_qa.tick_uploads = 0;
    } else if (rhi_ui_qa.tick_depth && !--rhi_ui_qa.tick_depth && rhi_ui_qa.tick_uploads)
        rhi_ui_event(RHI_UI_MOVIE_FRAMES, 1);
}
void rhi_ui_configure(void_fn plane, void_fn unlock)
{
    if (!rhi_ui_original_plane) rhi_ui_original_plane = plane;
    if (!rhi_ui_original_unlock) rhi_ui_original_unlock = unlock;
}
static void rhi_ui_legacy_plane(void)
{
    /* --wrap changes undefined references, including the dispatch table's;
     * __real always wins once the builder hook is integrated. */
    void_fn original = __real_sub_00E0B360 ? __real_sub_00E0B360 : rhi_ui_original_plane;
    if (!original || original == rhi_ui_plane) void_fatal("RH17 missing original E0B360");
    original();
}
static uint64_t rhi_ui_hash(const uint8_t *p, uint32_t pitch, uint32_t row, uint32_t rows)
{
    uint64_t h = UINT64_C(14695981039346656037);
    for (uint32_t y = 0; y < rows; ++y)
        for (uint32_t x = 0; x < row; ++x) h = (h ^ p[(size_t)y * pitch + x]) * UINT64_C(1099511628211);
    return h;
}
static int rhi_ui_describe(uint32_t ref, uint32_t descriptor, uint32_t width,
    uint32_t rows, RhiUIPlaneRecord *out, uint32_t *source)
{
    if (!ref || !void_vm_readable(ref - 12, 16) || MEM32(ref - 8) < 2 ||
        !void_vm_readable(descriptor, 4) || !width || !rows) return 0;
    uint32_t rhi = MEM32(0x01DEB3E8u);
    if (!rhi || !rhi_device(rhi) || !rhi_texture_find(ref)) return 0;
    d3d_texture *t = rhi_texture_resolve(ref);
    /* Foreign/recording contexts and cold missing native identities retain
     * their original route. Never pass a native token to a lifted fallback. */
    if (!t ||
        t->rtype != 3 || t->faces != 1 || !t->levels || !t->fmt ||
        t->fmt->bits != 8 || t->fmt->block_bytes || t->fmt->depth ||
        t->width != width || t->height != rows || t->native || t->cache_active ||
        (t->surfaces && t->surfaces[0] && t->surfaces[0]->locked)) return 0;
    uint32_t src = MEM32(descriptor), pitch = d3d_format_pitch(t->fmt, width);
    uint64_t bytes = (uint64_t)width * rows, dst_bytes = (uint64_t)pitch * rows;
    if (!src || bytes > UINT32_MAX - src || !void_vm_readable(src, (uint32_t)bytes) ||
        pitch < width || dst_bytes > UINT32_MAX) return 0;
    *source = src;
    *out = (RhiUIPlaneRecord){{t, 0, 0, 0, 0, width, rows, pitch}, width, rows, 0x800u | (MEM32(ref) & 2u ? D3DLOCK_DISCARD : 0u), 0};
    return 1;
}
/* Both modes use this exact row copy and record encoder. QA owns scratch
 * bytes only and never locks, uploads or drops a second guest reference. */
static RhiUIPlaneRecord rhi_ui_encode_plane(RhiUIPlaneRecord record,
    const void *source, void *dest, uint32_t pitch)
{
    record.upload.pitch = pitch;
    for (uint32_t y = 0; y < record.rows; ++y)
        memcpy((uint8_t *)dest + (size_t)y * pitch,
            (const uint8_t *)source + (size_t)y * record.row_bytes, record.row_bytes);
    if (rhi_mode == 2) record.hash = rhi_ui_hash(dest, pitch, record.row_bytes, record.rows);
    return record;
}
typedef struct { uint32_t sp, result, refs; } RhiUIResult;
static RhiUIResult rhi_ui_result(uint32_t sp, uint32_t ref, uint32_t refs)
{ return (RhiUIResult){sp + 4, ref, refs - 1}; }
int rhi_ui_upload_observing;
void rhi_ui_observe_upload(const RhiTextureUpload *a, const void *bytes, uint32_t size)
{
    if (!rhi_ui_upload_observing) return;
    const RhiUIPlaneRecord *w = &rhi_ui_qa.want;
    ++rhi_ui_qa.records;
    if (size < sizeof *a) { rhi_ui_qa.equal = 0; return; }
    uint64_t span = (uint64_t)a->pitch * (w->rows - 1) + w->row_bytes;
    int equal = a->t == w->upload.t && !a->face && !a->level && !a->x && !a->y &&
        a->w == w->upload.w && a->h == w->upload.h && a->pitch == w->upload.pitch &&
        size >= sizeof *a && span <= size - sizeof *a;
    if (equal) equal = rhi_ui_hash(bytes, a->pitch, w->row_bytes, w->rows) == w->hash;
    rhi_ui_qa.equal &= equal;
}
void rhi_ui_unlock(void)
{
    int armed = rhi_ui_qa.armed;
    if (armed) {
        ++rhi_ui_qa.observed;
        const RhiUIPlaneRecord *w = &rhi_ui_qa.want;
        /* Validate the observed W12 and subresource before the COM-capable resolver. */
        int equal = ARG(0) == rhi_ui_qa.ref && ARG(1) == 0 && ARG(2) == 0 &&
            rhi_texture_find(ARG(0));
        d3d_texture *t = equal ? rhi_texture_resolve(ARG(0)) : NULL;
        d3d_surface *s = t && t->surfaces ? t->surfaces[0] : NULL;
        equal = equal && t == w->upload.t && s && s->locked && s->lock_whole &&
            s->lock_flags == w->flags && s->width == w->upload.w && s->height == w->upload.h &&
            s->pitch == w->upload.pitch && void_vm_readable(s->lock_mem, s->pitch * s->height);
        if (equal) equal = rhi_ui_hash(GPTR(s->lock_mem), s->pitch, w->row_bytes, w->rows) == w->hash;
        rhi_ui_qa.equal &= equal;
        rhi_ui_upload_observing = 1;
    }
    rhi_ui_original_unlock();
    if (armed) {
        rhi_ui_upload_observing = 0;
        rhi_ui_qa.equal &= rhi_ui_qa.records == 1;
    }
}
void rhi_ui_plane(void)
{
    if (!rhi_mode || rhi_mode == 3) { rhi_ui_legacy_plane(); return; }
    uint32_t sp = g_esp, ref = ARG(0), source;
    RhiUIPlaneRecord record;
    if (!rhi_ui_describe(ref, ARG(1), g_ebx, ARG(2), &record, &source)) {
        rhi_ui_event(RHI_UI_FALLBACK, 1);
        /* A token interface must not enter the lifted plane. ret pops only the
         * return address (functions_0387.c E0B360); leave the caller's refcount. */
        if (rhi_mode == 1 && rhi_token_active() && ref && void_vm_readable(ref - 12, 16) &&
            rhi_token_lookup(MEM32(ref - 4))) {
            /* 0158D570: decrement wrapper+4 and tail-call the deleting destructor at 0.
             * Do not enter the lifted plane (E0B360). */
            uint32_t base = ref - 12;
            uint32_t count = MEM32(base + 4) + 0xFFFFFFFFu;
            MEM32(base + 4) = count;
            if (!count) {
                uint32_t saved = g_ecx;
                g_ecx = base;
                g_esp = sp - 8;
                MEM32(g_esp) = RECOMP_RETADDR;
                MEM32(g_esp + 4) = 1;
                void_fn dtor = void_dispatch_find(MEM32(MEM32(base)));
                if (dtor) dtor();
                g_ecx = saved;
            }
            g_eax = ref;
            g_esp = sp + 4;
            return;
        }
        rhi_ui_legacy_plane();
        return;
    }
    if (rhi_mode == 2) {
        uint8_t *scratch = calloc(record.rows, record.upload.pitch);
        if (!scratch) void_fatal("RH17 comparison allocation failed");
        record = rhi_ui_encode_plane(record, GPTR(source), scratch, record.upload.pitch);
        free(scratch);
        uint32_t count = MEM32(ref - 8), saved_bx = g_ebx, saved_si = g_esi, saved_di = g_edi, saved_bp = g_ebp;
        RhiUIResult result = rhi_ui_result(sp, ref, count);
        rhi_ui_qa.records = 0;
        rhi_ui_qa.want = record; rhi_ui_qa.ref = ref;
        rhi_ui_qa.observed = 0; rhi_ui_qa.equal = 1; rhi_ui_qa.armed = 1;
        rhi_ui_legacy_plane();
        rhi_ui_qa.armed = 0;
        int equal = rhi_ui_qa.equal && rhi_ui_qa.observed == 1 &&
            g_esp == result.sp && g_eax == result.result && MEM32(ref - 8) == result.refs &&
            g_ebx == saved_bx && g_esi == saved_si && g_edi == saved_di && g_ebp == saved_bp;
        rhi_ui_event(RHI_UI_COMPARE, 1);
        if (!equal) rhi_ui_event(RHI_UI_MISMATCH, 1);
    } else {
        uint32_t scratch = sp - 8;
        uint32_t flags = record.flags;
        if (rhi_texture_lock(record.upload.t, 0, 0, scratch, 0, flags))
            void_fatal("RH17 movie plane lock failed");
        uint32_t pitch = MEM32(scratch), dest = MEM32(scratch + 4);
        if (pitch < record.row_bytes) void_fatal("RH17 movie plane pitch mismatch");
        (void)rhi_ui_encode_plane(record, GPTR(source), GPTR(dest), pitch);
        if (rhi_texture_unlock(record.upload.t, 0, 0)) void_fatal("RH17 movie plane unlock failed");
        /* count >= 2 guarantees the caller retains its owner; no destructor. */
        RhiUIResult result = rhi_ui_result(sp, ref, MEM32(ref - 8));
        MEM32(ref - 8) = result.refs; g_eax = result.result; g_esp = result.sp;
    }
    rhi_ui_event(RHI_UI_YUV_UPLOADS, 1);
    if (__builtin_expect(rhi_trace_enabled, 0) && rhi_ui_qa.tick_depth) ++rhi_ui_qa.tick_uploads;
}
