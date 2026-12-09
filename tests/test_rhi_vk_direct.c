#include "rhi_constants.inc"
#include "rhi_commands.h"
#include <vulkan/vulkan.h>
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define H(type, n) ((type)(uintptr_t)(n))
enum { MOJOSHADER_UNIFORM_FLOAT, MOJOSHADER_UNIFORM_INT, MOJOSHADER_UNIFORM_BOOL };
int rhi_trace_enabled;
static unsigned compares, mismatches;
void rhi_draw_count(uint32_t bytes, int compare, int mismatch)
{ assert(!bytes); compares += compare; mismatches += !!mismatch; }
void rhi_constants_count_upload(uint64_t bytes) { (void)bytes; }
static void void_log(const char *text, ...) { (void)text; }
static void void_fatal(const char *text, ...) { (void)text; abort(); }
typedef struct { VkBuffer handle; } vk_buffer;
typedef struct {
    VkImageView view, srgb;
    VkFormat format, srgb_format;
    VkImageLayout layout;
    VkExtent3D extent;
    VkSampleCountFlagBits samples;
    VkImageAspectFlags aspect;
    uint32_t levels;
} vk_image;
typedef struct { vk_image *image; unsigned level, layer, srgb; } vk_attachment;
typedef struct { vk_attachment color[4], depth; uint32_t width, height; } vk_targets;
typedef struct d3d_surface { vk_image *vk; uint32_t width, height; } d3d_surface;
typedef struct d3d_texture { vk_image *vk; int mips_dirty, rt_native; } d3d_texture;
typedef struct d3d_buffer {
    uint32_t size, format, usage, dirty_pages;
    void *rt_shadow;
    vk_buffer *vk;
    uint32_t rt_locks, bounds_count, bounds_start, bounds_format, bounds_lo, bounds_hi;
} d3d_buffer;
typedef struct { uint16_t stream, offset; uint8_t type, method, usage, usage_index; } d3d_vertex_element;
typedef struct d3d_decl { int count; d3d_vertex_element elements[16]; } d3d_decl;
typedef struct d3d_shader { int pixel; } d3d_shader;
/* STATE */
typedef struct d3d_device {
    d3d_state st;
    RhiConstants *constants;
    d3d_surface *rt[4], *ds, *backbuffer;
    int fbo_dirty;
} d3d_device;
/* VIEW */
/* PROGRAM */
/* KEY */
/* PIPELINE_TYPES */
#define BUF_RT(b) (b)
#define TEX_RT(t) (t)
#define GPTR(p) (p)
static struct {
    VkDevice device;
    VkPhysicalDeviceProperties props;
    VkPhysicalDeviceFeatures features;
    int gpu_profile, negative_viewport_amd;
    struct { uint64_t streamed_bytes, query_pass_breaks; } work;
} vk;
static struct { uint64_t serial; VkCommandBuffer commands; } frame = {1, H(VkCommandBuffer, 1)};
#define vk_current() (&frame)
static uint8_t arena[1 << 20];
static size_t used;
static unsigned allocations, descriptor_id, draws, query_draws, passes, pass_ends, descriptor_binds;
static vk_program program;
static d3d_shader vk_screen_vertex;
static vk_image *dummy_texture[3];
static VkPipeline vk_bound_pipeline;
static VkPipelineCache vk_pipeline_cache;
static int vk_pipeline_cache_dirty;
static uint64_t vk_pipeline_serial, vk_draws, vk_failed_draws;
static uint64_t vk_pipeline_failures, vk_invalid_stream_draws;
/* DYNAMIC_TYPE */
static vk_buffer vk_default_vertex = {H(VkBuffer, 99)};
static vk_targets vk_bound_targets;
static VkRenderPass vk_bound_pass;
static int vk_pass_open;
static unsigned vk_pass_draws;
static void *vk_logical_query;
static int split_queries;
enum { VK_BREAK_QUERY, VK_BREAK_UPLOAD_TRANSITION };
static unsigned break_reasons[2];
static void vk_begin(void) {}
static void *vk_stage(size_t bytes, size_t alignment, VkBuffer *buffer, VkDeviceSize *offset)
{
    used = (used + alignment - 1) & ~(alignment - 1);
    assert(used + bytes <= sizeof arena);
    *buffer = H(VkBuffer, 100); *offset = used;
    void *result = arena + used; used += bytes; ++allocations; return result;
}
static int vk_attachment_same(vk_attachment, vk_attachment);
static int vk_format_features(VkFormat format, VkFormatFeatureFlags flags)
{ (void)format; (void)flags; return 1; }
static VkImageView vk_attachment_view(vk_attachment a)
{ return a.srgb ? a.image->srgb : a.image->view; }
static const void *vk_staged_bytes(VkBuffer b, VkDeviceSize offset, size_t bytes)
{ return b == H(VkBuffer, 100) && offset <= used && bytes <= used - offset ? arena + offset : NULL; }
/* DIRECT */
static RhiVkPlan emitted;
static void vk_end_pass_reason(unsigned reason)
{
    if (vk_bound_pass && vk_pass_open) { ++pass_ends; ++break_reasons[reason]; }
    vk_bound_pass = VK_NULL_HANDLE; vk_pass_open = 0;
}
/* ATTACHMENT_EQUAL */
static VkRenderPass vk_begin_pass(const vk_targets *targets)
{
    for (unsigned i = 0; i < 5; ++i) {
        vk_image *image = i == 4 ? targets->depth.image : targets->color[i].image;
        if (image && image->samples != VK_SAMPLE_COUNT_1_BIT) return VK_NULL_HANDLE;
    }
    if (vk_bound_pass && (targets->depth.image != vk_bound_targets.depth.image ||
        targets->color[0].image != vk_bound_targets.color[0].image)) vk_end_pass_reason(0);
    if (!vk_bound_pass) { ++passes; vk_bound_pass = H(VkRenderPass, 17); vk_pass_draws = 0; }
    vk_bound_targets = *targets; vk_pass_open = 1; return vk_bound_pass;
}
static VkRenderPass vk_shadow_pass(const vk_targets *targets)
{
    for (unsigned i = 0; i < 5; ++i) {
        vk_image *image = i == 4 ? targets->depth.image : targets->color[i].image;
        if (image && image->samples != VK_SAMPLE_COUNT_1_BIT) return VK_NULL_HANDLE;
    }
    return H(VkRenderPass, 17);
}
static vk_attachment vk_surface(d3d_surface *s) { return (vk_attachment){.image = s ? s->vk : NULL}; }
static int vk_retain_depth(void) { return 1; }
static void vk_prepare_query_space(void) {}
static int vk_queries_off(void) { return 0; }
static int vk_query_pass(void) { return split_queries; }
static void vk_query_before_draw(void) { ++query_draws; }
static void vk_set_dynamic(VkCommandBuffer, const d3d_state *, VkRect2D, float);
static void d3d_generate_mips(d3d_texture *t) { t->mips_dirty = 0; }
static void vk_transition(vk_image *image, VkImageLayout layout)
{
    if (image->layout != layout) vk_end_pass_reason(VK_BREAK_UPLOAD_TRANSITION);
    image->layout = layout;
}
static VkSampler vk_get_sampler(const uint32_t *s, const d3d_texture *t, const vk_image *i)
{ (void)t; (void)i; return H(VkSampler, 50 + s[1]); }
static void vk_allocate_descriptors(unsigned count, const VkDescriptorSetLayout *layouts, VkDescriptorSet *sets, ...)
{ (void)layouts;
  for (unsigned i = 0; i < count; ++i) sets[i] = H(VkDescriptorSet, ++descriptor_id); }
