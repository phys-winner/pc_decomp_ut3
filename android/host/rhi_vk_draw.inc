#include "rhi_commands.h"

typedef struct {
    VkRenderPass pass;
    uint32_t topology, bindings, attributes, colors, depth, stencil, samples;
    uint32_t states[28];
    VkVertexInputBindingDescription binding[17];
    VkVertexInputAttributeDescription attribute[32];
} vk_pipeline_key;

typedef struct vk_pipeline {
    struct vk_pipeline *next;
    vk_pipeline_key key;
    VkPipeline handle;
} vk_pipeline;

typedef struct vk_descriptors {
    struct vk_descriptors *next;
    VkDescriptorPool handle;
    uint32_t sets, samplers, uniforms;
    uint32_t max_sets, max_samplers, max_uniforms;
} vk_descriptors;

typedef struct vk_sampler {
    struct vk_sampler *next;
    uint32_t key[12];
    VkSampler handle;
} vk_sampler;

static vk_descriptors *descriptor_pools[VK_FRAME_COUNT], *descriptor_current[VK_FRAME_COUNT];
static vk_sampler *samplers;
static vk_image *dummy_texture[3];
static VkPipelineCache vk_pipeline_cache;
static int vk_pipeline_cache_dirty;
static vk_buffer vk_default_vertex;
static VkPipeline vk_bound_pipeline;
static uint64_t vk_pipeline_serial;
typedef struct {
    uint64_t serial;
    VkViewport viewport;
    VkRect2D scissor;
    float bias, slope;
    uint32_t blend, compare, stencil_write, reference;
} vk_dynamic_state;
static vk_dynamic_state vk_dynamic;
static uint64_t vk_draws, vk_failed_draws;
static uint64_t vk_pipeline_failures, vk_descriptor_growth, vk_invalid_stream_draws;
/* Measured allocation totals per completed frame, used by newly grown pools. */
static uint32_t vk_descriptor_peak[3], vk_descriptor_used[VK_FRAME_COUNT][3];
static struct vk_occlusion *vk_logical_query;
static int vk_queries_off(void);
static int vk_userdata_switch(const char *name, int fallback);
static int vk_query_pass(void);
static int vk_query_submit_enabled(void);
static void vk_prepare_query_space(void);
static void vk_query_before_draw(void);
void d3d_buffer_flush(d3d_buffer *buffer);

static float vk_float(uint32_t bits)
{
    float f;
    memcpy(&f, &bits, sizeof f);
    return f;
}

static void vk_argb(uint32_t argb, float out[4])
{
    out[0] = (float)((argb >> 16) & 255) / 255.0f;
    out[1] = (float)((argb >> 8) & 255) / 255.0f;
    out[2] = (float)(argb & 255) / 255.0f;
    out[3] = (float)(argb >> 24) / 255.0f;
}

static vk_targets vk_resource_targets(const RhiVkResources *v)
{
    vk_targets targets = {0};
    for (unsigned i = 0; i < 4; ++i) targets.color[i] = vk_surface(v->colors[i]);
    if (targets.color[0].image && targets.color[0].image->srgb_format)
        targets.color[0].srgb = !!v->state->rs[194];
    targets.depth = vk_surface(v->depth);
    d3d_surface *size = v->colors[0] ? v->colors[0] : v->depth;
    if (size) { targets.width = size->width; targets.height = size->height; }
    return targets;
}

static vk_targets vk_device_targets(d3d_device *device)
{
    RhiVkResources v = rhi_vk_resources(device);
    return vk_resource_targets(&v);
}

static int vk_retain_depth(void)
{
    static int on = -1;
    if (on < 0) {
        on = vk_userdata_switch("vulkan-retain-depth", 1);
        void_log("[vk] vulkan-retain-depth=%d", on);
    }
    return on;
}

/* Draw-only GLES parity (d3d9_gl.c): clears still see the logical targets.
 * Retain only while the same colour views/extent can continue a live pass. */
static void vk_retain_draw_depth(vk_targets *targets, const vk_program *program, const d3d_state *s)
{
    if (!vk_retain_depth() || targets->depth.image || !vk_bound_pass) return;
    if (targets->width != vk_bound_targets.width || targets->height != vk_bound_targets.height) return;
    vk_attachment depth = vk_bound_targets.depth;
    if (!depth.image || depth.image->layout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL) return;
    uint32_t width = depth.image->extent.width >> depth.level;
    uint32_t height = depth.image->extent.height >> depth.level;
    if (!targets->width || !targets->height || width < targets->width || height < targets->height) return;
    int colors = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (!vk_attachment_same(targets->color[i], vk_bound_targets.color[i])) return;
        if (targets->color[i].image) {
            if (targets->color[i].image->samples != depth.image->samples) return;
            colors = 1;
        }
    }
    if (!colors) return;
    /* A sampled depth image must detach before bindings transition it. Otherwise
     * vk_target_alias would replace this legitimate sample with a dummy texture. */
    for (unsigned stage = 0; stage < 2; ++stage)
        for (uint32_t mask = program->stage[stage].sampler_mask; mask; mask &= mask - 1) {
            unsigned i = __builtin_ctz(mask), slot = stage ? i : 16 + i;
            d3d_texture *texture = s->textures[slot];
            if (texture && TEX_RT(texture)->vk == depth.image) return;
        }
    targets->depth = depth;
}

static const VkFormat vk_vertices[] = {
    VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT,
    VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UINT, VK_FORMAT_R16G16_SINT, VK_FORMAT_R16G16B16A16_SINT,
    VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R16G16_SNORM, VK_FORMAT_R16G16B16A16_SNORM,
    VK_FORMAT_R16G16_UNORM, VK_FORMAT_R16G16B16A16_UNORM, VK_FORMAT_A2B10G10R10_UINT_PACK32,
    VK_FORMAT_A2B10G10R10_SNORM_PACK32, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT
};
static const uint8_t vk_vertex_bytes[] = {4, 8, 12, 16, 4, 4, 4, 8, 4, 4, 8, 4, 8, 4, 4, 4, 8};

static VkCompareOp vk_compare(uint32_t f) { return f && f < 9 ? f - 1 : VK_COMPARE_OP_ALWAYS; }
static VkStencilOp vk_stencil(uint32_t f) { return f && f < 9 ? f - 1 : VK_STENCIL_OP_KEEP; }
static VkBlendOp vk_blend_op(uint32_t f) { return f && f < 6 ? f - 1 : VK_BLEND_OP_ADD; }

static VkBlendFactor vk_blend_factor(uint32_t f, int alpha)
{
    static const VkBlendFactor map[] = {
        VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_SRC_COLOR,
        VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        VK_BLEND_FACTOR_DST_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA, VK_BLEND_FACTOR_DST_COLOR,
        VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR, VK_BLEND_FACTOR_SRC_ALPHA_SATURATE, VK_BLEND_FACTOR_ONE,
        VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_CONSTANT_COLOR, VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR
    };
    if (alpha) {
        if (f == 3 || f == 4) f += 2;
        if (f == 9 || f == 10) f -= 2;
        if (f == 14 || f == 15) return VK_BLEND_FACTOR_CONSTANT_ALPHA + (f - 14);
    }
    return f < sizeof map / sizeof map[0] ? map[f] : VK_BLEND_FACTOR_ONE;
}

static void vk_blend_preset(uint32_t *src, uint32_t *dst)
{
    if (*src == 12) { *src = 5; *dst = 6; } else if (*src == 13) { *src = 6; *dst = 5; }
}

