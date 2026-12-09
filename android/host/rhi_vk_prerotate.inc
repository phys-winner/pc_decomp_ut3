/* Quarter-turn pre-rotation of the presented image (relay leg 27, W23 diagnosis).
 *
 * A landscape game on a panel whose natural orientation is portrait gets currentTransform ROTATE_90/270.
 * With an IDENTITY swapchain the compositor must rotate every frame; a display controller that cannot
 * (Pixel 10a: HWC "MPPUnspported", CLIENT composition, ROT_90 buffer) turns that into GPU composition in
 * SurfaceFlinger, measured 0.67x of GLES (whose Mali driver pre-rotates internally). With preTransform equal
 * to currentTransform the swapchain images are portrait (currentExtent swapped) and the content must be
 * rotated by the application: the game keeps its landscape back buffer (direct borrowing of swapchain
 * images is off in this mode) and one fullscreen triangle samples it rotated into the swapchain image.
 * vk.extent stays the logical landscape size. userdata/vulkan-prerotate: absent or 1 = on, 0 = off
 * (IDENTITY as before), 2 = on with the opposite direction (diagnostic for a driver that reports the
 * transform the other way round).
 *
 * Shaders (glslc --target-env=vulkan1.0 -O, NDK 27.2 shader-tools):
 *   rot.vert: #version 450
 *     layout(constant_id = 0) const int ROT = 90;
 *     layout(location = 0) out vec2 uv;
 *     void main() {
 *         vec2 q = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
 *         gl_Position = vec4(q * 2.0 - 1.0, 0.0, 1.0);
 *         uv = ROT == 270 ? vec2(1.0 - q.y, q.x) : vec2(q.y, 1.0 - q.x);
 *     }
 *   rot.frag: #version 450
 *     layout(set = 0, binding = 0) uniform sampler2D source;
 *     layout(location = 0) in vec2 uv;
 *     layout(location = 0) out vec4 color;
 *     void main() { color = texture(source, uv); }
 * ROTATE_90 = content turned 90 degrees clockwise: output (u, v) shows source (v, 1 - u); ROTATE_270: (1 - v, u).
 */
