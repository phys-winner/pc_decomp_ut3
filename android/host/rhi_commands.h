/* Host queue ABI. Resources borrow the existing ordered backend lifetime;
 * no guest pointers, COM calls or second authoritative state live here. */
#ifndef UT3_RHI_COMMANDS_H
#define UT3_RHI_COMMANDS_H
#include <stdint.h>
struct d3d_device;
/* RH19 diagnostic preparation. native-only boot is deliberately not enabled. */
typedef struct {
    uint64_t adapters, devices, com_boot, backend_ready, resets, teardowns;
    uint64_t compares, mismatches, expected_legacy;
} RhiBootCounters;
void rhi_boot_install(void);
int rhi_boot_mode(void);
void rhi_boot_counters(RhiBootCounters *out);

/* Texture payload is the single backend allocation, including face/mip views.
 * Compatibility interfaces borrow it until resolve/readback producers migrate. */
struct d3d_texture;
struct d3d_surface;
typedef struct RhiTexture RhiTexture;
typedef struct {
    uint32_t type, width, height, depth, levels, usage, format, pool;
} RhiTextureDescription;
typedef struct {
    struct d3d_texture *t;
    uint32_t face, level, x, y, w, h, pitch;
} RhiTextureUpload;
enum { RHI_TEX_CREATE, RHI_TEX_LOCK, RHI_TEX_DISCARD, RHI_TEX_READONLY,
    RHI_TEX_NOOVERWRITE, RHI_TEX_BYTES, RHI_TEX_CONVERT, RHI_TEX_BIND,
    RHI_TEX_COMPARE, RHI_TEX_MISMATCH, RHI_TEX_LEGACY_DIFFERENCE, RHI_TEX_COUNTERS };
void rhi_texture_configure(int mode);
extern int rhi_texture_trace_uploads;
void rhi_texture_enable_trace(void);
void rhi_texture_device_trace(void);
void rhi_texture_surface_written(struct d3d_surface *, const uint32_t *rect);
void rhi_texture_trace(void);
void rhi_texture_counters(uint64_t out[RHI_TEX_COUNTERS]);
void rhi_texture_event(unsigned event, uint64_t count);
void rhi_texture_check(int equal);
RhiTexture *rhi_texture_find(uint32_t guest);
struct d3d_texture *rhi_texture_resolve(uint32_t guest);
void rhi_texture_ref_set(void **slot, void *texture);
uint32_t rhi_texture_wrapper(struct d3d_texture *, uint32_t table, uint32_t flags);
void rhi_texture_adopt_wrapper(uint32_t ref, int native);
int rhi_texture_delete(uint32_t base, uint32_t dispose);
uint32_t rhi_texture_lock(struct d3d_texture *, uint32_t face, uint32_t level,
    uint32_t out, uint32_t rect, uint32_t flags);
uint32_t rhi_texture_update_surface(struct d3d_surface *, uint32_t rect, struct d3d_surface *, uint32_t point);
uint32_t rhi_texture_update(struct d3d_texture *, struct d3d_texture *);
uint32_t rhi_texture_update_surface_checked(struct d3d_surface *, uint32_t rect, struct d3d_surface *, uint32_t point);
uint32_t rhi_texture_update_checked(struct d3d_texture *, struct d3d_texture *);
uint32_t rhi_texture_unlock(struct d3d_texture *, uint32_t face, uint32_t level);

/* Same layout as the existing ordered targets_t span. These are borrowed host
 * views, protected by the queue's ordered resource destruction, never guest
 * addresses. Texture creation continues to own the shared backing allocation. */
typedef struct {
    struct d3d_surface *color[4], *depth, *backbuffer;
} RhiAttachmentRecord;
typedef struct {
    uint32_t count, flags, color, stencil;
    float z;
    uint32_t native;
} RhiClearRecord;
_Static_assert(sizeof(RhiClearRecord) == 24, "compact clear header");
enum { RHI_TARGET_SWITCH, RHI_TARGET_COLOR_CLEAR, RHI_TARGET_DEPTH_CLEAR,
    RHI_TARGET_STENCIL_CLEAR, RHI_TARGET_RECT_CLEAR, RHI_TARGET_PASS_AVOIDED,
    RHI_TARGET_LOAD_FOLD, RHI_TARGET_FBO_BIND, RHI_TARGET_FBO_SKIP,
    RHI_TARGET_COMPARE, RHI_TARGET_MISMATCH, RHI_TARGET_COUNTERS };