enum {
    VK_RS_DEPTH, VK_RS_DEPTH_WRITE, VK_RS_DEPTH_FUNC, VK_RS_CULL, VK_RS_FILL,
    VK_RS_BLEND, VK_RS_SRC, VK_RS_DST, VK_RS_BLEND_OP, VK_RS_ALPHA_SRC, VK_RS_ALPHA_DST, VK_RS_ALPHA_OP,
    VK_RS_STENCIL, VK_RS_S_FAIL, VK_RS_S_ZFAIL, VK_RS_S_PASS, VK_RS_S_FUNC,
    VK_RS_CCW_FAIL, VK_RS_CCW_ZFAIL, VK_RS_CCW_PASS, VK_RS_CCW_FUNC, VK_RS_MASK,
    VK_RS_ALPHA_FUNC = VK_RS_MASK + 4, VK_RS_ALPHA_REF, VK_RS_DEPTH_BIAS,
};

static void vk_raster_state_key(vk_pipeline_key *key, const uint32_t *rs, int logical_depth, const vk_targets *targets)
{
    uint32_t *state = key->states;
    key->depth = targets->depth.image != NULL;
    key->stencil = key->depth && (targets->depth.image->aspect & VK_IMAGE_ASPECT_STENCIL_BIT);
    key->samples = key->depth ? targets->depth.image->samples : VK_SAMPLE_COUNT_1_BIT;
    for (unsigned i = 0; i < 4; ++i)
        if (targets->color[i].image) { key->colors = i + 1; key->samples = targets->color[i].image->samples; }
    state[VK_RS_DEPTH] = logical_depth && key->depth && rs[7];
    state[VK_RS_DEPTH_WRITE] = state[VK_RS_DEPTH] && rs[14];
    state[VK_RS_DEPTH_FUNC] = state[VK_RS_DEPTH] ? rs[23] : 8;
    state[VK_RS_DEPTH_BIAS] = logical_depth && key->depth && ((rs[195] | rs[175]) & 0x7fffffffu);
    state[VK_RS_CULL] = rs[22];
    state[VK_RS_FILL] = vk.features.fillModeNonSolid ? rs[8] : 3;
    state[VK_RS_BLEND] = !!rs[27];
    if (rs[27]) {
        state[VK_RS_SRC] = rs[19]; state[VK_RS_DST] = rs[20]; state[VK_RS_BLEND_OP] = rs[171];
        vk_blend_preset(&state[VK_RS_SRC], &state[VK_RS_DST]);
        state[VK_RS_ALPHA_SRC] = rs[206] ? rs[207] : state[VK_RS_SRC];
        state[VK_RS_ALPHA_DST] = rs[206] ? rs[208] : state[VK_RS_DST];
        state[VK_RS_ALPHA_OP] = rs[206] ? rs[209] : state[VK_RS_BLEND_OP];
        vk_blend_preset(&state[VK_RS_ALPHA_SRC], &state[VK_RS_ALPHA_DST]);
    }
    if ((state[VK_RS_STENCIL] = logical_depth && key->stencil && rs[52])) {
        state[VK_RS_S_FAIL] = rs[53]; state[VK_RS_S_ZFAIL] = rs[54]; state[VK_RS_S_PASS] = rs[55]; state[VK_RS_S_FUNC] = rs[56];
        state[VK_RS_CCW_FAIL] = rs[185] ? rs[186] : rs[53];
        state[VK_RS_CCW_ZFAIL] = rs[185] ? rs[187] : rs[54];
        state[VK_RS_CCW_PASS] = rs[185] ? rs[188] : rs[55];
        state[VK_RS_CCW_FUNC] = rs[185] ? rs[189] : rs[56];
    }
    static const unsigned color_mask[] = {168, 190, 191, 192};
    for (unsigned i = 0; i < key->colors; ++i) state[VK_RS_MASK + i] = rs[color_mask[i]] & 15;
    uint32_t func = rs[25], ref = rs[24] & 255u;
    if (rs[15] && func && func < 8 && !(func == 7 && ref == 0) && !(func == 4 && ref == 255)) {
        state[VK_RS_ALPHA_FUNC] = func;
        state[VK_RS_ALPHA_REF] = func == 1 ? 0 : ref;
    }
}

static void vk_raster_key(vk_pipeline_key *key, const d3d_device *d, const vk_targets *targets)
{ vk_raster_state_key(key, d->st.rs, d->ds && vk_surface(d->ds).image, targets); }

static VkPipeline vk_pipeline_for(vk_program *program, const vk_pipeline_key *key)
{
    vk_pipeline *head = program->pipelines;
    if (head && !memcmp(&head->key, key, sizeof *key)) return head->handle;
    for (vk_pipeline **at = head ? &head->next : &program->pipelines; *at; at = &(*at)->next) {
        vk_pipeline *p = *at;
        if (!memcmp(&p->key, key, sizeof *key)) {
            *at = p->next;
            p->next = program->pipelines;
            program->pipelines = program->last_pipeline = p;
            return p->handle;
        }
    }
    /* Only failures carry backoff state; successful hot lookups add no work. */
    if (program->pipeline_retry && !memcmp(program->failed_key, key, sizeof *key)) {
        if (--program->pipeline_retry) return VK_NULL_HANDLE;
    }
    const uint32_t *s = key->states;
    const VkSpecializationMapEntry alpha_map[] = {{0, 0, 4}, {1, 4, 4}};
    float ref = (float)s[VK_RS_ALPHA_REF];
    uint32_t alpha[] = {s[VK_RS_ALPHA_FUNC], 0};
    memcpy(&alpha[1], &ref, sizeof ref);
    VkSpecializationInfo fs = {.mapEntryCount = 2, .pMapEntries = alpha_map,
        .dataSize = sizeof alpha, .pData = alpha};
    VkPipelineShaderStageCreateInfo stages[] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = program->modules[0], .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = program->modules[1], .pName = "main", .pSpecializationInfo = &fs},
    };
    VkPipelineVertexInputStateCreateInfo vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = key->bindings, .pVertexBindingDescriptions = key->binding,
        .vertexAttributeDescriptionCount = key->attributes, .pVertexAttributeDescriptions = key->attribute};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = key->topology};
    VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1, .scissorCount = 1};
    VkPipelineRasterizationStateCreateInfo rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = s[VK_RS_FILL] == 1 ? VK_POLYGON_MODE_POINT : s[VK_RS_FILL] == 2 ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL,
        .cullMode = s[VK_RS_CULL] == 2 ? VK_CULL_MODE_FRONT_BIT : s[VK_RS_CULL] == 3 ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE,
        .frontFace = VK_FRONT_FACE_CLOCKWISE, .lineWidth = 1, .depthBiasEnable = s[VK_RS_DEPTH_BIAS]};
    VkPipelineMultisampleStateCreateInfo samples = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = key->samples};
    VkPipelineDepthStencilStateCreateInfo ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = s[VK_RS_DEPTH], .depthWriteEnable = s[VK_RS_DEPTH_WRITE], .depthCompareOp = vk_compare(s[VK_RS_DEPTH_FUNC]),
        .stencilTestEnable = s[VK_RS_STENCIL],
        .front = {.failOp = vk_stencil(s[VK_RS_S_FAIL]), .passOp = vk_stencil(s[VK_RS_S_PASS]), .depthFailOp = vk_stencil(s[VK_RS_S_ZFAIL]), .compareOp = vk_compare(s[VK_RS_S_FUNC])},
        .back = {.failOp = vk_stencil(s[VK_RS_CCW_FAIL]), .passOp = vk_stencil(s[VK_RS_CCW_PASS]), .depthFailOp = vk_stencil(s[VK_RS_CCW_ZFAIL]), .compareOp = vk_compare(s[VK_RS_CCW_FUNC])}};
    VkPipelineColorBlendAttachmentState blend[4];
    for (unsigned i = 0; i < key->colors; ++i)
        blend[i] = (VkPipelineColorBlendAttachmentState){
            s[VK_RS_BLEND], vk_blend_factor(s[VK_RS_SRC], 0), vk_blend_factor(s[VK_RS_DST], 0), vk_blend_op(s[VK_RS_BLEND_OP]),
            vk_blend_factor(s[VK_RS_ALPHA_SRC], 1), vk_blend_factor(s[VK_RS_ALPHA_DST], 1), vk_blend_op(s[VK_RS_ALPHA_OP]),
            s[VK_RS_MASK + i]};
    VkPipelineColorBlendStateCreateInfo cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = key->colors, .pAttachments = blend};
    static const VkDynamicState dynamics[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_DEPTH_BIAS,
        VK_DYNAMIC_STATE_BLEND_CONSTANTS, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
        VK_DYNAMIC_STATE_STENCIL_REFERENCE};
    VkPipelineDynamicStateCreateInfo dy = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
        .dynamicStateCount = sizeof dynamics / sizeof *dynamics, .pDynamicStates = dynamics};
    VkGraphicsPipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = 2, .pStages = stages, .pVertexInputState = &vi, .pInputAssemblyState = &ia,
        .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &samples,
        .pDepthStencilState = &ds, .pColorBlendState = &cb, .pDynamicState = &dy,
        .layout = program->layout, .renderPass = key->pass};
    vk_pipeline *p = calloc(1, sizeof *p);
    if (!p) return VK_NULL_HANDLE;
    uint64_t start = vk_pipeline_now_ns();
    VkResult result = vkCreateGraphicsPipelines(vk.device, vk_pipeline_cache, 1, &ci, NULL, &p->handle);
    uint64_t elapsed = vk_pipeline_now_ns() - start;
    vk_pipeline_created(elapsed);
    void_perf_add(VOID_PERF_PROGRAM_LINK, elapsed, 0);
    if (result != VK_SUCCESS) {
        ++vk_pipeline_failures;
        void_log("[vk] pipeline creation failed (%d), retrying later", (int)result);
        if (p->handle) vkDestroyPipeline(vk.device, p->handle, NULL);
        free(p);
        if (!program->failed_key) program->failed_key = malloc(sizeof *key);
        if (!program->failed_key) void_fatal("Vulkan pipeline failure memo exhausted host memory");
        memcpy(program->failed_key, key, sizeof *key);
        program->pipeline_backoff = program->pipeline_backoff ? program->pipeline_backoff * 2 : 1;
        if (program->pipeline_backoff > 64) program->pipeline_backoff = 64;
        program->pipeline_retry = program->pipeline_backoff;
        return VK_NULL_HANDLE;
    }
    program->pipeline_backoff = program->pipeline_retry = 0;
    free(program->failed_key);
    program->failed_key = NULL;
    vk_pipeline_cache_dirty = 1;
    p->key = *key;
    p->next = program->pipelines;
    program->pipelines = p;
    program->last_pipeline = p;
    return p->handle;
}