static const uint32_t vk_rot_vs[] = {
    0x07230203, 0x00010000, 0x000d000a, 0x0000004a, 0x00000000, 0x00020011, 0x00000001, 0x0006000b,
    0x00000001, 0x4c534c47, 0x6474732e, 0x3035342e, 0x00000000, 0x0003000e, 0x00000000, 0x00000001,
    0x0008000f, 0x00000000, 0x00000004, 0x6e69616d, 0x00000000, 0x0000000c, 0x0000001d, 0x0000002c,
    0x00040047, 0x0000000c, 0x0000000b, 0x0000002a, 0x00050048, 0x0000001b, 0x00000000, 0x0000000b,
    0x00000000, 0x00050048, 0x0000001b, 0x00000001, 0x0000000b, 0x00000001, 0x00050048, 0x0000001b,
    0x00000002, 0x0000000b, 0x00000003, 0x00050048, 0x0000001b, 0x00000003, 0x0000000b, 0x00000004,
    0x00030047, 0x0000001b, 0x00000002, 0x00040047, 0x0000002c, 0x0000001e, 0x00000000, 0x00040047,
    0x0000002d, 0x00000001, 0x00000000, 0x00020013, 0x00000002, 0x00030021, 0x00000003, 0x00000002,
    0x00030016, 0x00000006, 0x00000020, 0x00040017, 0x00000007, 0x00000006, 0x00000002, 0x00040015,
    0x0000000a, 0x00000020, 0x00000001, 0x00040020, 0x0000000b, 0x00000001, 0x0000000a, 0x0004003b,
    0x0000000b, 0x0000000c, 0x00000001, 0x0004002b, 0x0000000a, 0x0000000e, 0x00000001, 0x0004002b,
    0x0000000a, 0x00000010, 0x00000002, 0x00040017, 0x00000017, 0x00000006, 0x00000004, 0x00040015,
    0x00000018, 0x00000020, 0x00000000, 0x0004002b, 0x00000018, 0x00000019, 0x00000001, 0x0004001c,
    0x0000001a, 0x00000006, 0x00000019, 0x0006001e, 0x0000001b, 0x00000017, 0x00000006, 0x0000001a,
    0x0000001a, 0x00040020, 0x0000001c, 0x00000003, 0x0000001b, 0x0004003b, 0x0000001c, 0x0000001d,
    0x00000003, 0x0004002b, 0x0000000a, 0x0000001e, 0x00000000, 0x0004002b, 0x00000006, 0x00000020,
    0x40000000, 0x0004002b, 0x00000006, 0x00000022, 0x3f800000, 0x0004002b, 0x00000006, 0x00000025,
    0x00000000, 0x00040020, 0x00000029, 0x00000003, 0x00000017, 0x00040020, 0x0000002b, 0x00000003,
    0x00000007, 0x0004003b, 0x0000002b, 0x0000002c, 0x00000003, 0x00040032, 0x0000000a, 0x0000002d,
    0x0000005a, 0x0004002b, 0x0000000a, 0x0000002e, 0x0000010e, 0x00020014, 0x0000002f, 0x00060034,
    0x0000002f, 0x00000030, 0x000000aa, 0x0000002d, 0x0000002e, 0x0005002c, 0x00000007, 0x00000049,
    0x00000022, 0x00000022, 0x00050036, 0x00000002, 0x00000004, 0x00000000, 0x00000003, 0x000200f8,
    0x00000005, 0x0004003d, 0x0000000a, 0x0000000d, 0x0000000c, 0x000500c4, 0x0000000a, 0x0000000f,
    0x0000000d, 0x0000000e, 0x000500c7, 0x0000000a, 0x00000011, 0x0000000f, 0x00000010, 0x0004006f,
    0x00000006, 0x00000012, 0x00000011, 0x000500c7, 0x0000000a, 0x00000014, 0x0000000d, 0x00000010,
    0x0004006f, 0x00000006, 0x00000015, 0x00000014, 0x00050050, 0x00000007, 0x00000016, 0x00000012,
    0x00000015, 0x0005008e, 0x00000007, 0x00000021, 0x00000016, 0x00000020, 0x00050083, 0x00000007,
    0x00000024, 0x00000021, 0x00000049, 0x00050051, 0x00000006, 0x00000026, 0x00000024, 0x00000000,
    0x00050051, 0x00000006, 0x00000027, 0x00000024, 0x00000001, 0x00070050, 0x00000017, 0x00000028,
    0x00000026, 0x00000027, 0x00000025, 0x00000022, 0x00050041, 0x00000029, 0x0000002a, 0x0000001d,
    0x0000001e, 0x0003003e, 0x0000002a, 0x00000028, 0x000300f7, 0x00000033, 0x00000000, 0x000400fa,
    0x00000030, 0x00000032, 0x0000003c, 0x000200f8, 0x00000032, 0x00050083, 0x00000006, 0x00000037,
    0x00000022, 0x00000015, 0x00050050, 0x00000007, 0x0000003b, 0x00000037, 0x00000012, 0x000200f9,
    0x00000033, 0x000200f8, 0x0000003c, 0x00050083, 0x00000006, 0x00000041, 0x00000022, 0x00000012,
    0x00050050, 0x00000007, 0x00000042, 0x00000015, 0x00000041, 0x000200f9, 0x00000033, 0x000200f8,
    0x00000033, 0x000700f5, 0x00000007, 0x00000048, 0x0000003b, 0x00000032, 0x00000042, 0x0000003c,
    0x0003003e, 0x0000002c, 0x00000048, 0x000100fd, 0x00010038};