void rhi_target_count(unsigned counter);
void rhi_target_counters(uint64_t out[RHI_TARGET_COUNTERS]);
int rhi_target_mode(void);
void rhi_target_install(void);
void rhi_target_configure(int mode);
void rhi_target_create2d(void), rhi_target_createcube(void), rhi_target_destroy(void);
void rhi_target_addref(void), rhi_target_release(void), rhi_target_refcount(void), rhi_target_clear(void);
void rhi_target_compare_clear(const RhiClearRecord *record);
int rhi_vk_clear_record(struct d3d_device *device, const RhiClearRecord *record, const int32_t *rects);
/* Clear ignores colour/depth/stencil write masks, as D3D9 does. The raster
 * cache must be invalidated after applying those temporary all-write masks. */
static inline int rhi_clear_intersect(int32_t out[4], const int32_t bounds[4], const int32_t *rect)
{
    for (unsigned i = 0; i < 4; ++i)
        out[i] = !rect ? bounds[i] : i < 2 ?
            (rect[i] > bounds[i] ? rect[i] : bounds[i]) :
            (rect[i] < bounds[i] ? rect[i] : bounds[i]);
    return out[0] < out[2] && out[1] < out[3];
}

enum { RHI_DRAW_INDEXED_BIT = 1u, RHI_DRAW_UP_BIT = 2u };
typedef struct {
    uint32_t primitive, primitives;
    uint32_t base_vertex, min_index, start, num_vertices;
    uint32_t flags, state_bytes;
} RhiDrawRecord;
_Static_assert(sizeof(RhiDrawRecord) == 32, "compact draw header");
/* Inline queue-owned UP bytes follow this aligned extension. No guest address
 * survives publication. The GPU uploader consumes them before queue retirement. */
typedef struct {
    RhiDrawRecord draw;
    uint32_t stride, vertex_bytes, index_bytes, index32;
} RhiUPRecord;
_Static_assert(sizeof(RhiUPRecord) == 48, "aligned UP header");
typedef struct { uint32_t elements, vertex_bytes, index_bytes, index_offset, bytes, first_vertex; } RhiUPSpan;
/* Intercept the legacy API before its unchecked postfx probe. */
int rhi_up_legacy_dispatch(uint32_t device, unsigned slot, const uint32_t *args, uint32_t *result);
#define void_postfx_draw rhi_up_legacy_dispatch
static inline int rhi_up_fetch_valid(uint32_t stride, uint32_t bytes, uint32_t offset,
    uint32_t size, uint32_t last)
{
    return stride && size && (uint64_t)offset + size <= stride &&
        (uint64_t)last * stride + offset + size <= bytes;
}

int rhi_up_submit(struct d3d_device *device, const RhiDrawRecord *draw,
    uint32_t vertices, uint32_t stride, uint32_t indices, int index32);
int rhi_vk_draw_up_record(struct d3d_device *device, const RhiUPRecord *record, uint32_t record_bytes);
void rhi_up_compare_begin(const RhiDrawRecord *draw, uint32_t vertices,
    uint32_t stride, uint32_t indices, int index32);
void rhi_up_compare_observe(uint32_t primitive, uint32_t primitives, uint32_t min_index,
    int indexed, const void *vertices, uint32_t stride, const void *indices, int index32, uint32_t vertex_bytes, uint32_t index_bytes);
void rhi_up_compare_end(int reset_matches);
void rhi_up_event(unsigned event, uint64_t amount);
enum { RHI_UP_CALLS, RHI_UP_BYTES, RHI_UP_COPIES, RHI_UP_STALLS, RHI_UP_COMPAT,
       RHI_UP_COMPARES, RHI_UP_MISMATCHES, RHI_UP_COUNTERS };
/* RH18: scene plans use native attachment/declaration/texture and owned geometry.
 * Order: original composite, optional FXAA, optional EASU then RCAS. */