static void vk_program_dispose(void *object)
{
    vk_program *program = object;
    while (program->pipelines) {
        vk_pipeline *p = program->pipelines;
        program->pipelines = p->next;
        if (p->handle) vkDestroyPipeline(vk.device, p->handle, NULL);
        free(p);
    }
    if (program->layout) vkDestroyPipelineLayout(vk.device, program->layout, NULL);
    for (unsigned i = 0; i < 4; ++i)
        if (program->sets[i]) vkDestroyDescriptorSetLayout(vk.device, program->sets[i], NULL);
    for (unsigned i = 0; i < 2; ++i)
        if (program->modules[i]) vkDestroyShaderModule(vk.device, program->modules[i], NULL);
    for (unsigned i = 0; i < 2; ++i) free(program->stage[i].uniform_data);
    free(program->failed_key);
    free(program);
}

void d3d_vk_forget_shader(d3d_shader *shader)
{
    for (unsigned i = 0; i < sizeof vk_programs / sizeof *vk_programs; ++i) {
        vk_program **at = &vk_programs[i];
        while (*at) {
            vk_program *p = *at;
            if (p->vs == shader || p->ps == shader) {
                *at = p->next;
                vk_defer(vk_program_dispose, p);
            } else {
                at = &p->next;
            }
        }
    }
}

static VkDescriptorPool vk_descriptor_pool(vk_descriptors *pool)
{
    pool->max_sets = vk_descriptor_peak[0] > 4096 ? vk_descriptor_peak[0] : 4096;
    pool->max_samplers = vk_descriptor_peak[1] > 8192 ? vk_descriptor_peak[1] : 8192;
    pool->max_uniforms = vk_descriptor_peak[2] > 2048 ? vk_descriptor_peak[2] : 2048;
    const VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, pool->max_samplers},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, pool->max_uniforms},
    };
    VkDescriptorPoolCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = pool->max_sets, .poolSizeCount = 2, .pPoolSizes = sizes};
    VkDescriptorPool handle;
    vk_require(vkCreateDescriptorPool(vk.device, &ci, NULL, &handle), "create descriptor pool");
    return handle;
}

static void vk_allocate_descriptors(uint32_t count, const VkDescriptorSetLayout *layouts, VkDescriptorSet *out,
    uint32_t samplers_needed, uint32_t uniforms_needed)
{
    vk_descriptors **slot = &descriptor_current[vk.index];
    vk_descriptors **link = &descriptor_pools[vk.index];
    if (*slot) link = slot;
    for (;;) {
        vk_descriptors *pool = *link;
        if (!pool) {
            pool = calloc(1, sizeof *pool);
            if (!pool) void_fatal("Vulkan descriptor pools exhausted host memory");
            pool->handle = vk_descriptor_pool(pool);
            *link = pool;
            ++vk_descriptor_growth;
            void_log("[vk] descriptor pool growth=%llu capacity=%u/%u/%u peak=%u/%u/%u",
                (unsigned long long)vk_descriptor_growth, pool->max_sets, pool->max_samplers, pool->max_uniforms,
                vk_descriptor_peak[0], vk_descriptor_peak[1], vk_descriptor_peak[2]);
        }
        *slot = pool;
        /* Vulkan 1.0 requires sufficient capacity BEFORE allocation. */
        if (count > pool->max_sets - pool->sets || samplers_needed > pool->max_samplers - pool->samplers ||
            uniforms_needed > pool->max_uniforms - pool->uniforms) { link = &pool->next; continue; }
        VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = pool->handle, .descriptorSetCount = count, .pSetLayouts = layouts};
        VkResult result = vkAllocateDescriptorSets(vk.device, &ai, out);
        if (result == VK_SUCCESS) {
            pool->sets += count; pool->samplers += samplers_needed; pool->uniforms += uniforms_needed;
            vk_descriptor_used[vk.index][0] += count;
            vk_descriptor_used[vk.index][1] += samplers_needed;
            vk_descriptor_used[vk.index][2] += uniforms_needed;
            return;
        }
        if (result != VK_ERROR_OUT_OF_POOL_MEMORY && result != VK_ERROR_FRAGMENTED_POOL)
            vk_require(result, "allocate descriptor sets");
        link = &pool->next;
    }
}

static VkSamplerAddressMode vk_address(uint32_t address)
{
    switch (address) {
    case 2: case 5: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case 3: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case 4: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    default: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }
}