static const uint32_t vk_rot_fs[] = {
    0x07230203, 0x00010000, 0x000d000a, 0x00000014, 0x00000000, 0x00020011, 0x00000001, 0x0006000b,
    0x00000001, 0x4c534c47, 0x6474732e, 0x3035342e, 0x00000000, 0x0003000e, 0x00000000, 0x00000001,
    0x0007000f, 0x00000004, 0x00000004, 0x6e69616d, 0x00000000, 0x00000009, 0x00000011, 0x00030010,
    0x00000004, 0x00000007, 0x00040047, 0x00000009, 0x0000001e, 0x00000000, 0x00040047, 0x0000000d,
    0x00000022, 0x00000000, 0x00040047, 0x0000000d, 0x00000021, 0x00000000, 0x00040047, 0x00000011,
    0x0000001e, 0x00000000, 0x00020013, 0x00000002, 0x00030021, 0x00000003, 0x00000002, 0x00030016,
    0x00000006, 0x00000020, 0x00040017, 0x00000007, 0x00000006, 0x00000004, 0x00040020, 0x00000008,
    0x00000003, 0x00000007, 0x0004003b, 0x00000008, 0x00000009, 0x00000003, 0x00090019, 0x0000000a,
    0x00000006, 0x00000001, 0x00000000, 0x00000000, 0x00000000, 0x00000001, 0x00000000, 0x0003001b,
    0x0000000b, 0x0000000a, 0x00040020, 0x0000000c, 0x00000000, 0x0000000b, 0x0004003b, 0x0000000c,
    0x0000000d, 0x00000000, 0x00040017, 0x0000000f, 0x00000006, 0x00000002, 0x00040020, 0x00000010,
    0x00000001, 0x0000000f, 0x0004003b, 0x00000010, 0x00000011, 0x00000001, 0x00050036, 0x00000002,
    0x00000004, 0x00000000, 0x00000003, 0x000200f8, 0x00000005, 0x0004003d, 0x0000000b, 0x0000000e,
    0x0000000d, 0x0004003d, 0x0000000f, 0x00000012, 0x00000011, 0x00050057, 0x00000007, 0x00000013,
    0x0000000e, 0x00000012, 0x0003003e, 0x00000009, 0x00000013, 0x000100fd, 0x00010038};

static struct {
    VkDevice device; /* objects below belong to this device; a new device starts from scratch */
    VkFormat format;
    VkRenderPass pass;
    VkDescriptorSetLayout set_layout;
    VkPipelineLayout layout;
    VkPipeline pipeline[2]; /* [0] ROTATE_90 mapping, [1] ROTATE_270 mapping */
    VkSampler sampler;
    VkDescriptorPool pool;
    VkDescriptorSet sets[VK_FRAME_COUNT]; /* one per frame slot: a slot's previous use has completed */
    VkFramebuffer *framebuffers;
    uint32_t framebuffer_count;
    VkSurfaceTransformFlagBitsKHR transform; /* of the live swapchain; IDENTITY = no pre-rotation */
    VkExtent2D extent;                       /* swapchain image extent (portrait when rotated) */
    int unavailable;                         /* rotation wanted but impossible: do not chase SUBOPTIMAL */
    uint64_t checked_ns, presents;
} vk_rot;

static int vk_prerotate_mode(void)
{
    static int mode = -1;
    if (mode < 0) {
        char path[1100];
        snprintf(path, sizeof path, "%s/vulkan-prerotate", void_data_dir());
        FILE *file = fopen(path, "rb");
        int value = file ? fgetc(file) : EOF;
        if (file) fclose(file);
        mode = value == '0' ? 0 : value == '2' ? 2 : 1;
        void_log("[vk] vulkan-prerotate=%d", mode);
    }
    return mode;
}

static VkSurfaceTransformFlagBitsKHR vk_rot_wanted(const VkSurfaceCapabilitiesKHR *caps)
{
    VkSurfaceTransformFlagBitsKHR current = caps->currentTransform;
    if (!vk_prerotate_mode() || !(caps->supportedTransforms & current)) return VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    if (current != VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR && current != VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR)
        return VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    return current;
}

