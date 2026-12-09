/* Vulkan-only consumer helpers. QA storage is render-thread owned and is
 * touched only when the ordered mode-2 candidate hook arms a comparison. */
#ifndef UT3_RHI_VK_DIRECT_INC
#define UT3_RHI_VK_DIRECT_INC
typedef struct {
    const void *vertices, *indices;
    uint32_t stride, bytes;
    int index32;
} RhiVkUP;

typedef struct {
    vk_pipeline_key key;
    VkPipeline pipeline;
    VkPipelineLayout layout;
    VkDescriptorSet descriptors[4];
    VkDescriptorImageInfo textures[20];
    VkBuffer uniform_buffers[2], buffers[17], indices;
    VkDeviceSize offsets[17], index_offset;
    uint32_t uniform_offsets[2], uniform_count, binding_mask;
    uint32_t count, instances, first;
    int32_t base;
    int indexed, index32;
    vk_targets targets;
    VkImageView attachment_views[5];
    vk_dynamic_state dynamic;
    uint64_t uniform_hash[2];
} RhiVkPlan;

static uint64_t vk_direct_routes[2], vk_direct_compares, vk_direct_mismatches;
static struct {
    int pending, phase, ready, actual_ready;
    RhiDrawRecord draw;
    RhiVkResources resources;
    RhiVkPlan expected, actual;
    unsigned slices, replay;
    int shadow_break, binding_mismatch, geometry_mismatch;
    struct { size_t bytes; void *data, *actual; uint64_t hash; VkBuffer buffer; VkDeviceSize offset; } slice[17];
} vk_direct_qa;

static uint64_t vk_direct_hash(const void *data, size_t bytes)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    const uint8_t *p = data;
    while (bytes--) { hash ^= *p++; hash *= UINT64_C(1099511628211); }
    return hash;
}

static int vk_direct_mips_break(const d3d_texture *texture, const vk_image *image)
{
    /* Match d3d_generate_mips/d3d_vk_mips without executing either one. */
    return !TEX_RT(texture)->rt_native && image && image->levels >= 2 && image->aspect == VK_IMAGE_ASPECT_COLOR_BIT &&
        vk_format_features(image->format, VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);
}

static vk_program *vk_direct_shadow_program(const vk_program *p)
{
    static vk_program copy;
    static uint8_t *packed[2];
    static size_t capacity[2];
    copy = *p;
    copy.constant_owner = NULL;
    for (unsigned i = 0; i < 2; ++i) {
        size_t bytes = p->stage[i].uniform_bytes;
        if (bytes > capacity[i]) {
            void *next = realloc(packed[i], bytes);
            if (!next) void_fatal("Vulkan QA uniform scratch allocation failed");
            packed[i] = next; capacity[i] = bytes;
        }
        if (bytes) memcpy(packed[i], p->stage[i].uniform_data, bytes);
        copy.stage[i].uniform_data = packed[i];
    }
    return &copy;
}

static struct {
    uint64_t serial;
    VkPipelineLayout layout;
    VkDescriptorSet sets[4];
    uint32_t count, offsets[2];
} vk_descriptor_binding;

/* A pass end does not disturb graphics descriptor bindings. A new command
 * buffer does: key by serial, layout, all four sets AND dynamic offsets. */
static void vk_bind_draw_descriptors(VkCommandBuffer cmd, const vk_program *p,
    uint32_t count, const uint32_t offsets[2])
{
    if (vk_descriptor_binding.serial == vk_current()->serial && vk_descriptor_binding.layout == p->layout &&
        vk_descriptor_binding.count == count && !memcmp(vk_descriptor_binding.sets, p->descriptors, sizeof p->descriptors) &&
        !memcmp(vk_descriptor_binding.offsets, offsets, count * sizeof *offsets)) return;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->layout, 0, 4, p->descriptors, count, offsets);
    vk_descriptor_binding.serial = vk_current()->serial;
    vk_descriptor_binding.layout = p->layout;
    vk_descriptor_binding.count = count;
    memcpy(vk_descriptor_binding.sets, p->descriptors, sizeof p->descriptors);
    memcpy(vk_descriptor_binding.offsets, offsets, count * sizeof *offsets);
}