static int vk_integer_border(VkFormat format)
{
    /* Depth/stencil views sample depth as float, including D24_UNORM_S8_UINT. */
    switch (format) {
    case VK_FORMAT_R8_UINT: case VK_FORMAT_R8_SINT:
    case VK_FORMAT_R8G8_UINT: case VK_FORMAT_R8G8_SINT:
    case VK_FORMAT_R8G8B8_UINT: case VK_FORMAT_R8G8B8_SINT:
    case VK_FORMAT_B8G8R8_UINT: case VK_FORMAT_B8G8R8_SINT:
    case VK_FORMAT_R8G8B8A8_UINT: case VK_FORMAT_R8G8B8A8_SINT:
    case VK_FORMAT_B8G8R8A8_UINT: case VK_FORMAT_B8G8R8A8_SINT:
    case VK_FORMAT_A8B8G8R8_UINT_PACK32: case VK_FORMAT_A8B8G8R8_SINT_PACK32:
    case VK_FORMAT_A2R10G10B10_UINT_PACK32: case VK_FORMAT_A2R10G10B10_SINT_PACK32:
    case VK_FORMAT_A2B10G10R10_UINT_PACK32: case VK_FORMAT_A2B10G10R10_SINT_PACK32:
    case VK_FORMAT_R16_UINT: case VK_FORMAT_R16_SINT:
    case VK_FORMAT_R16G16_UINT: case VK_FORMAT_R16G16_SINT:
    case VK_FORMAT_R16G16B16_UINT: case VK_FORMAT_R16G16B16_SINT:
    case VK_FORMAT_R16G16B16A16_UINT: case VK_FORMAT_R16G16B16A16_SINT:
    case VK_FORMAT_R32_UINT: case VK_FORMAT_R32_SINT:
    case VK_FORMAT_R32G32_UINT: case VK_FORMAT_R32G32_SINT:
    case VK_FORMAT_R32G32B32_UINT: case VK_FORMAT_R32G32B32_SINT:
    case VK_FORMAT_R32G32B32A32_UINT: case VK_FORMAT_R32G32B32A32_SINT:
    case VK_FORMAT_R64_UINT: case VK_FORMAT_R64_SINT:
    case VK_FORMAT_R64G64_UINT: case VK_FORMAT_R64G64_SINT:
    case VK_FORMAT_R64G64B64_UINT: case VK_FORMAT_R64G64B64_SINT:
    case VK_FORMAT_R64G64B64A64_UINT: case VK_FORMAT_R64G64B64A64_SINT:
        return 1;
    default: return 0;
    }
}

static VkBorderColor vk_standard_border(uint32_t argb, int integer)
{
    /* Nearest available RGBA color by squared distance in guest byte space. */
    int a = argb >> 24, r = (argb >> 16) & 255, g = (argb >> 8) & 255, b = argb & 255;
    int transparent = r*r + g*g + b*b + a*a;
    int black = r*r + g*g + b*b + (255-a)*(255-a);
    int white = (255-r)*(255-r) + (255-g)*(255-g) + (255-b)*(255-b) + (255-a)*(255-a);
    if (transparent <= black && transparent <= white)
        return integer ? VK_BORDER_COLOR_INT_TRANSPARENT_BLACK : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    if (black <= white)
        return integer ? VK_BORDER_COLOR_INT_OPAQUE_BLACK : VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    return integer ? VK_BORDER_COLOR_INT_OPAQUE_WHITE : VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
}

static VkSampler vk_get_sampler(const uint32_t *ss, const d3d_texture *t, const vk_image *image)
{
    uint32_t lod = t ? TEX_RT(t)->rt_lod : 0;
    if (ss[9] > lod) lod = ss[9];
    if (lod >= image->levels) lod = image->levels - 1;
    int filter = !(image->aspect & VK_IMAGE_ASPECT_DEPTH_BIT);
    VkFormat format = image->srgb && ss[11] ? image->srgb_format : image->format;
    int integer_border = vk_integer_border(format);
    uint32_t key[] = {ss[1], ss[2], ss[3], ss[4], filter ? ss[5] : 1, filter ? ss[6] : 1,
                      ss[7], ss[8], ss[10], lod, image->levels, format};
    for (vk_sampler *s = samplers; s; s = s->next)
        if (!memcmp(key, s->key, sizeof key)) return s->handle;
    vk_sampler *s = calloc(1, sizeof *s);
    if (!s) void_fatal("Vulkan sampler cache exhausted host memory");
    float max_aniso = (float)ss[10];
    if (max_aniso < 1) max_aniso = 1;
    if (max_aniso > vk.props.limits.maxSamplerAnisotropy) max_aniso = vk.props.limits.maxSamplerAnisotropy;
    float bias = vk_float(ss[8]), max_bias = vk.props.limits.maxSamplerLodBias;
    if (ss[8] == FOURCC('G','E','T','4') || !isfinite(bias)) bias = 0;
    else bias = fmaxf(-max_bias, fminf(max_bias, bias));
    VkSamplerCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = key[4] >= 2 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
        .minFilter = key[5] >= 2 ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
        .mipmapMode = key[6] >= 2 && filter ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = vk_address(key[0]), .addressModeV = vk_address(key[1]), .addressModeW = vk_address(key[2]),
        .mipLodBias = bias, .maxAnisotropy = max_aniso,
        .anisotropyEnable = vk.features.samplerAnisotropy && (key[4] == 3 || key[5] == 3),
        .minLod = (float)lod, .maxLod = (float)(ss[7] ? image->levels - 1 : lod),
        .borderColor = vk_standard_border(key[3], integer_border)};
    VkSamplerCustomBorderColorCreateInfoEXT border = {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CUSTOM_BORDER_COLOR_CREATE_INFO_EXT,
        .customBorderColor.float32 = {((key[3] >> 16) & 255) / 255.0f,
            ((key[3] >> 8) & 255) / 255.0f, (key[3] & 255) / 255.0f, (key[3] >> 24) / 255.0f},
        .format = format};
    if (vk.custom_border && (ss[1] == 4 || ss[2] == 4 || ss[3] == 4) && key[3] != 0 &&
        key[3] != 0xff000000u && key[3] != UINT32_MAX) {
        if (integer_border) {
            border.customBorderColor.uint32[0] = (key[3] >> 16) & 255;
            border.customBorderColor.uint32[1] = (key[3] >> 8) & 255;
            border.customBorderColor.uint32[2] = key[3] & 255;
            border.customBorderColor.uint32[3] = key[3] >> 24;
        }
        ci.pNext = &border;
        ci.borderColor = integer_border ? VK_BORDER_COLOR_INT_CUSTOM_EXT : VK_BORDER_COLOR_FLOAT_CUSTOM_EXT;
    }
    vk_require(vkCreateSampler(vk.device, &ci, NULL, &s->handle), "create sampler");
    memcpy(s->key, key, sizeof key);
    s->next = samplers;
    samplers = s;
    return s->handle;
}

static int vk_target_alias(const vk_targets *targets, vk_image *image)
{
    if (targets->depth.image == image) return 1;
    for (unsigned i = 0; i < 4; ++i) if (targets->color[i].image == image) return 1;
    return 0;
}

#include "rhi_vk_direct.inc"