static void vk_rot_drop_framebuffers(void)
{
    for (uint32_t i = 0; i < vk_rot.framebuffer_count; ++i)
        if (vk_rot.framebuffers[i]) vkDestroyFramebuffer(vk.device, vk_rot.framebuffers[i], NULL);
    free(vk_rot.framebuffers);
    vk_rot.framebuffers = NULL;
    vk_rot.framebuffer_count = 0;
    vk_rot.transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
}

static VkShaderModule vk_rot_module(const uint32_t *code, size_t bytes)
{
    VkShaderModuleCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = bytes, .pCode = code};
    VkShaderModule module = VK_NULL_HANDLE;
    return vkCreateShaderModule(vk.device, &ci, NULL, &module) == VK_SUCCESS ? module : VK_NULL_HANDLE;
}

/* Called while building a swapchain (queue idle). Returns 0 when any object is unavailable. */
static int vk_rot_objects(VkFormat format)
{
    if (vk_rot.device != vk.device) {
        /* Handles of a destroyed device are gone with it; framebuffers were dropped with its swapchain. */
        memset(&vk_rot, 0, sizeof vk_rot);
        vk_rot.device = vk.device;
    }
    if (vk_rot.pass && vk_rot.format == format && vk_rot.pipeline[0] && vk_rot.pipeline[1]) return 1;
    for (int i = 0; i < 2; ++i)
        if (vk_rot.pipeline[i]) vkDestroyPipeline(vk.device, vk_rot.pipeline[i], NULL);
    vk_rot.pipeline[0] = vk_rot.pipeline[1] = VK_NULL_HANDLE;
    if (vk_rot.pass) vkDestroyRenderPass(vk.device, vk_rot.pass, NULL);
    vk_rot.pass = VK_NULL_HANDLE;

    VkAttachmentDescription colour = {.format = format, .samples = VK_SAMPLE_COUNT_1_BIT,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR};
    VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = 1, .pColorAttachments = &ref};
    /* The acquire semaphore is waited at ALL_COMMANDS (vk_submit); the exit dependency feeds the present semaphore. */
    VkSubpassDependency deps[2] = {
        {.srcSubpass = VK_SUBPASS_EXTERNAL, .dstSubpass = 0,
         .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, .dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         .srcAccessMask = 0, .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT},
        {.srcSubpass = 0, .dstSubpass = VK_SUBPASS_EXTERNAL,
         .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, .dstStageMask = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
         .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, .dstAccessMask = 0}};
    VkRenderPassCreateInfo rp = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1,
        .pAttachments = &colour, .subpassCount = 1, .pSubpasses = &subpass, .dependencyCount = 2, .pDependencies = deps};
    if (vkCreateRenderPass(vk.device, &rp, NULL, &vk_rot.pass) != VK_SUCCESS) { vk_rot.pass = VK_NULL_HANDLE; return 0; }
    vk_rot.format = format;

    if (!vk_rot.set_layout) {
        VkDescriptorSetLayoutBinding binding = {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
        VkDescriptorSetLayoutCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = 1, .pBindings = &binding};
        if (vkCreateDescriptorSetLayout(vk.device, &ci, NULL, &vk_rot.set_layout) != VK_SUCCESS) {
            vk_rot.set_layout = VK_NULL_HANDLE;
            return 0;
        }
    }
    if (!vk_rot.layout) {
        VkPipelineLayoutCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 1, .pSetLayouts = &vk_rot.set_layout};
        if (vkCreatePipelineLayout(vk.device, &ci, NULL, &vk_rot.layout) != VK_SUCCESS) {
            vk_rot.layout = VK_NULL_HANDLE;
            return 0;
        }
    }
    if (!vk_rot.sampler) {
        VkSamplerCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
            .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
            .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
            .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 0.0f};
        if (vkCreateSampler(vk.device, &ci, NULL, &vk_rot.sampler) != VK_SUCCESS) {
            vk_rot.sampler = VK_NULL_HANDLE;
            return 0;
        }
    }
    if (!vk_rot.pool) {
        VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_FRAME_COUNT};
        VkDescriptorPoolCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = VK_FRAME_COUNT, .poolSizeCount = 1, .pPoolSizes = &size};
        if (vkCreateDescriptorPool(vk.device, &ci, NULL, &vk_rot.pool) != VK_SUCCESS) {
            vk_rot.pool = VK_NULL_HANDLE;
            return 0;
        }
        VkDescriptorSetLayout layouts[VK_FRAME_COUNT];
        for (unsigned i = 0; i < VK_FRAME_COUNT; ++i) layouts[i] = vk_rot.set_layout;
        VkDescriptorSetAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = vk_rot.pool, .descriptorSetCount = VK_FRAME_COUNT, .pSetLayouts = layouts};
        if (vkAllocateDescriptorSets(vk.device, &ai, vk_rot.sets) != VK_SUCCESS) {
            vkDestroyDescriptorPool(vk.device, vk_rot.pool, NULL);
            vk_rot.pool = VK_NULL_HANDLE;
            return 0;
        }
    }

    VkShaderModule vs = vk_rot_module(vk_rot_vs, sizeof vk_rot_vs), fs = vk_rot_module(vk_rot_fs, sizeof vk_rot_fs);
    int ok = vs && fs;
    for (int i = 0; ok && i < 2; ++i) {
        int32_t rot = i ? 270 : 90;
        VkSpecializationMapEntry entry = {0, 0, sizeof rot};
        VkSpecializationInfo spec = {1, &entry, sizeof rot, &rot};
        VkPipelineShaderStageCreateInfo stages[2] = {
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT,
             .module = vs, .pName = "main", .pSpecializationInfo = &spec},
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
             .module = fs, .pName = "main"}};
        VkPipelineVertexInputStateCreateInfo input = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo assembly = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        VkPipelineViewportStateCreateInfo viewport = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1, .scissorCount = 1};
        VkPipelineRasterizationStateCreateInfo raster = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
            .lineWidth = 1.0f};
        VkPipelineMultisampleStateCreateInfo multisample = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
        VkPipelineColorBlendAttachmentState blend = {.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
        VkPipelineColorBlendStateCreateInfo blending = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = 1, .pAttachments = &blend};
        VkDynamicState dynamic[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dynamics = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
            .dynamicStateCount = 2, .pDynamicStates = dynamic};
        VkGraphicsPipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .stageCount = 2, .pStages = stages, .pVertexInputState = &input, .pInputAssemblyState = &assembly,
            .pViewportState = &viewport, .pRasterizationState = &raster, .pMultisampleState = &multisample,
            .pColorBlendState = &blending, .pDynamicState = &dynamics, .layout = vk_rot.layout,
            .renderPass = vk_rot.pass, .subpass = 0};
        uint64_t start = vk_pipeline_now_ns();
        ok = vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &ci, NULL, &vk_rot.pipeline[i]) == VK_SUCCESS;
        vk_pipeline_created(vk_pipeline_now_ns() - start);
        if (!ok) vk_rot.pipeline[i] = VK_NULL_HANDLE;
    }
    if (vs) vkDestroyShaderModule(vk.device, vs, NULL);
    if (fs) vkDestroyShaderModule(vk.device, fs, NULL);
    return ok;
}