static void vk_direct_result(int mismatch)
{
    ++vk_direct_compares;
    vk_direct_mismatches += !!mismatch;
    rhi_draw_count(0, 1, mismatch);
    if (mismatch && vk_direct_mismatches <= 8)
        void_log("[rhi] mismatch Vulkan direct draw plan (%llu/%llu)",
            (unsigned long long)vk_direct_mismatches, (unsigned long long)vk_direct_compares);
}

static int vk_direct_plans_equal(const RhiVkPlan *a, const RhiVkPlan *b)
{
#define VK_PLAN_EQUAL(field) if (memcmp(&a->field, &b->field, sizeof a->field)) return 0
    VK_PLAN_EQUAL(key); VK_PLAN_EQUAL(pipeline); VK_PLAN_EQUAL(layout);
    VK_PLAN_EQUAL(descriptors); VK_PLAN_EQUAL(uniform_buffers);
    VK_PLAN_EQUAL(uniform_count); VK_PLAN_EQUAL(uniform_offsets);
    VK_PLAN_EQUAL(binding_mask); VK_PLAN_EQUAL(buffers); VK_PLAN_EQUAL(offsets);
    VK_PLAN_EQUAL(indexed); VK_PLAN_EQUAL(count); VK_PLAN_EQUAL(instances);
    VK_PLAN_EQUAL(first); VK_PLAN_EQUAL(base);
    VK_PLAN_EQUAL(dynamic); VK_PLAN_EQUAL(uniform_hash);
    VK_PLAN_EQUAL(attachment_views);
    if (a->targets.width != b->targets.width || a->targets.height != b->targets.height ||
        !vk_attachment_same(a->targets.depth, b->targets.depth)) return 0;
    for (unsigned i = 0; i < 4; ++i)
        if (!vk_attachment_same(a->targets.color[i], b->targets.color[i])) return 0;
    if (a->indexed) { VK_PLAN_EQUAL(indices); VK_PLAN_EQUAL(index_offset); VK_PLAN_EQUAL(index32); }
#undef VK_PLAN_EQUAL
    /* VkDescriptorImageInfo has tail padding on 64-bit hosts. */
    for (unsigned i = 0; i < 20; ++i)
        if (a->textures[i].sampler != b->textures[i].sampler ||
            a->textures[i].imageView != b->textures[i].imageView ||
            a->textures[i].imageLayout != b->textures[i].imageLayout) return 0;
    return 1;
}