static inline __attribute__((always_inline)) uint32_t vk_draw_bindings(vk_program *p, const d3d_state *s, RhiConstants *c,
    const vk_targets *targets, uint32_t offsets[2], int shadow)
{
    if (!shadow) vk_begin();
    if (p->constant_owner != c) {
        p->constant_owner = c;
        for (unsigned stage = 0; stage < 2; ++stage) p->stage[stage].seen = 0;
    }
    if (p->descriptor_serial != vk_current()->serial) {
        p->descriptor_serial = vk_current()->serial;
        memset(p->descriptors, 0, sizeof p->descriptors);
    }
    VkWriteDescriptorSet write[22];
    VkDescriptorBufferInfo buffers[2];
    unsigned writes[22], count = 0, next = 0, allocate = 0;
    for (unsigned stage = 0; stage < 2; ++stage) {
        unsigned textures = 2 * stage, uniforms = textures + 1;
        int changed = !p->descriptors[textures];
        if (!p->descriptors[uniforms]) allocate |= 1u << uniforms;
        for (uint32_t mask = p->stage[stage].sampler_mask; mask; mask &= mask - 1) {
            unsigned i = __builtin_ctz(mask);
            unsigned slot = stage ? i : 16 + i;
            unsigned type = (p->stage[stage].sampler_types >> (2 * i)) & 3u;
            d3d_texture *texture = s->textures[slot];
            vk_image *image = texture ? TEX_RT(texture)->vk : NULL;
            if (texture && texture->mips_dirty && !vk_target_alias(targets, image)) {
                if (shadow) vk_direct_qa.shadow_break |= vk_direct_mips_break(texture, image);
                else d3d_generate_mips(texture);
            }
            if (!image || !image->view || vk_target_alias(targets, image)) image = dummy_texture[type];
            if (shadow) vk_direct_qa.shadow_break |= image->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            else vk_transition(image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            VkImageView view = image->srgb && s->ss[slot][11] ? image->srgb : image->view;
            VkSampler sampler = vk_get_sampler(s->ss[slot], texture, image);
            VkDescriptorImageInfo *binding = &p->textures[slot];
            VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            changed |= binding->sampler != sampler || binding->imageView != view || binding->imageLayout != layout;
            *binding = (VkDescriptorImageInfo){sampler, view, layout};
        }
        if (changed) {
            allocate |= 1u << textures;
            for (uint32_t mask = p->stage[stage].sampler_mask; mask; mask &= mask - 1) {
                unsigned i = __builtin_ctz(mask);
                writes[count] = textures;
                write[count++] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .dstBinding = i, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                    .pImageInfo = &p->textures[stage ? i : 16 + i]};
            }
        }
        uint32_t bytes = p->stage[stage].uniform_bytes;
        if (!bytes) continue;
        uint64_t seen = p->stage[stage].seen;
        int dirty = 0, screen = !stage && p->vs == &vk_screen_vertex;
        uint8_t *packed = p->stage[stage].uniform_data;
        for (unsigned i = 0; (screen || !seen || seen != c->stage[stage]) && i < p->stage[stage].uniform_count; ++i) {
            const vk_uniform_ref *u = &p->stage[stage].uniform[i];
            unsigned lo, hi, bank = stage * 3 + u->type;
            int special = screen && u->type == MOJOSHADER_UNIFORM_FLOAT && u->index == 0 && u->count == 1;
            if (special || rhi_constants_span(c, bank, u->index, u->count, seen, &lo, &hi)) {
                if (special) {
                    float sx = 2.0f / (float)s->viewport[2], sy = -2.0f / (float)s->viewport[3];
                    float values[] = {sx, sy, -1.0f - sx * s->viewport[0], 1.0f - sy * s->viewport[1]};
                    if (memcmp(packed, values, sizeof values)) { memcpy(packed, values, sizeof values); dirty = 1; }
                } else if (u->type == MOJOSHADER_UNIFORM_BOOL) {
                    const int32_t *b = rhi_constant_bytes(c, bank, lo);
                    for (unsigned j = 0; j < hi - lo; ++j) {
                        int32_t values[4] = {b[j] != 0, 0, 0, 0};
                        uint8_t *dst = packed + (lo - u->index + j) * 16;
                        if (memcmp(dst, values, 16)) { memcpy(dst, values, 16); dirty = 1; }
                    }
                } else {
                    const void *src = rhi_constant_bytes(c, bank, lo);
                    uint8_t *dst = packed + (lo - u->index) * 16;
                    if (memcmp(dst, src, (hi - lo) * 16)) { memcpy(dst, src, (hi - lo) * 16); dirty = 1; }
                }
            }
            packed += 16 * u->count;
        }
        p->stage[stage].seen = c->stage[stage];
        VkBuffer buffer = p->uniform_buffers[stage];
        if (!shadow && (dirty || p->stage[stage].serial != vk_current()->serial)) {
            /* Earlier recorded draws may still read the old slice. Repack only
             * changed register spans, then snapshot the complete immutable UBO.
             * Unchanged programs reuse their slice until its frame fence. */
            VkDeviceSize offset;
            void *dst = vk_stage(bytes, vk.props.limits.minUniformBufferOffsetAlignment, &buffer, &offset);
            if (!dst) void_fatal("Vulkan staging allocation failed for uniforms");
            memcpy(dst, p->stage[stage].uniform_data, bytes);
            if (offset > UINT32_MAX) void_fatal("Vulkan uniform buffer offset exceeds the dynamic offset range");
            p->stage[stage].offset = (uint32_t)offset;
            p->stage[stage].serial = vk_current()->serial;
            rhi_constants_uploaded(bytes);
        } else if (!shadow) rhi_constants_uploaded(0);
        offsets[next++] = p->stage[stage].offset;
        if (p->uniform_buffers[stage] != buffer || !p->descriptors[uniforms]) {
            allocate |= 1u << uniforms;
            p->uniform_buffers[stage] = buffer;
            buffers[stage] = (VkDescriptorBufferInfo){buffer, 0, bytes};
            writes[count] = uniforms;
            write[count++] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, .pBufferInfo = &buffers[stage]};
        }
    }
    if (allocate && !shadow) {
        VkDescriptorSetLayout layouts[4];
        VkDescriptorSet sets[4];
        unsigned used = 0;
        for (unsigned mask = allocate; mask; mask &= mask - 1)
            layouts[used++] = p->sets[__builtin_ctz(mask)];
        uint32_t sampler_count = 0, uniform_count = 0;
        for (unsigned stage = 0; stage < 2; ++stage) {
            if (allocate & (1u << (stage * 2))) sampler_count += __builtin_popcount(p->stage[stage].sampler_mask);
            if (allocate & (2u << (stage * 2))) uniform_count += !!p->stage[stage].uniform_bytes;
        }
        vk_allocate_descriptors(used, layouts, sets, sampler_count, uniform_count);
        used = 0;
        for (unsigned mask = allocate; mask; mask &= mask - 1)
            p->descriptors[__builtin_ctz(mask)] = sets[used++];
        for (unsigned i = 0; i < count; ++i) write[i].dstSet = p->descriptors[writes[i]];
        if (count) vkUpdateDescriptorSets(vk.device, count, write, 0, NULL);
    }
    return next;
}

static VkRect2D vk_draw_clip(const d3d_state *s, const vk_targets *targets)
{
    int32_t w = (int32_t)targets->width, h = (int32_t)targets->height;
    int32_t x0 = 0, y0 = 0, x1 = w, y1 = h;
    if (s->rs[174]) {
        const uint32_t *r = s->scissor;
        if ((int32_t)r[0] > x0) x0 = (int32_t)r[0];
        if ((int32_t)r[1] > y0) y0 = (int32_t)r[1];
        if ((int32_t)(r[0] + r[2]) < x1) x1 = (int32_t)(r[0] + r[2]);
        if ((int32_t)(r[1] + r[3]) < y1) y1 = (int32_t)(r[1] + r[3]);
    }
    return (VkRect2D){{x0, y0}, {(uint32_t)(x1 > x0 ? x1 - x0 : 0), (uint32_t)(y1 > y0 ? y1 - y0 : 0)}};
}