typedef struct {
    uint32_t width, height, input_w, input_h, choices, count;
    uint32_t pass[4], srgb_read, srgb_write;
    struct d3d_texture *source; struct d3d_surface *target;
} RhiPostfxPlan;
enum { RHI_POSTFX_SCENE, RHI_POSTFX_PASSES, RHI_POSTFX_COMPARE,
    RHI_POSTFX_MISMATCH, RHI_POSTFX_EXPECTED, RHI_POSTFX_COUNTERS };
/* Kernel numbers of the plan: 0 EASU, 1 RCAS, 2 FXAA, 3 the original scene draw, 4 SGSR1. */
#define RHI_POSTFX_SHADERS 5
int rhi_postfx_draw_record(struct d3d_device *, const RhiUPRecord *, uint32_t, unsigned);
unsigned rhi_postfx_choices(void);
void rhi_postfx_present(uint32_t), rhi_postfx_reset(uint32_t);
void rhi_postfx_event(unsigned, uint64_t);
void rhi_postfx_configure(int);
void rhi_postfx_legacy_scene(uint32_t, uint32_t, uint32_t, uint32_t);
void rhi_postfx_counters(uint64_t out[RHI_POSTFX_COUNTERS]);
extern int rhi_postfx_lifecycle_active, rhi_postfx_compare_enabled, rhi_postfx_native_active, rhi_postfx_frame_pending;
void rhi_postfx_legacy_begin(uint32_t, unsigned, const uint32_t *, unsigned, int);
void rhi_postfx_legacy_resources(const uint32_t *,const uint32_t *,const uint32_t *);
void rhi_postfx_observe_enqueue(struct d3d_device *,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,int,const void *,const void *);
void rhi_postfx_legacy_end(int);
void rhi_postfx_validate_enqueued(struct d3d_device *);
/* Followed by changed state spans. Stream
 * frequencies in those spans retain INDEXEDDATA/INSTANCEDATA semantics exactly.
 * UE counters are updated synchronously before encoding, including zero draws;
 * primitive/primitives retain their contribution without guest stat pointers. */

struct d3d_device;
static inline uint32_t rhi_draw_vertex_count(const RhiDrawRecord *draw)
{
    if (!draw->primitives) return 0;
    switch (draw->primitive) {
    case 1: return draw->primitives;
    case 2: return draw->primitives * 2u;
    case 3: return draw->primitives + 1u;
    case 4: return draw->primitives * 3u;
    case 5: case 6: return draw->primitives + 2u;
    default: return 0;
    }
}
static inline int rhi_up_decode(const RhiUPRecord *up, uint32_t available,
    const uint8_t **vertices, const void **indices)
{
    if (available < sizeof(*up)) return 0;
    uint64_t vb = up->vertex_bytes, ib = up->index_bytes;
    uint64_t n = up->draw.primitives;
    switch (up->draw.primitive) {
    case 1: break;
    case 2: n *= 2; break;
    case 3: n += n != 0; break;
    case 4: n *= 3; break;
    case 5: case 6: n += n ? 2 : 0; break;
    default: return 0;
    }
    if (n > UINT32_MAX || up->draw.start || up->draw.base_vertex || up->draw.state_bytes) return 0;
    uint64_t index_offset = (vb + 15u) & ~UINT64_C(15);
    if (!n || !up->stride || up->index32 > 1 || !vb || up->draw.min_index ||
        (uint64_t)up->draw.num_vertices * up->stride != vb ||
        (!(up->draw.flags & RHI_DRAW_INDEXED_BIT) ? ib || n != up->draw.num_vertices :
         ib != n * (up->index32 ? 4u : 2u)) ||
        sizeof(*up) + index_offset + ib != available) return 0;
    *vertices = (const uint8_t *)(up + 1);
    *indices = ib ? *vertices + index_offset : NULL;
    return 1;
}

