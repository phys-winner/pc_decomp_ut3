/* Run the actual d3d9_gl compare consumers and compact shadow decoder with
 * the production Vulkan kernel. Only the unused GLES boundary is mocked. */
#include <stdatomic.h>
static d3d_device *hook_device;
#define RDEV hook_device
int d3d_vk_active = 1;
typedef struct { d3d_surface *rt[4], *ds, *backbuffer; } targets_t;
#define TARGETS_AT ((uint32_t)((sizeof(d3d_state) + 63u) & ~63u))
#define CONSTANTS_LO ((uint32_t)offsetof(d3d_state, vs_f))
#define CONSTANTS_HI ((uint32_t)offsetof(d3d_state, viewport))
void rhi_gles_state_changed(uint32_t off, uint32_t len) { (void)off; (void)len; abort(); }
/* DECODE */
static const uint8_t *d3d_rt_decode_draw_state(d3d_device *d, const void *args)
{ return decode_draw_state(d, args, 1); }
typedef struct { const void *vertices, *indices; uint32_t stride, bytes; int index32; } RhiGlesUP;
static RhiDrawRecord rhi_gles_compare_record;
static RhiGlesResources rhi_gles_compare_resources;
static uint64_t rhi_gles_compare_raster;
static int rhi_gles_compare_pending;
static RhiGlesResources rhi_gles_resources(d3d_device *d) { (void)d; abort(); }
static uint64_t rhi_gles_capture_state(const RhiGlesResources *v) { (void)v; abort(); }
static void rhi_gles_route_count(int direct) { (void)direct; abort(); }
static void rhi_gles_compare_skip(int reason) { (void)reason; abort(); }
#define RHI_GLES_SKIP_EMPTY 1
static int rhi_gles_draw_kernel(const RhiDrawRecord *a, const RhiGlesResources *v,
    const RhiGlesUP *up, uint32_t count) { (void)a; (void)v; (void)up; (void)count; abort(); }
static uint32_t up_draw_vertex_bytes(uint32_t count, int indexed, const void *indices, int index32, uint32_t stride)
{ (void)count; (void)indexed; (void)indices; (void)index32; (void)stride; abort(); }
/* GL_DRAW */
/* COMPARE_CANDIDATE */
/* COMPARE_DRAW */

static void test_mode2_hooks(d3d_device *d, const RhiDrawRecord *draw)
{
    hook_device = d;
    struct { RhiDrawRecord draw; uint16_t span[2]; uint32_t value, end; } candidate = {*draw, {0}, 0, 0};
    compare_draw_args original = {0};
    RhiDrawBackendArgs v = rhi_draw_backend_args(draw);
    original.draw = (draw_args){v.primitive, v.start_vertex, v.vertex_count, v.prim_count,
        v.base_vertex, v.start_index, v.min_index, v.indexed, 0, 0, 0, 0, 0};
    original.num_vertices = draw->num_vertices;
    for (unsigned fault = 0; fault < 2; ++fault) {
        reset();
        candidate.span[0] = (uint16_t)(offsetof(d3d_state, rs[22]) / 4);
        candidate.span[1] = 1;
        candidate.value = fault ? 3 : d->st.rs[22];
        unsigned before = mismatches, vk_before = (unsigned)vk_direct_mismatches;
        run_compare_candidate(&candidate);
        assert(vk_direct_qa.pending && !draws);
        assert(vk_direct_qa.resources.state->rs[22] == candidate.value);
        run_draw_compare(&original);
        assert(!vk_direct_qa.pending && draws == 1 && query_draws == 1);
        assert(vk_direct_mismatches == vk_before + fault);
        assert(mismatches == before + 2 * fault); /* Canonical hash and Vulkan plan. */
    }
    /* A lost original must finish and count the pending Vulkan comparison. */
    reset(); unsigned before = (unsigned)vk_direct_mismatches;
    run_compare_candidate(&candidate);
    run_compare_finish(NULL);
    assert(!vk_direct_qa.pending && !draws && vk_direct_mismatches == before + 1);
    run_compare_finish(NULL); assert(vk_direct_mismatches == before + 1);
    /* A zero original still drains QA without issuing GPU work or mismatching. */
    reset(); candidate.draw.primitives = 0; candidate.value = d->st.rs[22];
    original.draw.prim_count = original.draw.vertex_count = 0;
    before = mismatches;
    run_compare_candidate(&candidate); run_draw_compare(&original);
    assert(!vk_direct_qa.pending && !draws && mismatches == before);
    puts("PASS mode-2 d3d9_gl hooks: decoded Vulkan plan mismatch, missing original, zero draw");
}