/* Swapchain images are already wrapped in views (vk.display[i].view). */
static int vk_rot_make_framebuffers(uint32_t count, VkExtent2D extent)
{
    vk_rot.framebuffers = calloc(count, sizeof *vk_rot.framebuffers);
    if (!vk_rot.framebuffers) return 0;
    vk_rot.framebuffer_count = count;
    for (uint32_t i = 0; i < count; ++i) {
        VkFramebufferCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = vk_rot.pass,
            .attachmentCount = 1, .pAttachments = &vk.display[i].view, .width = extent.width, .height = extent.height,
            .layers = 1};
        if (!vk.display[i].view || vkCreateFramebuffer(vk.device, &ci, NULL, &vk_rot.framebuffers[i]) != VK_SUCCESS) {
            vk_rot.framebuffers[i] = VK_NULL_HANDLE;
            return 0;
        }
    }
    return 1;
}

/* Rotated terminal draw of a landscape image into the acquired portrait swapchain image. The command
 * buffer is submitted right after, so the RHI's per-command-buffer binding caches are not disturbed. */
static void vk_rot_present(VkCommandBuffer cmd, vk_image *image, uint32_t index)
{
    int r270 = (vk_rot.transform == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR) ^ (vk_prerotate_mode() == 2);
    VkDescriptorSet set = vk_rot.sets[vk.index];
    VkDescriptorImageInfo info = {vk_rot.sampler, image->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0,
        .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &info};
    vkUpdateDescriptorSets(vk.device, 1, &write, 0, NULL);
    /* Letterbox in logical landscape coordinates, then map the rectangle into the portrait image:
     * ROTATE_90 sends logical (lx, ly) to (H - ly, lx), ROTATE_270 to (ly, W - lx). */
    uint32_t w = vk.extent.width, h = vk.extent.height;
    uint32_t iw = image->extent.width, ih = image->extent.height;
    uint32_t dw = w, dh = (uint32_t)((uint64_t)w * ih / iw);
    if (dh > h) { dh = h; dw = (uint32_t)((uint64_t)h * iw / ih); }
    if (!dw) dw = 1;
    if (!dh) dh = 1;
    uint32_t x = (w - dw) / 2, y = (h - dh) / 2;
    VkViewport vp = {.x = (float)(r270 ? y : h - y - dh), .y = (float)(r270 ? w - x - dw : x),
        .width = (float)dh, .height = (float)dw, .minDepth = 0.0f, .maxDepth = 1.0f};
    VkRect2D full = {{0, 0}, vk_rot.extent};
    VkClearValue black = {.color = {.float32 = {0, 0, 0, 1}}};
    VkRenderPassBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = vk_rot.pass,
        .framebuffer = vk_rot.framebuffers[index], .renderArea = full, .clearValueCount = 1, .pClearValues = &black};
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_rot.pipeline[r270]);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_rot.layout, 0, 1, &set, 0, NULL);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &full);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);
    if (!vk_rot.presents++)
        void_log("[vk] pre-rotated present: transform %u, mapping %d, image %ux%u -> swapchain %ux%u, viewport %.0f,%.0f %.0fx%.0f",
            (unsigned)vk_rot.transform, r270 ? 270 : 90, iw, ih, vk_rot.extent.width, vk_rot.extent.height,
            vp.x, vp.y, vp.width, vp.height);
}

/* Android returns SUBOPTIMAL while preTransform differs from the transform hint (for example after the
 * device was turned by 180 degrees). Check at most once a second and rebuild when the wanted transform changed. */
static void vk_rot_follow(void)
{
    if (vk_rot.unavailable || !vk_prerotate_mode() || !vk.surface) return;
    uint64_t now = void_perf_now_ns();
    if (vk_rot.checked_ns && now - vk_rot.checked_ns < UINT64_C(1000000000)) return;
    vk_rot.checked_ns = now;
    VkSurfaceCapabilitiesKHR caps;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.physical, vk.surface, &caps) != VK_SUCCESS) return;
    VkSurfaceTransformFlagBitsKHR want = vk_rot_wanted(&caps);
    if (want == vk_rot.transform) return;
    void_log("[vk] surface transform %u (swapchain %u): rebuilding the swapchain",
        (unsigned)caps.currentTransform, (unsigned)vk_rot.transform);
    vk.rebuild_swapchain = 1;
}