typedef struct {
    uint32_t primitive, start_vertex, vertex_count, prim_count, base_vertex, start_index, min_index;
    int indexed;
} RhiDrawBackendArgs;
static inline uint32_t rhi_draw_instance_last(uint32_t instances, uint32_t frequency)
{
    uint32_t divisor = frequency & 0x3FFFFFFFu;
    return (instances - 1u) / (divisor ? divisor : 1u);
}
static inline RhiDrawBackendArgs rhi_draw_backend_args(const RhiDrawRecord *a)
{
    int indexed = !!(a->flags & RHI_DRAW_INDEXED_BIT);
    return (RhiDrawBackendArgs){a->primitive, indexed ? 0 : a->start, rhi_draw_vertex_count(a),
        a->primitives, a->base_vertex, indexed ? a->start : 0, a->min_index, indexed};
}
/* Borrowed render-consumer view. Arrays alias the one ordered resource/state
 * store; constructing this view does not copy bindings or acquire references. */
typedef struct {
    struct d3d_device *shared;
    const uint32_t *raster, *viewport, *scissor;
    const float *depth_range;
    void *const *streams;
    const uint32_t *offsets, *strides, *frequencies;
    struct d3d_buffer *indices;
    struct d3d_decl *declaration;
    struct d3d_shader *vertex_shader, *pixel_shader;
    struct d3d_surface *depth;
} RhiGlesResources;
/* Consumer-only invalidation, including legacy spans and target changes. */
void rhi_gles_state_changed(uint32_t offset, uint32_t bytes);
void rhi_draw_submit(struct d3d_device *device, const RhiDrawRecord *draw);
void rhi_draw_compare_begin(struct d3d_device *device, const RhiDrawRecord *draw, void *indices);
void rhi_draw_compare_end(struct d3d_device *device);
void rhi_draw_compare_vertices(uint32_t num_vertices);
int rhi_vk_draw_record(struct d3d_device *device, const RhiDrawRecord *draw);
/* RH15: queue-owned subresource copies. Identity is diagnostic; backend views
 * borrow canonical storage under ordered destruction, never guest memory. */
enum { RHI_COPY_FREE, RHI_COPY_BLIT, RHI_COPY_SHADER, RHI_COPY_READ };
typedef struct {
    struct d3d_surface *src, *dst;
    uint64_t source, destination;
    uint32_t sr[4], dr[4], source_format, destination_format;
    uint32_t source_face, source_level, destination_face, destination_level;
    uint32_t path, filter;
} RhiCopyRecord;
enum { RHI_COPY_COPIES, RHI_COPY_ALIASES, RHI_COPY_BLITS, RHI_COPY_SHADERS,
    RHI_COPY_READ_BYTES, RHI_COPY_WAITS, RHI_COPY_COMPARE, RHI_COPY_MISMATCH,
    RHI_COPY_FALLBACK, RHI_COPY_COUNTERS };
#define RHI_COPY_M15 1
extern int rhi_copy_draw_enabled;
void rhi_copy_to(void), rhi_copy_read(void);
int rhi_copy_submit_draw(const RhiCopyRecord *,const RhiDrawRecord *,uint32_t,uint32_t,uint32_t,int);
int rhi_vk_copy_keep_draw(struct d3d_device *);
void rhi_copy_read_compare_begin(struct d3d_surface *,const uint32_t rect[4]);
void rhi_copy_read_observe(struct d3d_surface *,uint32_t mem,uint32_t pitch);
void rhi_copy_read_compare_end(uint32_t array,int abi);
void rhi_copy_event(unsigned event, uint64_t amount);
void rhi_copy_counters(uint64_t out[RHI_COPY_COUNTERS]);
void rhi_copy_trace(void);
int rhi_copy_equal(const RhiCopyRecord *, const RhiCopyRecord *);
int rhi_copy_submit(const RhiCopyRecord *);
int rhi_vk_copy_record(const RhiCopyRecord *);
int rhi_copy_read_rows(struct d3d_surface *, const uint32_t rect[4],
    void *out, uint32_t pitch, uint32_t format);
/* RH16: producer-owned viewport identity; queue records borrow only ordered
 * payloads, never the viewport side table or a guest stack argument. */
