#ifdef UT3_GLES_ONLY_FIXTURE
#define d3d_vk_active 0
#else
extern int d3d_vk_active;
#endif
#include "rhi_commands.h"
/* Borrowed consumer view of the ordered backing store. No COM dispatch,
 * binding copy, resource lookup or reference operation is needed to form it. */
typedef struct {
    const d3d_state *state;
    RhiConstants *constants;
    d3d_surface *const *colors;
    d3d_surface *depth;
} RhiVkResources;
static inline RhiVkResources rhi_vk_resources(d3d_device *d)
{ return (RhiVkResources){&d->st, d->constants, d->rt, d->ds}; }
static inline const RhiVkResources *rhi_vk_bound_resources(d3d_device *d)
{
    /* Addresses remain valid across ordered binding patches. Refresh the one
     * value binding (logical depth) and re-associate on device/constants reuse. */
    static RhiVkResources view;
    if (view.state != &d->st || view.constants != d->constants) view = rhi_vk_resources(d);
    view.depth = d->ds;
    return &view;
}
/* Mode 2 consumer hooks: arm after decoding the compact QA shadow; finish
 * after the single original draw (also for zero/missing submissions). */
void rhi_vk_compare_record(d3d_device *candidate, const RhiDrawRecord *draw);
void rhi_vk_compare_finish(void);
int d3d_vk_try(void);
/* The launcher's renderer failure policy (rhi_vulkan.c over launcher/native/replacements/renderer_failure.h, owner's
 * decision of 24 November 2026): the selected renderer that cannot start, or loses its GPU device, stops the game; no
 * other renderer or driver takes over. ut3_renderer_failed records it for the launcher, hands it to GameActivity (which
 * opens the launcher) and ends the process; ut3_renderer_presented marks each presented frame (the first starts the
 * launcher's failure window); ut3_renderer_qa_start reads the QA switch debug.ut3.renderer_fail. Weak: the shell and
 * fixture builds have no launcher. */
void ut3_renderer_failed(const char *reason, int device_lost) __attribute__((weak, noreturn));
void ut3_renderer_presented(void) __attribute__((weak));
void ut3_renderer_qa_start(void) __attribute__((weak));
void d3d_vk_shutdown(void);
void d3d_vk_interval(int vsync);
void d3d_vk_present(d3d_device *);
void d3d_vk_surface_create(d3d_surface *);
void d3d_vk_surface_free(d3d_surface *);
void d3d_vk_texture_create(d3d_texture *);
void d3d_vk_texture_free(d3d_texture *);
void d3d_vk_upload_native(d3d_texture *, uint32_t face, uint32_t level, uint32_t w, uint32_t h,
                          const void *data, uint32_t size);
void d3d_vk_upload_texture(d3d_texture *, uint32_t face, uint32_t level, uint32_t x, uint32_t y,
                           uint32_t w, uint32_t h, const uint8_t *data, uint32_t pitch);
void d3d_vk_upload_surface(d3d_surface *, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                           const uint8_t *data, uint32_t pitch);
void d3d_vk_mips(d3d_texture *);
int d3d_vk_native_texture(const d3d_native_format *);
int d3d_vk_original_texture(const d3d_format *);
void d3d_vk_buffer_create(d3d_buffer *);
void d3d_vk_buffer_free(d3d_buffer *);
void d3d_vk_buffer_upload(d3d_buffer *, uint32_t offset, uint32_t bytes, const void *src);
static inline int d3d_vk_stream_buffer(const d3d_buffer *buffer)
{
    return (buffer->usage & D3DUSAGE_DYNAMIC) || buffer->dirty_pages;
}
int d3d_vk_draw(d3d_device *, uint32_t primitive, uint32_t start_vertex, uint32_t count, int indexed,
                 int32_t base_vertex, uint32_t start_index, const void *up, uint32_t up_stride,
                 uint32_t up_bytes, const void *up_indices, int up_index32);
void d3d_vk_forget_shader(d3d_shader *);
void d3d_vk_clear(d3d_device *, uint32_t rect_count, const int32_t *rects, uint32_t flags,
                  uint32_t color, float z, uint32_t stencil);
void d3d_vk_blit(d3d_surface *, const uint32_t *, d3d_surface *, const uint32_t *, uint32_t filter);
void d3d_vk_fill(d3d_surface *, const uint32_t *, uint32_t color);
int d3d_vk_read(d3d_surface *, const uint32_t *, float *);
int d3d_vk_query_issue(d3d_query *, uint32_t flags);
int d3d_vk_query_ready(d3d_query *, uint32_t *samples);
void d3d_vk_query_flush(void);
void d3d_vk_query_free(d3d_query *);
int draw_vertex_bounds(d3d_buffer *, const void *up_indices, int up_index32, uint32_t start,
    uint32_t count, int indexed, uint32_t base, uint32_t start_index, uint32_t *first, uint32_t *last);
int draw_stream_range(uint32_t buffer_size, uint32_t stream_offset, uint32_t stride,
    uint32_t attr_end, uint32_t first, uint32_t last, uint32_t *out_lo, uint32_t *out_bytes);
int draw_rebase(uint32_t base, uint32_t first, int indexed, int32_t *out_base);
void buffer_flush_vertices(d3d_buffer *, uint64_t offset, uint32_t stride,
    uint32_t bytes, uint32_t first, uint32_t last, int bounded);
void d3d_buffer_flush_range(d3d_buffer *, uint32_t lo, uint32_t hi);
uint8_t *d3d_shader_synthetic_ctab(const uint8_t *, uint32_t size, int pixel, uint32_t *out_size);