VKAPI_ATTR void VKAPI_CALL vkUpdateDescriptorSets(VkDevice d, uint32_t count, const VkWriteDescriptorSet *writes,
    uint32_t copies, const VkCopyDescriptorSet *copy)
{ (void)d; (void)count; (void)writes; (void)copies; (void)copy; }
static vk_program *vk_program_link(d3d_shader *vs, d3d_shader *ps, const d3d_decl *decl)
{ assert(vs && ps && decl); program.vs = vs; program.ps = ps; return &program; }
enum { VOID_PERF_PROGRAM_LINK };
static unsigned pipeline_attempts, pipeline_fail_once;
static unsigned pipeline_key_compares;
static int vk_key_memcmp(const void *a, const void *b, size_t n)
{ ++pipeline_key_compares; return memcmp(a, b, n); }
static uint64_t void_perf_now_ns(void)
{ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec; }
static void void_perf_add(unsigned kind, uint64_t ns, int value) { (void)kind; (void)ns; (void)value; }
VKAPI_ATTR VkResult VKAPI_CALL vkCreateGraphicsPipelines(VkDevice device, VkPipelineCache cache,
    uint32_t count, const VkGraphicsPipelineCreateInfo *infos, const VkAllocationCallbacks *allocator, VkPipeline *pipelines)
{ (void)device; (void)cache; (void)infos; (void)allocator; assert(count == 1); ++pipeline_attempts;
  if (pipeline_fail_once) { pipeline_fail_once = 0; return VK_ERROR_OUT_OF_DEVICE_MEMORY; }
  *pipelines = H(VkPipeline, 42); return VK_SUCCESS; }