typedef struct {
    uint64_t viewport, generation;
    struct d3d_surface *backbuffer, *auto_depth;
    uint32_t width, height, backing_width, backing_height, interval, frames_ahead, frame, discard_depth, discard_color;
    uint32_t scene_open, unbound;
} RhiPresentRecord;
enum { RHI_PRESENT_PRESENTS, RHI_PRESENT_SKIPPED, RHI_PRESENT_WAITS,
    RHI_PRESENT_AHEAD, RHI_PRESENT_COMPARE, RHI_PRESENT_MISMATCH, RHI_PRESENT_COUNTERS };
void rhi_viewport_install(int mode);
void rhi_viewport_create(void), rhi_viewport_resize(void), rhi_viewport_destroy(void);
void rhi_viewport_begin(void), rhi_viewport_end(void), rhi_viewport_backbuffer(void);
void rhi_viewport_tick(void), rhi_viewport_memory(void);
int rhi_viewport_scene_open(void);
uint32_t rhi_present_window_serial(void);
int rhi_viewport_observe_present(struct d3d_device *, RhiPresentRecord *);
void rhi_present_submit(struct d3d_device *, const RhiPresentRecord *);
int rhi_viewport_describe_present(struct d3d_device *, RhiPresentRecord *);
void rhi_present_event(unsigned event, uint64_t amount);
void rhi_present_compare(int match);
void rhi_present_compare_begin(const RhiPresentRecord *);
int rhi_present_compare_end(void);
void rhi_present_trace(void);
int rhi_present_equal(const RhiPresentRecord *, const RhiPresentRecord *);
int rhi_vk_present_record(const RhiPresentRecord *);
int rhi_copy_validate_up(struct d3d_device *, const RhiCopyRecord *, const RhiDrawRecord *, uint32_t data, uint32_t stride,
    uint32_t indices, int index32);
/* RH17: pure movie-plane candidate; upload uses the canonical RH13 record.
 * Rows are byte rows (Bink L8/A8), independent of the destination lock pitch. */
typedef struct {
    RhiTextureUpload upload;
    uint32_t row_bytes, rows, flags;
    uint64_t hash;
} RhiUIPlaneRecord;
enum { RHI_UI_DIRECT, RHI_UI_FALLBACK, RHI_UI_SKIPPED, RHI_UI_MOVIE_FRAMES,
    RHI_UI_YUV_UPLOADS, RHI_UI_COMPARE, RHI_UI_MISMATCH, RHI_UI_EXPECTED,
    RHI_UI_COUNTERS };
void rhi_ui_install(int mode);
void rhi_ui_enable_trace(void);
void rhi_ui_configure(void (*plane)(void), void (*unlock)(void));
void rhi_ui_plane(void), rhi_ui_unlock(void);
void rhi_ui_event(unsigned event, uint64_t amount);
void rhi_ui_counters(uint64_t out[RHI_UI_COUNTERS]);
void rhi_ui_movie_tick(int begin);
void rhi_ui_observe_upload(const RhiTextureUpload *, const void *, uint32_t);
extern int rhi_ui_upload_observing;

/* Resource TU only: capture the ring-owned bytes immediately before publish.
 * The scope is armed solely around one mode-2 lifted unlock; no GPU replay. */
#ifdef RHI_UI_UPLOAD_OBSERVER
static _Thread_local void *rhi_ui_pending_upload;
static _Thread_local uint32_t rhi_ui_pending_bytes;
static inline void *rhi_ui_record_begin(d3d_rt_fn fn, uint32_t size)
{
    void *p = d3d_rt_begin(fn, size);
    if (__builtin_expect(rhi_ui_upload_observing, 0)) {
        rhi_ui_pending_upload = p; rhi_ui_pending_bytes = size;
    }
    return p;
}
static inline void rhi_ui_record_commit(void)
{
    if (__builtin_expect(rhi_ui_upload_observing, 0) && rhi_ui_pending_upload) {
        const RhiTextureUpload *a = rhi_ui_pending_upload;
        rhi_ui_observe_upload(a, a + 1, rhi_ui_pending_bytes);
        rhi_ui_pending_upload = 0;
    }
    d3d_rt_commit();
}
#define d3d_rt_begin(fn, size) rhi_ui_record_begin(fn, size)
#define d3d_rt_commit() rhi_ui_record_commit()
#endif
#endif