static void vk_set_dynamic(VkCommandBuffer cmd, const d3d_state *s, VkRect2D clip, float depth_scale)
{
    uint64_t serial = vk_current()->serial;
    int reset = vk_dynamic.serial != serial;
    vk_dynamic.serial = serial;
    const uint32_t *v = s->viewport, *rs = s->rs;
    VkViewport viewport = {(float)v[0] + 0.5f, (float)(v[1] + v[3]) + 0.5f,
        (float)v[2], -(float)v[3], s->viewport_z[0], s->viewport_z[1]};
    if (reset || memcmp(&vk_dynamic.viewport, &viewport, sizeof viewport)) {
        /* AMD's older extension keeps y at the upper edge. Its enablement is
         * exclusive with maintenance1/core 1.1. Cache canonical coordinates so
         * this adjustment runs only when a viewport command is needed. */
        VkViewport emitted = viewport;
        if (vk.negative_viewport_amd) emitted.y -= (float)v[3];
        vkCmdSetViewport(cmd, 0, 1, &emitted);
        vk_dynamic.viewport = viewport;
    }
    if (reset || memcmp(&vk_dynamic.scissor, &clip, sizeof clip)) {
        vkCmdSetScissor(cmd, 0, 1, &clip);
        vk_dynamic.scissor = clip;
    }
    float bias = vk_float(rs[195]) * depth_scale, slope = vk_float(rs[175]);
    if (reset || bias != vk_dynamic.bias || slope != vk_dynamic.slope) {
        vkCmdSetDepthBias(cmd, bias, 0, slope);
        vk_dynamic.bias = bias;
        vk_dynamic.slope = slope;
    }
    if (reset || vk_dynamic.blend != rs[193]) {
        float blend[4];
        vk_argb(rs[193], blend);
        vkCmdSetBlendConstants(cmd, blend);
        vk_dynamic.blend = rs[193];
    }
    const VkStencilFaceFlags faces = VK_STENCIL_FACE_FRONT_AND_BACK;
    if (reset || vk_dynamic.compare != rs[58]) vkCmdSetStencilCompareMask(cmd, faces, rs[58]);
    if (reset || vk_dynamic.stencil_write != rs[59]) vkCmdSetStencilWriteMask(cmd, faces, rs[59]);
    if (reset || vk_dynamic.reference != rs[57]) vkCmdSetStencilReference(cmd, faces, rs[57]);
    vk_dynamic.compare = rs[58];
    vk_dynamic.stencil_write = rs[59];
    vk_dynamic.reference = rs[57];
}

/* A draw owns its slice up to the command slot's fence. No transfer or pass break. */
static inline __attribute__((always_inline)) int vk_stream_geometry(const d3d_buffer *b, uint32_t start, uint32_t bytes,
                               VkBuffer *buffer, VkDeviceSize *offset, int shadow)
{
    if (!shadow) vk_begin();
    void *dst = vk_geometry_stage(bytes, buffer, offset);
    if (!dst) return 0;
    memcpy(dst, (const uint8_t *)GPTR(BUF_RT(b)->rt_shadow) + start, bytes);
    if (!shadow && vk.gpu_profile) vk.work.streamed_bytes += bytes;
    return 1;
}

/* No optional device extension is needed for D3D instance divisors > 1.
 * Expand only that uncommon stream into frame-owned staging storage. */
static inline __attribute__((always_inline)) int vk_expand_instances(d3d_buffer *b, uint32_t offset, uint32_t stride, uint32_t bytes,
    uint32_t instances, uint32_t divisor, VkBuffer *buffer, VkDeviceSize *at, int shadow)
{
    uint64_t end = (uint64_t)offset + (uint64_t)((instances - 1u) / divisor) * stride + bytes;
    uint64_t size = (uint64_t)instances * bytes;
    if (end > b->size || size > SIZE_MAX) return 0;
    if (!shadow) vk_begin();
    uint8_t *dst = vk_geometry_stage((size_t)size, buffer, at);
    if (!dst) return 0;
    const uint8_t *src = (const uint8_t *)GPTR(BUF_RT(b)->rt_shadow) + offset;
    for (uint32_t i = 0; i < instances; ++i)
        memcpy(dst + (size_t)i * bytes, src + (size_t)(i / divisor) * stride, bytes);
    return 1;
}

/* Constant shadow arguments produce separate cold/production kernels. All
 * shadow guards disappear from the production specialization. */