VKAPI_ATTR void VKAPI_CALL vkDestroyPipeline(VkDevice d, VkPipeline p, const VkAllocationCallbacks *a)
{ (void)d; (void)p; (void)a; }
static VkCompareOp vk_compare(uint32_t f);
static VkStencilOp vk_stencil(uint32_t f);
static VkBlendOp vk_blend_op(uint32_t f);
static VkBlendFactor vk_blend_factor(uint32_t f, int alpha);
/* PIPELINE_CACHE */
static VkPipeline vk_pipeline_for(vk_program *p, const vk_pipeline_key *key)
{ emitted.key = *key; return vk_pipeline_for_cache(p, key); }
static __attribute__((noinline)) VkPipeline old_pipeline_lookup(vk_program *p, const vk_pipeline_key *key)
{
    for (vk_pipeline *at = p->pipelines; at; at = at->next)
        if (!memcmp(&at->key, key, sizeof *key)) return at->handle;
    abort();
}
static int d3d_vk_stream_buffer(const d3d_buffer *b) { return b->dirty_pages || b->usage; }
static void d3d_buffer_flush_range(d3d_buffer *b, uint32_t lo, uint32_t hi)
{ assert(lo <= hi && hi <= b->size); }
static void buffer_flush_vertices(d3d_buffer *b, uint64_t offset, uint32_t stride,
    uint32_t bytes, uint32_t first, uint32_t last, int bounded)
{ (void)first; (void)bounded; assert(offset + (uint64_t)last * stride + bytes <= b->size); }
/* BOUNDS */
VKAPI_ATTR void VKAPI_CALL vkCmdSetViewport(VkCommandBuffer c, uint32_t first, uint32_t count, const VkViewport *v)
{ (void)c; assert(first == 0 && count == 1); emitted.dynamic.viewport = *v; }
VKAPI_ATTR void VKAPI_CALL vkCmdSetScissor(VkCommandBuffer c, uint32_t first, uint32_t count, const VkRect2D *r)
{ (void)c; assert(first == 0 && count == 1); emitted.dynamic.scissor = *r; }
VKAPI_ATTR void VKAPI_CALL vkCmdSetDepthBias(VkCommandBuffer c, float bias, float clamp, float slope)
{ (void)c; assert(clamp == 0); emitted.dynamic.bias = bias; emitted.dynamic.slope = slope; }
VKAPI_ATTR void VKAPI_CALL vkCmdSetBlendConstants(VkCommandBuffer c, const float blend[4])
{ (void)c; (void)blend; }
VKAPI_ATTR void VKAPI_CALL vkCmdSetStencilCompareMask(VkCommandBuffer c, VkStencilFaceFlags f, uint32_t value)
{ (void)c; (void)f; emitted.dynamic.compare = value; }
VKAPI_ATTR void VKAPI_CALL vkCmdSetStencilWriteMask(VkCommandBuffer c, VkStencilFaceFlags f, uint32_t value)
{ (void)c; (void)f; emitted.dynamic.stencil_write = value; }
VKAPI_ATTR void VKAPI_CALL vkCmdSetStencilReference(VkCommandBuffer c, VkStencilFaceFlags f, uint32_t value)
{ (void)c; (void)f; emitted.dynamic.reference = value; }
VKAPI_ATTR void VKAPI_CALL vkCmdBindPipeline(VkCommandBuffer cmd, VkPipelineBindPoint point, VkPipeline pipeline)
{ (void)cmd; (void)point; emitted.pipeline = pipeline; }
VKAPI_ATTR void VKAPI_CALL vkCmdBindDescriptorSets(VkCommandBuffer cmd, VkPipelineBindPoint point,
    VkPipelineLayout layout, uint32_t first, uint32_t count, const VkDescriptorSet *sets,
    uint32_t offsets_count, const uint32_t *offsets)
{
    (void)cmd; (void)point; assert(!first && count == 4 && offsets_count <= 2);
    ++descriptor_binds;
    emitted.layout = layout; memcpy(emitted.descriptors, sets, sizeof emitted.descriptors);
    emitted.uniform_count = offsets_count; memcpy(emitted.uniform_offsets, offsets, offsets_count * 4);
    memcpy(emitted.uniform_buffers, program.uniform_buffers, sizeof emitted.uniform_buffers);
    memcpy(emitted.textures, program.textures, sizeof emitted.textures);
}
VKAPI_ATTR void VKAPI_CALL vkCmdBindVertexBuffers(VkCommandBuffer cmd, uint32_t first, uint32_t count,
    const VkBuffer *buffers, const VkDeviceSize *offsets)
{
    (void)cmd; assert(count == 1 && first < 17); emitted.binding_mask |= 1u << first;
    emitted.buffers[first] = *buffers; emitted.offsets[first] = *offsets;
}
VKAPI_ATTR void VKAPI_CALL vkCmdBindIndexBuffer(VkCommandBuffer cmd, VkBuffer buffer, VkDeviceSize offset, VkIndexType type)
{ (void)cmd; emitted.indices = buffer; emitted.index_offset = offset; emitted.index32 = type == VK_INDEX_TYPE_UINT32; }
VKAPI_ATTR void VKAPI_CALL vkCmdDraw(VkCommandBuffer cmd, uint32_t count, uint32_t instances,
    uint32_t first, uint32_t first_instance)
{
    (void)cmd; assert(!first_instance); ++draws;
    emitted.count = count; emitted.instances = instances; emitted.first = first;
}
VKAPI_ATTR void VKAPI_CALL vkCmdDrawIndexed(VkCommandBuffer cmd, uint32_t count, uint32_t instances,
    uint32_t first, int32_t base, uint32_t first_instance)
{
    vkCmdDraw(cmd, count, instances, first, first_instance); emitted.indexed = 1; emitted.base = base;
}
/* KERNEL */