/* Keep the large diagnostic snapshot out of the production draw stack frame. */
static __attribute__((noinline)) void vk_direct_capture(const vk_pipeline_key *key, VkPipeline pipeline,
    const vk_program *program, uint32_t uniform_count, const uint32_t uniform_offsets[2],
    uint32_t binding_mask, const VkBuffer buffers[17], const VkDeviceSize offsets[17],
    VkBuffer indices, VkDeviceSize index_offset, int index32, int indexed,
    uint32_t count, uint32_t instances, uint32_t first, int32_t base,
    const vk_targets *targets, const d3d_state *s, VkRect2D clip, int effective)
{
    RhiVkPlan *plan = vk_direct_qa.phase == 1 ? &vk_direct_qa.expected : &vk_direct_qa.actual;
    memset(plan, 0, sizeof *plan);
    plan->key = *key; plan->pipeline = pipeline; plan->layout = program->layout;
    plan->uniform_count = uniform_count; plan->binding_mask = binding_mask;
    plan->indices = indices; plan->index_offset = index_offset;
    plan->index32 = index32; plan->indexed = indexed;
    plan->count = count; plan->instances = instances; plan->first = first; plan->base = base;
    memcpy(plan->descriptors, program->descriptors, sizeof plan->descriptors);
    memcpy(plan->textures, program->textures, sizeof plan->textures);
    memcpy(plan->uniform_buffers, program->uniform_buffers, sizeof plan->uniform_buffers);
    memcpy(plan->uniform_offsets, uniform_offsets, sizeof plan->uniform_offsets);
    memcpy(plan->buffers, buffers, sizeof plan->buffers);
    memcpy(plan->offsets, offsets, sizeof plan->offsets);
    plan->targets = effective ? vk_bound_targets : *targets;
    for (unsigned i = 0; i < 5; ++i) {
        vk_attachment a = i == 4 ? plan->targets.depth : plan->targets.color[i];
        if (a.image) plan->attachment_views[i] = vk_attachment_view(a);
    }
    const uint32_t *v = s->viewport, *rs = s->rs;
    float scale = targets->depth.image && targets->depth.image->format == VK_FORMAT_D16_UNORM ? 65536.0f : 16777216.0f;
    plan->dynamic = (vk_dynamic_state){.viewport = {(float)v[0] + 0.5f, (float)(v[1] + v[3]) + 0.5f,
        (float)v[2], -(float)v[3], s->viewport_z[0], s->viewport_z[1]}, .scissor = clip,
        .bias = vk_float(rs[195]) * scale, .slope = vk_float(rs[175]), .blend = rs[193],
        .compare = rs[58], .stencil_write = rs[59], .reference = rs[57]};
    if (vk.negative_viewport_amd) plan->dynamic.viewport.y -= (float)v[3];
    for (unsigned i = 0; i < 2; ++i)
        plan->uniform_hash[i] = vk_direct_hash(program->stage[i].uniform_data, program->stage[i].uniform_bytes);
    if (effective) {
        /* Read the inherited/emitted command caches AFTER suppression and
         * dynamic commands, and independently check them against the request. */
        plan->pipeline = vk_bound_pipeline;
        plan->layout = vk_descriptor_binding.layout;
        plan->uniform_count = vk_descriptor_binding.count;
        memcpy(plan->descriptors, vk_descriptor_binding.sets, sizeof plan->descriptors);
        memset(plan->uniform_offsets, 0, sizeof plan->uniform_offsets);
        memcpy(plan->uniform_offsets, vk_descriptor_binding.offsets, uniform_count * sizeof *uniform_offsets);
        vk_dynamic_state actual = vk_dynamic; actual.serial = 0;
        if (vk.negative_viewport_amd) actual.viewport.y -= (float)v[3];
        vk_direct_qa.binding_mismatch |= plan->pipeline != pipeline || plan->layout != program->layout ||
            plan->uniform_count != uniform_count || memcmp(plan->descriptors, program->descriptors, sizeof plan->descriptors) ||
            memcmp(plan->uniform_offsets, uniform_offsets, uniform_count * sizeof *uniform_offsets) ||
            memcmp(&plan->dynamic, &actual, sizeof actual);
        plan->dynamic = actual;
        unsigned next = 0;
        for (unsigned i = 0; i < 2; ++i) if (program->stage[i].uniform_bytes) {
            const void *slice = vk_staged_bytes(program->uniform_buffers[i], plan->uniform_offsets[next++],
                program->stage[i].uniform_bytes);
            if (!slice) vk_direct_qa.binding_mismatch = 1;
            else plan->uniform_hash[i] = vk_direct_hash(slice, program->stage[i].uniform_bytes);
        }
    }
    if (vk_direct_qa.phase == 1) vk_direct_qa.ready = 1;
    else vk_direct_qa.actual_ready = 1;
}