static inline __attribute__((always_inline)) int vk_draw_record_kernel(const RhiDrawRecord *a, const RhiVkResources *v,
    const RhiVkUP *upload, uint32_t count, int shadow)
{
    const d3d_state *s = v->state;
    uint32_t primitive = a->primitive;
    int indexed = !!(a->flags & RHI_DRAW_INDEXED_BIT);
    uint32_t start_vertex = indexed ? 0 : a->start, start_index = indexed ? a->start : 0;
    int32_t base_vertex = (int32_t)a->base_vertex;
    const void *up = upload ? upload->vertices : NULL, *up_indices = upload ? upload->indices : NULL;
    uint32_t up_stride = upload ? upload->stride : 0, up_bytes = upload ? upload->bytes : 0;
    int up_index32 = upload ? upload->index32 : 0;
    static const VkPrimitiveTopology topology[] = {VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_PRIMITIVE_TOPOLOGY_POINT_LIST,
        VK_PRIMITIVE_TOPOLOGY_LINE_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_STRIP, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN};
    if (!count || primitive < 1 || primitive > 6 || !s->viewport[2] || !s->viewport[3]) return 1;
    if (!shadow) vk_prepare_query_space();
    const d3d_decl *decl = s->decl;
    vk_targets targets = vk_resource_targets(v);
    int logical_depth = targets.depth.image != NULL;
    VkRect2D clip = vk_draw_clip(s, &targets);
    if (!clip.extent.width || !clip.extent.height) return 1;
    vk_program *program = vk_program_for_resources(v);
    if (!program) goto fail;
    if (shadow) program = vk_direct_shadow_program(program);
    if (!shadow && vk_query_submit_enabled() && vk_early_submits_frame < 2 &&
        vk.recording && vk_current()->next_query && !vk_logical_query) {
        /* End the normal target/query boundary before allocating this draw's
         * staging slices/descriptors. A submit after those allocations would
         * leave them owned by the previous slot's (too early) fence. */
        vk_targets early = targets;
        if (!v->depth) vk_retain_draw_depth(&early, program, s);
        int query_draw = vk_logical_query && !vk_queries_off();
        vk_between_draws = 1;
        if (vk_query_pass() && vk_bound_pass && vk_pass_open &&
            ((query_draw && (vk_pass_draws & 2u)) || (!query_draw && (vk_pass_draws & 4u)))) {
            if (vk.gpu_profile) ++vk.work.query_pass_breaks;
            vk_end_pass_reason(VK_BREAK_QUERY);
        }
        vk_bind_targets(&early);
        vk_between_draws = 0;
    }
    uint32_t instances = s->stream_freq[0] & 0x40000000u ? s->stream_freq[0] & 0x3fffffffu : 1;
    if (!instances) return 1;
    d3d_buffer *ib = s->indices;
    uint32_t first, last;
    if (!draw_vertex_bounds(ib, up_indices, up_index32, start_vertex, count, indexed,
        up_indices ? 0 : (uint32_t)base_vertex, start_index, &first, &last)) goto fail;
    VkBuffer buffers[17] = {0}, indices = VK_NULL_HANDLE;
    VkDeviceSize offsets[17] = {0}, index_offset = 0;
    uint32_t attribute_end[16] = {0};
    vk_pipeline_key key = {.topology = topology[primitive]};
    uint32_t binding_mask = 0, default_attributes = 0;
    static const uint8_t alignment[] = {4,4,4,4,1,1,2,2,1,2,2,2,2,4,4,2,2};
    const d3d_vertex_element *up_elements[sizeof key.attribute / sizeof key.attribute[0]];
    int repack = up_stride > vk.props.limits.maxVertexInputBindingStride;
    int local_streams = 0;
    for (uint32_t i = 0; i < program->inputs_count; ++i) {
        const vk_vertex_attribute *a = &program->inputs[i];
        const d3d_vertex_element *e = vk_find_element(decl, a->usage, a->index);
        if (!e) {
            default_attributes |= 1u << key.attributes;
            key.attribute[key.attributes++] = (VkVertexInputAttributeDescription){a->location, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0};
            continue;
        }
        unsigned stream = e->stream;
        if (!buffers[stream] && !(up && stream == 0)) {
            d3d_buffer *b = s->streams[stream];
            vk_buffer *handle = b ? BUF_RT(b)->vk : NULL;
            if (!handle || up) goto fail;
            buffers[stream] = handle->handle;
            offsets[stream] = s->stream_offset[stream];
            local_streams |= d3d_vk_stream_buffer(b);
        }
        if (e->type >= sizeof vk_vertex_bytes) goto fail;
        uint32_t end = e->offset + vk_vertex_bytes[e->type];
        if (up) {
            uint32_t size = vk_vertex_bytes[e->type], align = alignment[e->type];
            if (stream != 0 || !rhi_up_fetch_valid(up_stride, up_bytes, e->offset, size, last)) goto fail;
            up_elements[key.attributes] = e;
            repack |= ((up_stride | e->offset) & (align - 1u)) != 0 ||
                e->offset > vk.props.limits.maxVertexInputAttributeOffset;
        }
        if (end > attribute_end[stream]) attribute_end[stream] = end;
        key.attribute[key.attributes++] = (VkVertexInputAttributeDescription){a->location, stream, vk_vertices[e->type], e->offset};
        binding_mask |= 1u << stream;
    }
    if (up && binding_mask) {
        /* Vulkan baseline vertex formats require component-aligned addresses.
         * Repack only when the original stride/offsets or limits require it. */
        uint32_t dst_stride = up_stride;
        if (repack) {
            uint32_t packed = 0;
            for (uint32_t i = 0; i < key.attributes; ++i) {
                if (default_attributes & (1u << i)) continue;
                uint32_t type = up_elements[i]->type;
                uint32_t mask = alignment[type] - 1u;
                packed = (packed + mask) & ~mask;
                if (packed > vk.props.limits.maxVertexInputAttributeOffset) goto fail;
                key.attribute[i].offset = packed;
                packed += vk_vertex_bytes[type];
            }
            dst_stride = (packed + 3u) & ~3u;
            if (dst_stride > vk.props.limits.maxVertexInputBindingStride) goto fail;
        }
        uint64_t vertices = (uint64_t)last + 1, bytes = repack ? vertices * dst_stride : up_bytes;
        if (bytes > SIZE_MAX) goto fail;
        vk_begin();
        uint8_t *dst = vk_stage((size_t)bytes, 4, &buffers[0], &offsets[0]);
        if (!dst) goto fail;
        if (!repack) memcpy(dst, up, up_bytes);
        else {
            memset(dst, 0, (size_t)bytes);
            for (uint64_t n = 0; n < vertices; ++n)
                for (uint32_t i = 0; i < key.attributes; ++i) {
                    if (default_attributes & (1u << i)) continue;
                    const d3d_vertex_element *e = up_elements[i];
                    memcpy(dst + n * dst_stride + key.attribute[i].offset,
                        (const uint8_t *)up + n * up_stride + e->offset, vk_vertex_bytes[e->type]);
                }
        }
        up_stride = dst_stride;
    }
    if (indexed) {
        if (up_indices) {
            size_t bytes = (size_t)count * (up_index32 ? 4 : 2);
            vk_begin();
            void *dst = vk_stage(bytes, 4, &indices, &index_offset);
            if (!dst) goto fail;
            memcpy(dst, up_indices, bytes);
            start_index = 0;
            base_vertex = 0;
        } else {
            vk_buffer *handle = ib ? BUF_RT(ib)->vk : NULL;
            if (!handle) goto fail;
            up_index32 = ib->format == 102;
            uint32_t unit = up_index32 ? 4u : 2u;
            uint32_t start = start_index * unit;
            if (d3d_vk_stream_buffer(ib) && vk_stream_geometry(ib, start, count * unit, &indices, &index_offset, shadow)) {
                start_index = 0;
            } else {
                if (!shadow) d3d_buffer_flush_range(ib, start, start + count * unit);
                indices = handle->handle;
            }
        }
    }
    uint32_t stream_lo[16], stream_bytes[16];
    int32_t draw_base;
    local_streams = local_streams && draw_rebase((uint32_t)base_vertex, first, indexed, &draw_base);
    for (uint32_t mask = binding_mask; !up && mask; mask &= mask - 1) {
        unsigned stream = __builtin_ctz(mask);
        const d3d_buffer *b = s->streams[stream];
        int instanced = !!(s->stream_freq[stream] & 0x80000000u);
        if (!draw_stream_range(b->size, s->stream_offset[stream], s->stream_stride[stream],
            attribute_end[stream], instanced ? 0 : first,
            instanced ? rhi_draw_instance_last(instances, s->stream_freq[stream]) : last,
            &stream_lo[stream], &stream_bytes[stream])) { if (!shadow) ++vk_invalid_stream_draws; goto fail; }
    }
    for (uint32_t mask = binding_mask; mask; mask &= mask - 1) {
        unsigned stream = __builtin_ctz(mask);
        uint32_t frequency = s->stream_freq[stream];
        int per_instance = !!(frequency & 0x80000000u);
        uint32_t divisor = frequency & 0x3fffffffu;
        uint32_t stride = up ? up_stride : s->stream_stride[stream];
        if (!up) {
            d3d_buffer *b = s->streams[stream];
            if (per_instance && divisor > 1 && stride) {
                if (!vk_expand_instances(b, s->stream_offset[stream], stride, attribute_end[stream],
                    instances, divisor, &buffers[stream], &offsets[stream], shadow)) goto fail;
                stride = attribute_end[stream];
            } else if (!(local_streams && d3d_vk_stream_buffer(b) &&
                  vk_stream_geometry(b, stream_lo[stream], stream_bytes[stream], &buffers[stream], &offsets[stream], shadow))) {
                if (!shadow) buffer_flush_vertices(b, offsets[stream], stride, attribute_end[stream],
                    per_instance ? 0 : first, per_instance ? rhi_draw_instance_last(instances, frequency) : last, 1);
                if (local_streams) offsets[stream] = stream_lo[stream];
            }
        }
        key.binding[key.bindings++] = (VkVertexInputBindingDescription){stream,
            stride, per_instance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX};
    }
    if (default_attributes) {
        /* Some Vulkan drivers expose exactly the 16 bindings that D3D9 can use. */
        uint32_t available = (vk.props.limits.maxVertexInputBindings > 16 ? 0x1ffffu : 0xffffu) & ~binding_mask;
        if (!available) goto fail;
        unsigned stream = __builtin_ctz(available);
        for (uint32_t mask = default_attributes; mask; mask &= mask - 1)
            key.attribute[__builtin_ctz(mask)].binding = stream;
        buffers[stream] = vk_default_vertex.handle;
        offsets[stream] = 0;
        binding_mask |= 1u << stream;
        key.binding[key.bindings++] = (VkVertexInputBindingDescription){stream, 0, VK_VERTEX_INPUT_RATE_VERTEX};
    }
    uint32_t uniform_offsets[2] = {0};
    /* A non-NULL system-memory surface must also physically detach old depth. */
    if (!v->depth) vk_retain_draw_depth(&targets, program, s);
    uint32_t uniform_count = vk_draw_bindings(program, s, v->constants, &targets, uniform_offsets, shadow);
    int query_draw = vk_logical_query && !vk_queries_off();
    if (vk_query_pass() && vk_bound_pass && vk_pass_open &&
        ((query_draw && (vk_pass_draws & (1u << 1))) || (!query_draw && (vk_pass_draws & (1u << 2))))) {
        if (shadow) vk_direct_qa.shadow_break = 1;
        else {
            if (vk.gpu_profile) ++vk.work.query_pass_breaks;
            vk_end_pass_reason(VK_BREAK_QUERY);
        }
    }
    /* Descriptor transitions or query splitting can end the pass after selection.
     * Keep its STORE for future depth rebinds; omit depth entirely from this new
     * colour-only pass, avoiding both aspect LOADs/STOREs without losing data. */
    if (!logical_depth && (!vk_bound_pass || (shadow && vk_direct_qa.shadow_break))) targets.depth = (vk_attachment){0};
    key.pass = shadow ? vk_shadow_pass(&targets) : vk_begin_pass(&targets);
    if (!key.pass) return 1;
    vk_raster_state_key(&key, s->rs, logical_depth, &targets);
    VkPipeline pipeline = shadow ? VK_NULL_HANDLE : vk_pipeline_for(program, &key);
    if (!shadow && !pipeline) goto fail;
    if (shadow) {
        vk_direct_capture(&key, pipeline, program, uniform_count, uniform_offsets, binding_mask,
            buffers, offsets, indices, index_offset, up_index32, indexed, count, instances,
            indexed ? start_index : local_streams ? 0 : start_vertex,
            indexed ? local_streams ? draw_base : base_vertex : 0, &targets, s, clip, 0);
        return 1;
    }
    VkCommandBuffer cmd = vk_current()->commands;
    if (vk_pipeline_serial != vk_current()->serial || vk_bound_pipeline != pipeline) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vk_bound_pipeline = pipeline;
        vk_pipeline_serial = vk_current()->serial;
    }
    vk_bind_draw_descriptors(cmd, program, uniform_count, uniform_offsets);
    for (uint32_t mask = binding_mask; mask; mask &= mask - 1) {
        unsigned stream = __builtin_ctz(mask);
        vkCmdBindVertexBuffers(cmd, stream, 1, &buffers[stream], &offsets[stream]);
    }
    vk_set_dynamic(cmd, s, clip, targets.depth.image && targets.depth.image->format == VK_FORMAT_D16_UNORM ? 65536.0f : 16777216.0f);
    vk_query_before_draw();
    if (indexed) {
        vkCmdBindIndexBuffer(cmd, indices, index_offset, up_index32 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
        vkCmdDrawIndexed(cmd, count, instances, start_index, local_streams ? draw_base : base_vertex, 0);
    } else {
        vkCmdDraw(cmd, count, instances, local_streams ? 0 : start_vertex, 0);
    }
    if (__builtin_expect(vk_direct_qa.phase == 2, 0))
        vk_direct_capture(&key, pipeline, program, uniform_count, uniform_offsets, binding_mask,
            buffers, offsets, indices, index_offset, up_index32, indexed, count, instances,
            indexed ? start_index : local_streams ? 0 : start_vertex,
            indexed ? local_streams ? draw_base : base_vertex : 0, &targets, s, clip, 1);
    rhi_slice_gpu_draw();
    ++vk_draws;
    vk_pass_draws |= query_draw ? (1u << 2) : (1u << 1);
    return 1;
fail:
    if (shadow) return 0;
    if (vk_failed_draws++ < 20)
        void_log("[vk] draw skipped (VS=%s PS=%s declaration=%s primitive=%u)",
            s->vs ? "yes" : "no", s->ps ? "yes" : "no", decl ? "yes" : "no", primitive);
    return 0;
}