static uint8_t uniform_data[2][32];
static void reset(void)
{
    free(program.failed_key);
    while (program.pipelines) {
        vk_pipeline *next = program.pipelines->next;
        free(program.pipelines); program.pipelines = next;
    }
    program = (vk_program){.inputs_count = 2, .layout = H(VkPipelineLayout, 12)};
    program.inputs[0] = (vk_vertex_attribute){0, 0, 0, 0};
    program.inputs[1] = (vk_vertex_attribute){5, 0, 1, 0};
    program.stage[0].sampler_mask = program.stage[1].sampler_mask = 1;
    for (unsigned i = 0; i < 2; ++i) {
        program.stage[i].uniform[0] = (vk_uniform_ref){0, 2, 0};
        program.stage[i].uniform_count = 1; program.stage[i].uniform_bytes = 32;
        program.stage[i].uniform_data = uniform_data[i];
    }
    memset(uniform_data, 0, sizeof uniform_data);
    used = draws = query_draws = descriptor_id = allocations = passes = pass_ends = 0;
    vk_bound_pass = VK_NULL_HANDLE; vk_bound_pipeline = VK_NULL_HANDLE; vk_pipeline_serial = 0;
    vk_dynamic.serial = 0;
    vk_pass_open = vk_pass_draws = 0; emitted = (RhiVkPlan){0};
    split_queries = 0; vk_logical_query = NULL;
    memset(break_reasons, 0, sizeof break_reasons);
    vk_direct_qa.pending = vk_direct_qa.phase = 0;
    vk_descriptor_binding.serial = 0; descriptor_binds = 0;
}
static int legacy(d3d_device *d, const RhiDrawRecord *a)
{
    int indexed = !!(a->flags & RHI_DRAW_INDEXED_BIT);
    return d3d_vk_draw(d, a->primitive, indexed ? 0 : a->start, rhi_draw_vertex_count(a),
        indexed, (int32_t)a->base_vertex, indexed ? a->start : 0, NULL, 0, 0, NULL, 0);
}
static void equal_routes(d3d_device *d, const RhiDrawRecord *a)
{
    reset(); assert(rhi_vk_draw_record(d, a)); RhiVkPlan direct = emitted;
    unsigned direct_draws = draws;
    reset(); assert(legacy(d, a));
    assert(draws == direct_draws && vk_direct_plans_equal(&direct, &emitted));
    reset(); unsigned before = mismatches;
    rhi_vk_compare_record(d, a); assert(legacy(d, a)); rhi_vk_compare_finish();
    assert(draws == direct_draws && mismatches == before);
    assert(!draws || (vk_direct_qa.ready && vk_direct_qa.actual_ready));
    if (draws) assert(vk_direct_plans_equal(&vk_direct_qa.expected, &vk_direct_qa.actual));
    assert(query_draws == draws);
}
/* HOOKS */
static void test_fv7(d3d_device *d, RhiDrawRecord *a, unsigned finding)
{
    reset(); a->flags = 0; a->start = 2;
    switch (finding) {
    case 3: {
        assert(rhi_vk_draw_record(d, a));
        unsigned ends = pass_ends, begins = passes, queries = query_draws;
        vk_image different = *d->rt[0]->vk;
        d3d_surface target = {&different, 128, 128};
        vk_image sampled = {.view = H(VkImageView, 765), .samples = VK_SAMPLE_COUNT_1_BIT,
            .layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL};
        d3d_texture dirty = {&sampled, 1};
        d3d_device candidate = *d; candidate.rt[0] = &target; candidate.st.textures[0] = &dirty;
        rhi_vk_compare_record(&candidate, a); assert(legacy(d, a));
        assert(pass_ends == ends && passes == begins && query_draws == queries + 1);
        assert(dirty.mips_dirty && sampled.layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        break;
    }
    case 4: {
        for (unsigned fault = 0; fault < 9; ++fault) {
            reset(); d->st.rs[195] = 0x3f000000u;
            d3d_device candidate = *d;
            if (fault == 0) candidate.st.viewport[0] = 7;
            if (fault == 1) candidate.st.viewport_z[0] = .25f;
            if (fault == 2) { candidate.st.rs[174] = 1; candidate.st.scissor[2] = candidate.st.scissor[3] = 64; }
            if (fault == 3) candidate.st.rs[57] = 123;
            if (fault == 4) candidate.st.rs[193] = 0xff123456u;
            if (fault == 5) candidate.st.rs[195] = 0x3f800000u;
            if (fault == 6) candidate.st.rs[175] = 0x3f800000u;
            if (fault == 7) candidate.st.rs[58] = 255;
            if (fault == 8) candidate.st.rs[59] = 255;
            unsigned before = mismatches;
            rhi_vk_compare_record(&candidate, a); assert(legacy(d, a));
            assert(mismatches == before + 1);
        }
        reset(); assert(rhi_vk_draw_record(d, a));
        emitted.uniform_offsets[0] += 256; /* poison inherited recorder state */
        unsigned binds = descriptor_binds;
        rhi_vk_compare_record(d, a); assert(legacy(d, a));
        assert(descriptor_binds == binds + 1);
        assert(emitted.uniform_offsets[0] == program.stage[0].offset);
        for (unsigned amd = 0; amd < 2; ++amd) {
            reset(); vk.negative_viewport_amd = amd;
            unsigned before = mismatches;
            rhi_vk_compare_record(d, a); assert(legacy(d, a));
            assert(mismatches == before);
            assert(emitted.dynamic.viewport.y == (amd ? .5f : 128.5f));
        }
        vk.negative_viewport_amd = 0;
        break;
    }
    case 5: {
        uint8_t bytes[4096]; memset(bytes, 77, sizeof bytes);
        for (unsigned payload = 0; payload < 3; ++payload) {
            reset(); d3d_device candidate = *d;
            d3d_buffer changed = *(d3d_buffer *)d->st.streams[payload == 2 ? 1 : 0];
            changed.rt_shadow = bytes; changed.dirty_pages = 1;
            ((d3d_buffer *)d->st.streams[0])->dirty_pages = ((d3d_buffer *)d->st.streams[1])->dirty_pages = 1;
            if (payload == 0) candidate.st.streams[0] = &changed;
            if (payload == 1) {
                static uint16_t left[] = {99,99,5,7,6}, right[] = {99,99,5,6,7};
                ((d3d_buffer *)d->st.indices)->format = 101; ((d3d_buffer *)d->st.indices)->size = sizeof left;
                ((d3d_buffer *)d->st.indices)->rt_shadow = left; ((d3d_buffer *)d->st.indices)->dirty_pages = 1;
                changed = *(d3d_buffer *)d->st.indices; changed.rt_shadow = right;
                candidate.st.indices = &changed;
                a->flags = RHI_DRAW_INDEXED_BIT;
            }
            if (payload == 2) {
                candidate.st.streams[1] = &changed; a->flags = 0;
                candidate.st.stream_freq[0] = d->st.stream_freq[0] = 0x40000005u;
                candidate.st.stream_freq[1] = d->st.stream_freq[1] = 0x80000002u;
            }
            unsigned before = mismatches;
            rhi_vk_compare_record(&candidate, a); assert(legacy(d, a));
            assert(mismatches == before + 1 && draws == 1);
        }
        break;
    }
    case 6:
        for (unsigned streaming = 0; streaming < 2; ++streaming)
            for (unsigned stream = 0; stream < 2; ++stream) {
                reset(); d3d_device invalid = *d;
                invalid.st.stream_offset[stream] = 4096;
                ((d3d_buffer *)invalid.st.streams[0])->dirty_pages = ((d3d_buffer *)invalid.st.streams[1])->dirty_pages = streaming;
                unsigned failures = vk_failed_draws, invalids = vk_invalid_stream_draws;
                assert(!rhi_vk_draw_record(&invalid, a));
                assert(!draws && !descriptor_binds && vk_failed_draws == failures + 1 && vk_invalid_stream_draws == invalids + 1);
                assert(!legacy(&invalid, a) && !draws);
            }
        break;
    case 7: {
        pipeline_attempts = 0; pipeline_fail_once = 1;
        uint64_t failures = vk_pipeline_failures;
        assert(!rhi_vk_draw_record(d, a));
        assert(rhi_vk_draw_record(d, a));
        assert(pipeline_attempts == 2 && draws == 1 && vk_pipeline_failures == failures + 1);
        assert(program.pipelines && program.pipelines->handle);
        break;
    }
    case 10: {
        vk_pipeline_key keys[2] = {0}; keys[1].states[0] = 1;
        for (unsigned i = 0; i < 2; ++i) assert(vk_pipeline_for_cache(&program, &keys[i]));
        for (unsigned i = 0; i < 20; ++i) {
            pipeline_key_compares = 0;
            assert(vk_pipeline_for_cache(&program, &keys[i & 1]));
            assert(pipeline_key_compares <= 2 && !memcmp(&program.pipelines->key, &keys[i & 1], sizeof keys[0]));
            pipeline_key_compares = 0;
            assert(vk_pipeline_for_cache(&program, &keys[i & 1]) && pipeline_key_compares == 1);
        }
        break;
    }
    default: abort();
    }
    reset(); printf("PASS FV7.%u production direct regression\n", finding);
}
int main(void)
{
    vk.props.limits.maxVertexInputBindings = 16;
    vk.props.limits.maxVertexInputBindingStride = 2048;
    vk.props.limits.maxVertexInputAttributeOffset = 2047;
    vk.props.limits.minUniformBufferOffsetAlignment = 256;
    vk_image color = {.view = H(VkImageView, 2), .extent = {128,128,1}, .samples = VK_SAMPLE_COUNT_1_BIT};
    vk_image depth = {.view = H(VkImageView, 3), .extent = {128,128,1}, .samples = VK_SAMPLE_COUNT_1_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT,
        .format = VK_FORMAT_D24_UNORM_S8_UINT, .layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    vk_image texture_image = {.view = H(VkImageView, 4), .srgb = H(VkImageView, 5)};
    for (unsigned i = 0; i < 3; ++i) dummy_texture[i] = &texture_image;
    d3d_texture texture = {.vk = &texture_image};
    d3d_surface rt = {&color, 128, 128}, ds = {&depth, 128, 128};
    uint8_t vertices[4096] = {0}; uint32_t indices32[] = {99, 99, 5, 7, 6};
    uint16_t indices16[] = {99, 99, 5, 7, 6};
    vk_buffer vb = {H(VkBuffer, 6)}, ib = {H(VkBuffer, 7)};
    d3d_buffer vertex = {sizeof vertices, 0, 0, 0, vertices, &vb};
    d3d_buffer instance = vertex;
    d3d_buffer index = {sizeof indices16, 101, 0, 0, indices16, &ib};
    d3d_decl decl = {.count = 2, .elements = {{0, 0, 0, 0, 0, 0}, {1, 0, 0, 0, 5, 0}}};
    d3d_shader vs = {0}, ps = {1};
    d3d_device d = {.rt = {&rt}, .ds = &ds};
    RhiConstants constants = {.data = &d.st.constants}; d.constants = &constants;
    rhi_constants_invalidate(&constants);
    d.st.viewport[2] = d.st.viewport[3] = 128; d.st.viewport_z[1] = 1;
    d.st.vs = &vs; d.st.ps = &ps; d.st.decl = &decl;
    d.st.streams[0] = &vertex; d.st.streams[1] = &instance;
    d.st.stream_stride[0] = d.st.stream_stride[1] = 4;
    d.st.stream_offset[0] = 8; d.st.stream_offset[1] = 16;
    d.st.indices = &index; d.st.textures[0] = d.st.textures[16] = &texture;
    d.st.ss[0][11] = 1;
    d.st.rs[7] = d.st.rs[14] = d.st.rs[52] = 1;
    d.st.rs[23] = 4; d.st.rs[168] = 15;
    RhiDrawRecord a = {4, 1, 0, 0, 2, 3, 0, 0};
    if (getenv("FR8_CASE")) {
        unsigned finding = (unsigned)atoi(getenv("FR8_CASE"));
        reset(); program.inputs_count = 1; decl.elements[0].type = 2;
        uint8_t up[64]; for (unsigned i=0;i<sizeof up;++i) up[i]=(uint8_t)(i+3);
        if (finding == 3) {
            assert(!d3d_vk_draw(&d,4,0,3,0,0,0,up,8,24,NULL,0));
            assert(!d3d_vk_draw(&d,4,0,3,0,0,0,up,16,32,NULL,0));
            decl.elements[0].offset = 8;
            assert(!d3d_vk_draw(&d,4,0,3,0,0,0,up,16,48,NULL,0));
        } else {
            assert(finding == 4);
            for (unsigned offset=0;offset<=1;++offset) {
                reset(); program.inputs_count = 1; decl.elements[0].offset = offset;
                assert(d3d_vk_draw(&d,4,0,3,0,0,0,up,13,39,NULL,0));
                assert(draws == 1 && emitted.key.binding[0].stride == 12);
                assert(emitted.key.attribute[0].offset == 0 && used >= 36);
                for (unsigned n=0;n<3;++n) assert(!memcmp(arena+n*12,up+n*13+offset,12));
            }
            reset(); program.inputs_count = 17;
            for (unsigned i=1;i<program.inputs_count;++i) {
                program.inputs[i] = program.inputs[0];
                program.inputs[i].location = i;
            }
            assert(d3d_vk_draw(&d,4,0,3,0,0,0,up,13,39,NULL,0));
            assert(emitted.key.attributes == 17 && emitted.key.binding[0].stride == 17*12);
            assert(!memcmp(arena + 16*12, up+1, 12));
            reset(); program.inputs_count = 1;
            vk.props.limits.maxVertexInputBindingStride = 12;
            assert(d3d_vk_draw(&d,4,0,3,0,0,0,up,13,39,NULL,0));
            vk.props.limits.maxVertexInputBindingStride = 8;
            assert(!d3d_vk_draw(&d,4,0,3,0,0,0,up,13,39,NULL,0));
        }
        printf("PASS FR8.%u Vulkan fetch/alignment regression\n", finding); return 0;
    }
    if (getenv("FV7_CASE")) { test_fv7(&d, &a, (unsigned)atoi(getenv("FV7_CASE"))); return 0; }
    test_mode2_hooks(&d, &a);
    for (unsigned streaming = 0; streaming < 2; ++streaming)
        for (unsigned indexed = 0; indexed < 2; ++indexed)
            for (unsigned instanced = 0; instanced < 3; ++instanced)
                for (unsigned width = 0; width < 2; ++width) {
                    vertex.dirty_pages = instance.dirty_pages = index.dirty_pages = streaming;
                    index.format = width ? 102 : 101;
                    index.rt_shadow = width ? (void *)indices32 : (void *)indices16;
                    index.size = width ? sizeof indices32 : sizeof indices16;
                    d.st.stream_freq[0] = instanced ? 0x40000005u : 1;
                    d.st.stream_freq[1] = instanced ? 0x80000000u | instanced : 1;
                    a.flags = indexed; a.base_vertex = indexed ? (uint32_t)-2 : 0;
                    a.min_index = 5; a.start = 2;
                    equal_routes(&d, &a);
                    assert(emitted.count == 3 && emitted.instances == (instanced ? 5 : 1));
                    if (indexed) {
                        assert(emitted.index32 == (int)width);
                        assert(emitted.first == (streaming ? 0u : 2u));
                        assert(emitted.base == (streaming ? -5 : -2));
                    }
                }
    for (unsigned mixed = 1; mixed < 3; ++mixed) {
        vertex.dirty_pages = instance.dirty_pages = mixed & 1;
        index.dirty_pages = mixed & 2;
        a.flags = RHI_DRAW_INDEXED_BIT; a.base_vertex = (uint32_t)-2;
        equal_routes(&d, &a);
        assert(emitted.base == ((mixed & 1) ? -5 : -2));
        assert(emitted.first == ((mixed & 2) ? 0u : 2u));
        assert(emitted.indices == ((mixed & 2) ? H(VkBuffer, 100) : ib.handle));
    }
    /* A positive signed base and a different MinIndex hint use the actual
     * scanned indices; the hint never becomes an extra Vulkan base offset. */
    a.flags = RHI_DRAW_INDEXED_BIT; a.base_vertex = 3; a.min_index = 1;
    vertex.dirty_pages = instance.dirty_pages = index.dirty_pages = 1;
    equal_routes(&d, &a); assert(emitted.base == -5);
    a.flags = 0; a.base_vertex = 0;
    /* Literal stride zero and every supported primitive topology. */
    d.st.stream_stride[0] = 0; a.flags = 0;
    for (unsigned primitive = 1; primitive <= 6; ++primitive) {
        a.primitive = primitive; equal_routes(&d, &a);
    }
    a.primitive = 4; a.primitives = 0;
    equal_routes(&d, &a); assert(!draws && !allocations);
    assert(rhi_vk_draw_record(NULL, &a));
    assert(d3d_vk_draw(NULL, 4, 0, 0, 0, 0, 0, NULL, 0, 0, NULL, 0));
    a.primitives = 1; d.st.stream_freq[0] = 0x40000000u;
    equal_routes(&d, &a); assert(!draws);
    d.st.stream_freq[0] = 1; d.st.viewport[2] = 0;
    equal_routes(&d, &a); assert(!draws); d.st.viewport[2] = 128;
    /* Both routes retain the live physical depth, with logical tests off. */
    reset(); assert(rhi_vk_draw_record(&d, &a)); unsigned before = pass_ends;
    d.ds = NULL; assert(rhi_vk_draw_record(&d, &a));
    assert(pass_ends == before && vk_bound_targets.depth.image == &depth);
    assert(!emitted.key.states[VK_RS_DEPTH] && !emitted.key.states[VK_RS_STENCIL]);
    d.ds = &ds; assert(legacy(&d, &a)); assert(pass_ends == before);
    /* FV7b: exercise both real entry routes across invalid depth and forced
     * boundaries. A retained image never belongs to the replacement pass. */
    d3d_surface system_depth = {.width = 128, .height = 128};
    vk_image fresh_color = color;
    d3d_surface fresh_rt = {&fresh_color, 128, 128};
    for (unsigned route = 0; route < 2; ++route)
        for (unsigned boundary = 0; boundary < 6; ++boundary) {
            reset(); d.ds = &ds; d.rt[0] = &rt;
            if (boundary == 5) { split_queries = 1; vk_logical_query = &a; }
            assert(route ? legacy(&d, &a) : rhi_vk_draw_record(&d, &a));
            d.ds = NULL;
            before = pass_ends;
            assert(route ? legacy(&d, &a) : rhi_vk_draw_record(&d, &a));
            assert(pass_ends == before && vk_bound_targets.depth.image == &depth);
            before = pass_ends;
            d.ds = boundary == 0 ? &system_depth : NULL;
            if (boundary == 1) d.rt[0] = &fresh_rt;
            if (boundary == 2) texture_image.layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            if (boundary == 3) { split_queries = 1; vk_logical_query = &a; }
            if (boundary == 4) vk_end_pass_reason(VK_BREAK_QUERY); /* present/end before next draw */
            if (boundary == 5) vk_logical_query = NULL;
            assert(route ? legacy(&d, &a) : rhi_vk_draw_record(&d, &a));
            assert(pass_ends == before + 1 && !vk_bound_targets.depth.image);
            assert(!emitted.key.depth && !emitted.key.states[VK_RS_DEPTH] &&
                !emitted.key.states[VK_RS_DEPTH_WRITE] && !emitted.key.states[VK_RS_STENCIL] &&
                !emitted.key.states[VK_RS_DEPTH_BIAS]);
            if (boundary == 2) assert(break_reasons[VK_BREAK_UPLOAD_TRANSITION] == 1);
            if (boundary == 3 || boundary == 5) assert(break_reasons[VK_BREAK_QUERY] == 1);
            d.ds = &ds; d.rt[0] = &rt;
            assert(route ? legacy(&d, &a) : rhi_vk_draw_record(&d, &a));
            assert(vk_bound_targets.depth.image == &depth && emitted.key.states[VK_RS_DEPTH_WRITE]);
        }
    reset(); d.ds = &ds; d.rt[0] = &rt;
    /* Cached borrowed views re-associate after constants/context replacement. */
    RhiConstants replacement = {.data = &d.st.constants};
    rhi_constants_invalidate(&replacement);
    d.constants = &replacement; assert(rhi_vk_draw_record(&d, &a));
    assert(program.constant_owner == &replacement); d.constants = &constants;
    /* Dynamic UBO slices stay immutable across consecutive changed constants. */
    reset(); assert(rhi_vk_draw_record(&d, &a)); uint32_t old_offset = emitted.uniform_offsets[0];
    float vector[4] = {1,2,3,4}; rhi_constants_write(&constants, 0, 0, 1, vector, 0);
    assert(rhi_vk_draw_record(&d, &a)); assert(emitted.uniform_offsets[0] != old_offset);
    assert(!memcmp(arena + old_offset, (float[4]){0}, 16));
    /* A redundant bind vanishes; either dynamic offset, layout, set or command
     * serial change still binds. Pass boundaries alone retain the cache. */
    unsigned binds_before = descriptor_binds;
    assert(rhi_vk_draw_record(&d, &a)); assert(descriptor_binds == binds_before);
    vk_end_pass_reason(0); assert(rhi_vk_draw_record(&d, &a)); assert(descriptor_binds == binds_before);
    ++frame.serial; assert(rhi_vk_draw_record(&d, &a)); assert(descriptor_binds == ++binds_before);
    program.layout = H(VkPipelineLayout, 13);
    assert(rhi_vk_draw_record(&d, &a)); assert(descriptor_binds == ++binds_before);
    program.descriptors[0] = H(VkDescriptorSet, 999);
    assert(rhi_vk_draw_record(&d, &a)); assert(descriptor_binds == ++binds_before);
    program.stage[1].offset += 256;
    assert(rhi_vk_draw_record(&d, &a)); assert(descriptor_binds == ++binds_before);
    /* Mode 2 sees changed pipeline state, descriptors, UBO offsets and parameters. */
    for (unsigned fault = 0; fault < 4; ++fault) {
        reset(); d3d_device candidate = d;
        if (fault == 0) candidate.st.rs[22] = 3;
        if (fault == 1) candidate.st.ss[0][1] = 2;
        if (fault == 2) candidate.st.vs_f[0][0] = 9;
        RhiDrawRecord wrong = a; if (fault == 3) ++wrong.primitives;
        unsigned previous = mismatches;
        rhi_vk_compare_record(&candidate, &wrong); assert(legacy(&d, &a));
        if (mismatches != previous + 1 || draws != 1 || query_draws != 1)
            fprintf(stderr, "fault=%u mismatches=%u previous=%u draws=%u queries=%u\n", fault, mismatches, previous, draws, query_draws);
        assert(mismatches == previous + 1 && draws == 1 && query_draws == 1);
    }
    /* Every compared field detects a perturbation, including descriptor handles,
     * dynamic offsets and index binding offset/type, with padding ignored. */
    RhiVkPlan correct = vk_direct_qa.actual; correct.indexed = 1;
#define FAULT(field) do { RhiVkPlan wrong = correct; ((uint8_t *)&wrong.field)[0] ^= 1; assert(!vk_direct_plans_equal(&correct, &wrong)); } while (0)
    FAULT(key.states[0]); FAULT(descriptors[0]); FAULT(uniform_offsets[0]);
    FAULT(buffers[0]); FAULT(offsets[0]); FAULT(indices); FAULT(index_offset); FAULT(index32);
    FAULT(count); FAULT(instances); FAULT(first); FAULT(base);
#undef FAULT
    reset(); unsigned previous = mismatches;
    rhi_vk_compare_record(&d, &a); rhi_vk_compare_finish(); assert(mismatches == previous + 1);
    /* Trace-off has no route counter writes; native and legacy count separately. */
    reset(); vk_direct_routes[0] = vk_direct_routes[1] = 0;
    assert(rhi_vk_draw_record(&d, &a)); assert(legacy(&d, &a));
    assert(!vk_direct_routes[0] && !vk_direct_routes[1]);
    rhi_trace_enabled = 1; assert(rhi_vk_draw_record(&d, &a)); assert(legacy(&d, &a));
    assert(vk_direct_routes[0] == 1 && vk_direct_routes[1] == 1);
    /* Native UP and legacy produce identical real Vulkan plans and uploads. */
    for (unsigned primitive=1;primitive<=6;++primitive)
    for (unsigned indexed=0;indexed<2;++indexed)
    for (unsigned width=2;width<=4;width+=2)
    for (unsigned count=0;count<=3;count+=3) {
        union { max_align_t alignment; uint8_t bytes[2048]; } storage={0};
        RhiUPRecord *up=(RhiUPRecord *)storage.bytes;
        up->draw=(RhiDrawRecord){primitive,count,0,0,0,0,
            RHI_DRAW_UP_BIT|(indexed?RHI_DRAW_INDEXED_BIT:0),0};
        unsigned elements=rhi_draw_vertex_count(&up->draw);
        up->draw.num_vertices=indexed?7:elements;
        up->stride=13;up->vertex_bytes=(indexed?7:elements)*13;
        up->index_bytes=indexed?elements*width:0;up->index32=indexed&&width==4;
        uint8_t *vertices=(uint8_t *)(up+1), *indices=vertices+((up->vertex_bytes+15u)&~15u);
        for (unsigned i=0;i<up->vertex_bytes;++i) vertices[i]=(uint8_t)i;
        for (unsigned i=0;i<elements&&indexed;++i) {
            uint32_t index=i%3+4;memcpy(indices+i*width,&index,width);
        }
        reset();program.inputs_count=1;memset(arena,0,sizeof arena);
        assert(d3d_vk_draw(&d,primitive,0,elements,indexed,0,0,vertices,up->stride,
            up->vertex_bytes,indexed?indices:NULL,up->index32));
        RhiVkPlan reference=emitted;unsigned n=draws;size_t bytes=used;
        uint8_t uploaded[4096];assert(bytes<=sizeof uploaded);memcpy(uploaded,arena,bytes);
        reset();program.inputs_count=1;memset(arena,0,sizeof arena);
        unsigned record_bytes=(unsigned)(indices-storage.bytes)+up->index_bytes;
        assert(rhi_vk_draw_up_record(&d,up,record_bytes));
        assert(draws==n&&vk_direct_plans_equal(&reference,&emitted));
        assert(used==bytes&&!memcmp(uploaded,arena,bytes));
    }
    /* The compatibility ABI keeps explicit UP counts and staging parameters. */
    for (unsigned width = 0; width < 2; ++width) {
        reset(); program.inputs_count = 1;
        float up_vertices[3] = {1,2,3}; uint16_t up16[3] = {0,1,2}; uint32_t up32[3] = {0,1,2};
        assert(d3d_vk_draw(&d, 4, 0, 3, 1, 23, 9, up_vertices, 4, sizeof up_vertices,
            width ? (void *)up32 : (void *)up16, width));
        assert(draws == 1 && emitted.count == 3 && emitted.base == 0 && emitted.first == 0);
        assert(emitted.index32 == (int)width && emitted.index_offset == sizeof up_vertices);
    }
    /* Production cache lookup must bypass a long per-program chain on a repeat
     * and still select another complete pipeline key after any state change. */
    reset(); vk_pipeline_key keys[20] = {0};
    for (unsigned i = 0; i < 20; ++i) {
        keys[i].states[0] = i;
        assert(vk_pipeline_for_cache(&program, &keys[i]));
    }
    assert(vk_pipeline_for_cache(&program, &keys[0]));
    assert(!memcmp(&program.last_pipeline->key, &keys[0], sizeof keys[0]));
    assert(vk_pipeline_for_cache(&program, &keys[19]));
    assert(program.last_pipeline == program.pipelines);
    if (getenv("UT3_RHI_VK_BENCH")) {
        volatile VkPipeline sink;
        for (unsigned chain = 4; chain <= 20; chain += 16) {
            const vk_pipeline_key *key = &keys[20 - chain];
            assert(vk_pipeline_for_cache(&program, key));
            for (unsigned repeat = 0; repeat < 3; ++repeat) {
                uint64_t start = void_perf_now_ns();
                for (unsigned i = 0; i < 500000; ++i) sink = old_pipeline_lookup(&program, key);
                uint64_t old_ns = void_perf_now_ns() - start;
                start = void_perf_now_ns();
                for (unsigned i = 0; i < 500000; ++i) sink = vk_pipeline_for_cache(&program, key);
                uint64_t new_ns = void_perf_now_ns() - start;
                printf("pipeline CPU probe chain=%u rep=%u old=%.1f cached=%.1f ns/lookup\n",
                    chain, repeat, old_ns / 500000.0, new_ns / 500000.0);
            }
        }
        (void)sink;
    }
    reset();
    printf("PASS Vulkan typed routes: 24 geometry combinations, zero/stride/topology/depth/UBO/bind cache, %u comparisons, %u injected mismatches\n", compares, mismatches);
    return 0;
}