static void *vk_geometry_stage(size_t bytes, VkBuffer *buffer, VkDeviceSize *offset)
{
    if (__builtin_expect(vk_direct_qa.phase == 2, 0)) {
        unsigned i = vk_direct_qa.replay++;
        void *data = vk_stage(bytes, 4, buffer, offset);
        if (i < vk_direct_qa.slices && vk_direct_qa.slice[i].bytes == bytes) {
            vk_direct_qa.slice[i].actual = data;
            /* Map the candidate's virtual slices to original-owned allocations. */
            RhiVkPlan *p = &vk_direct_qa.expected;
            for (unsigned j = 0; j < 17; ++j)
                if (p->buffers[j] == vk_direct_qa.slice[i].buffer && p->offsets[j] == vk_direct_qa.slice[i].offset) {
                    p->buffers[j] = *buffer; p->offsets[j] = *offset;
                }
            if (p->indices == vk_direct_qa.slice[i].buffer && p->index_offset == vk_direct_qa.slice[i].offset) {
                p->indices = *buffer; p->index_offset = *offset;
            }
        } else vk_direct_qa.geometry_mismatch = 1;
        return data;
    }
    if (__builtin_expect(vk_direct_qa.phase == 1, 0)) {
        if (vk_direct_qa.slices == 17) { vk_direct_qa.geometry_mismatch = 1; return NULL; }
        unsigned i = vk_direct_qa.slices++;
        void *data = malloc(bytes ? bytes : 1);
        if (!data) void_fatal("Vulkan QA geometry scratch allocation failed");
        *buffer = (VkBuffer)(uintptr_t)UINTPTR_MAX; *offset = i + 1;
        vk_direct_qa.slice[i].bytes = bytes;
        vk_direct_qa.slice[i].data = data;
        vk_direct_qa.slice[i].actual = NULL;
        vk_direct_qa.slice[i].buffer = *buffer;
        vk_direct_qa.slice[i].offset = *offset;
        return data;
    }
    return vk_stage(bytes, 4, buffer, offset);
}

static void vk_direct_freeze_geometry(void)
{
    for (unsigned i = 0; i < vk_direct_qa.slices; ++i)
        vk_direct_qa.slice[i].hash = vk_direct_hash(vk_direct_qa.slice[i].data, vk_direct_qa.slice[i].bytes);
}

static void vk_direct_finish_geometry(void)
{
    vk_direct_qa.geometry_mismatch |= vk_direct_qa.replay != vk_direct_qa.slices;
    for (unsigned i = 0; i < vk_direct_qa.slices; ++i) {
        if (!vk_direct_qa.slice[i].actual || vk_direct_qa.slice[i].hash !=
            vk_direct_hash(vk_direct_qa.slice[i].actual, vk_direct_qa.slice[i].bytes))
            vk_direct_qa.geometry_mismatch = 1;
        free(vk_direct_qa.slice[i].data);
    }
}

static void vk_direct_canonicalize(void)
{
    RhiVkPlan *a = &vk_direct_qa.expected, *b = &vk_direct_qa.actual;
    /* Shadow descriptors/UBOs have semantic content but no Vulkan allocation.
     * Compare content first, then identify their original-owned bindings. */
    if (!memcmp(a->uniform_hash, b->uniform_hash, sizeof a->uniform_hash)) {
        memcpy(a->uniform_buffers, b->uniform_buffers, sizeof a->uniform_buffers);
        memcpy(a->uniform_offsets, b->uniform_offsets, sizeof a->uniform_offsets);
    }
    int textures_equal = 1;
    for (unsigned i = 0; i < 20; ++i)
        if (a->textures[i].sampler != b->textures[i].sampler || a->textures[i].imageView != b->textures[i].imageView ||
            a->textures[i].imageLayout != b->textures[i].imageLayout) textures_equal = 0;
    if (textures_equal && !memcmp(a->uniform_hash, b->uniform_hash, sizeof a->uniform_hash))
        memcpy(a->descriptors, b->descriptors, sizeof a->descriptors);
    if (!memcmp(&a->key, &b->key, sizeof a->key)) a->pipeline = b->pipeline;
}
#endif