/* The compact consumer never expands into the legacy draw ABI. */
int rhi_vk_draw_record(d3d_device *d, const RhiDrawRecord *a)
{
    if (!a->primitives) return 1;
    if (__builtin_expect(rhi_trace_enabled, 0)) ++vk_direct_routes[1];
    return vk_draw_record_kernel(a, rhi_vk_bound_resources(d), NULL, rhi_draw_vertex_count(a), 0);
}

int rhi_vk_draw_up_record(d3d_device *d, const RhiUPRecord *up, uint32_t available)
{
    if (available >= sizeof(*up) && !up->draw.primitives) return 1;
    const uint8_t *vertices;
    const void *indices;
    if (!rhi_up_decode(up, available, &vertices, &indices)) return 0;
    RhiVkUP input = {vertices, indices, up->stride, up->vertex_bytes, up->index32};
    if (__builtin_expect(rhi_trace_enabled, 0)) ++vk_direct_routes[1];
    return vk_draw_record_kernel(&up->draw, rhi_vk_bound_resources(d), &input,
        rhi_draw_vertex_count(&up->draw), 0);
}

void rhi_vk_compare_record(d3d_device *candidate, const RhiDrawRecord *a)
{
    rhi_vk_compare_finish();
    vk_direct_qa.draw = *a;
    vk_direct_qa.resources = *rhi_vk_bound_resources(candidate);
    vk_direct_qa.pending = 1;
}

void rhi_vk_compare_finish(void)
{
    if (vk_direct_qa.pending) {
        vk_direct_result(vk_direct_qa.draw.primitives != 0);
        vk_direct_qa.pending = 0;
    }
}

/* Mode 0 and UP still enter through the original ABI. Preparation/caches and
 * Vulkan commands are shared, with exactly one actual draw in compare mode. */
int d3d_vk_draw(d3d_device *d, uint32_t primitive, uint32_t start_vertex, uint32_t count,
    int indexed, int32_t base_vertex, uint32_t start_index, const void *up,
    uint32_t up_stride, uint32_t up_bytes, const void *up_indices, int up_index32)
{
    if (!count && !vk_direct_qa.pending) return 1;
    RhiDrawRecord a = {primitive, 0, (uint32_t)base_vertex, 0,
        indexed ? start_index : start_vertex, 0, indexed ? RHI_DRAW_INDEXED_BIT : 0, 0};
    RhiVkResources v = rhi_vk_resources(d);
    RhiVkUP upload = {up, up_indices, up_stride, up_bytes, up_index32};
    if (__builtin_expect(rhi_trace_enabled, 0) && count) ++vk_direct_routes[0];
    if (__builtin_expect(vk_direct_qa.pending && !up && !up_indices, 0)) {
        vk_direct_qa.pending = 0;
        vk_direct_qa.phase = 1;
        vk_direct_qa.ready = vk_direct_qa.actual_ready = 0;
        vk_direct_qa.slices = vk_direct_qa.replay = 0;
        vk_direct_qa.shadow_break = vk_direct_qa.binding_mismatch = vk_direct_qa.geometry_mismatch = 0;
        /* Original-owned query-capacity housekeeping precedes both plans. */
        if (count && v.state->viewport[2] && v.state->viewport[3]) vk_prepare_query_space();
        static RhiConstants constants;
        constants.data = (RhiConstantData *)&vk_direct_qa.resources.state->constants;
        rhi_constants_invalidate(&constants);
        vk_direct_qa.resources.constants = &constants;
        int expected = vk_draw_record_kernel(&vk_direct_qa.draw, &vk_direct_qa.resources, NULL,
            rhi_draw_vertex_count(&vk_direct_qa.draw), 1);
        vk_direct_freeze_geometry();
        vk_direct_qa.phase = 2;
        /* QA establishes known effective state even if the cached recorder was
         * poisoned. This also tests all production bind/update commands. */
        vk_descriptor_binding.serial = vk_dynamic.serial = vk_pipeline_serial = 0;
        int actual = vk_draw_record_kernel(&a, &v, &upload, count, 0);
        vk_direct_qa.phase = 0;
        vk_direct_finish_geometry();
        vk_direct_canonicalize();
        vk_direct_result(vk_direct_qa.binding_mismatch || vk_direct_qa.geometry_mismatch ||
            actual != expected || vk_direct_qa.ready != vk_direct_qa.actual_ready ||
            (vk_direct_qa.ready && !vk_direct_plans_equal(&vk_direct_qa.expected, &vk_direct_qa.actual)));
        return actual;
    }
    return vk_draw_record_kernel(&a, &v, &upload, count, 0);
}
