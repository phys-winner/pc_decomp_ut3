typedef struct {
    VkImage handle;
    vk_allocation storage;
    VkImageView view, srgb;
    VkImageView *attachments;
    VkFormat format, srgb_format;
    VkImageLayout layout;
    VkImageAspectFlags aspect;
    VkExtent3D extent;
    uint32_t levels, layers;
    VkSampleCountFlagBits samples;
    int discard_contents; /* D3DSWAPEFFECT_DISCARD after a successful Present, until first use */
} vk_image;

typedef struct { vk_image *image; uint32_t level, layer; int srgb; } vk_attachment;
typedef struct {
    vk_attachment color[4], depth;
    uint32_t width, height;
} vk_targets;
typedef struct {
    VkFormat color[4], depth;
    VkSampleCountFlagBits samples;
} vk_targets_key;

typedef struct vk_render_pass {
    struct vk_render_pass *next;
    vk_targets_key key;
    uint32_t clear_mask; /* clear/load-discard/store-discard masks; aspects 0..3 color, 4 depth, 5 stencil */
    VkRenderPass handle;
} vk_render_pass;

typedef struct vk_framebuffer {
    struct vk_framebuffer *next;
    VkRenderPass pass;
    VkImageView views[5];
    uint32_t width, height, count;
    VkFramebuffer handle;
} vk_framebuffer;

static vk_render_pass *vk_passes;
static vk_framebuffer *vk_framebuffers;
static vk_targets vk_bound_targets;
static vk_targets_key vk_bound_key;
static VkRenderPass vk_bound_pass;
static VkFramebuffer vk_bound_framebuffer;
static int vk_pass_open;
/* Bit 1: this pass has a plain draw. Bit 2: this pass has an occlusion-query draw. */
static unsigned vk_pass_draws;
static uint32_t vk_pending_clear;
/* Op variants are render-pass compatible: clear bits 0..5, undefined loads
 * 8..13, proven-dead stores 16..21. Pipeline/framebuffer keys stay unchanged. */
enum { VK_LOAD_DISCARD_SHIFT = 8, VK_STORE_DISCARD_SHIFT = 16 };
static uint32_t vk_pending_discard_load, vk_pending_discard_store;
static VkClearValue vk_pending_values[6];
static void (*vk_end_queries)(void);
static int (*vk_direct_target)(vk_attachment);
static void (*vk_direct_release)(vk_image *, int);
static void vk_open_pass(void);
/* Only draw preparation/whole clears can submit here. Transfers and WSI may
 * retain command-buffer-local resources and must never advance the slot. */
static int vk_between_draws;
static void (*vk_after_pass_end)(enum vk_pass_break);
static uint32_t vk_early_submits_frame;
static uint64_t vk_early_submits, vk_last_early_submits;

static void vk_end_pass_reason(enum vk_pass_break reason)
{
    if (!vk_bound_pass) return;
    /* A clear recorded before any draw still has to run, as the pass's load op. */
    if (!vk_pass_open && vk_pending_clear) vk_open_pass();
    int ended = vk_pass_open;
    if (vk_pass_open) {
        if (vk_end_queries) vk_end_queries();
        vkCmdEndRenderPass(vk_current()->commands);
        ++vk.work.pass_ends[reason];
    }
    vk_bound_pass = VK_NULL_HANDLE;
    vk_bound_framebuffer = VK_NULL_HANDLE;
    vk_pass_open = 0;
    vk_pending_clear = 0;
    vk_pending_discard_load = vk_pending_discard_store = 0;
    if (ended && vk_between_draws && vk_after_pass_end) vk_after_pass_end(reason);
}

static void vk_end_pass(void) { vk_end_pass_reason(VK_BREAK_OTHER); }

static VkImageView vk_view(vk_image *image, VkFormat format, VkImageViewType kind,
                          VkImageAspectFlags aspect, VkComponentMapping swizzle,
                          uint32_t level, uint32_t levels, uint32_t layer, uint32_t layers)
{
    VkImageView result = VK_NULL_HANDLE;
    VkImageViewCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = image->handle,
        .viewType = kind, .format = format, .components = swizzle,
        .subresourceRange = {aspect, level, levels, layer, layers}};
    if (vkCreateImageView(vk.device, &ci, NULL, &result) != VK_SUCCESS) return VK_NULL_HANDLE;
    return result;
}

static void vk_dispose_image(void *object)
{
    vk_image *image = object;
    if (image->attachments)
        for (uint32_t i = 0; i < image->layers * image->levels * (image->srgb_format ? 2u : 1u); ++i)
            if (image->attachments[i]) vkDestroyImageView(vk.device, image->attachments[i], NULL);
    free(image->attachments);
    if (image->srgb) vkDestroyImageView(vk.device, image->srgb, NULL);
    if (image->view) vkDestroyImageView(vk.device, image->view, NULL);
    if (image->handle) vkDestroyImage(vk.device, image->handle, NULL);
    vk_release(&image->storage);
    free(image);
}

static vk_image *vk_make_image(VkFormat format, VkFormat srgb, VkImageAspectFlags aspect,
                               VkExtent3D extent, uint32_t levels, uint32_t layers, int volume,
                               VkSampleCountFlagBits samples, VkImageUsageFlags usage, VkComponentMapping components)
{
    /* D3D caps and GLES advertise single sampling only. Do not silently build
     * incompatible explicit multisample images behind those capabilities. */
    if (samples != VK_SAMPLE_COUNT_1_BIT) return NULL;
    vk_image *image = calloc(1, sizeof *image);
    if (!image) return NULL;
    *image = (vk_image){.format = format, .srgb_format = srgb, .extent = extent, .levels = levels, .layers = layers,
                        .samples = samples, .aspect = aspect};
    VkImageCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .format = format, .extent = extent,
        .imageType = volume ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D, .mipLevels = levels, .arrayLayers = layers,
        .samples = samples, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage,
        .flags = (layers == 6 ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0) |
                 (srgb != VK_FORMAT_UNDEFINED ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0)};
    if (vkCreateImage(vk.device, &ci, NULL, &image->handle) != VK_SUCCESS) goto bad;
    VkImageMemoryRequirementsInfo2 ri = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_REQUIREMENTS_INFO_2,
        .image = image->handle};
    VkMemoryDedicatedRequirements dedicated = {.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
    VkMemoryRequirements2 req = {.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2, .pNext = &dedicated};
    if (vk_core11) vkGetImageMemoryRequirements2(vk.device, &ri, &req);
    else vkGetImageMemoryRequirements(vk.device, image->handle, &req.memoryRequirements);
    VkMemoryDedicatedAllocateInfo object = {.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .image = image->handle};
    if (!vk_alloc(&req.memoryRequirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, vk_core11 ? &object : NULL,
            dedicated.requiresDedicatedAllocation, &image->storage) ||
        vkBindImageMemory(vk.device, image->handle, image->storage.block->memory, image->storage.offset) != VK_SUCCESS)
        goto bad;
    if (usage & VK_IMAGE_USAGE_SAMPLED_BIT) {
        VkImageViewType kind = volume ? VK_IMAGE_VIEW_TYPE_3D : layers == 6 ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D;
        VkImageAspectFlags sample = aspect & VK_IMAGE_ASPECT_DEPTH_BIT ? VK_IMAGE_ASPECT_DEPTH_BIT : aspect;
        image->view = vk_view(image, format, kind, sample, components, 0, levels, 0, layers);
        if (!image->view) goto bad;
        if (srgb != VK_FORMAT_UNDEFINED) {
            image->srgb = vk_view(image, srgb, kind, sample, components, 0, levels, 0, layers);
            if (!image->srgb) goto bad;
        }
    }
    if (usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) {
        image->attachments = calloc((size_t)levels * layers * (srgb ? 2u : 1u), sizeof *image->attachments);
        if (!image->attachments) goto bad;
    }
    return image;
bad:
    vk_dispose_image(image);
    return NULL;
}

static void vk_image_access(VkImageLayout layout, VkAccessFlags *access, VkPipelineStageFlags *stage)
{
    switch (layout) {
    case VK_IMAGE_LAYOUT_UNDEFINED:
        *access = 0; *stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT; break;
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        *access = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        *stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT; break;
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
        *access = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        *stage = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT; break;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        *access = VK_ACCESS_SHADER_READ_BIT;
        *stage = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT; break;
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        *access = VK_ACCESS_TRANSFER_READ_BIT; *stage = VK_PIPELINE_STAGE_TRANSFER_BIT; break;
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
        *access = VK_ACCESS_TRANSFER_WRITE_BIT; *stage = VK_PIPELINE_STAGE_TRANSFER_BIT; break;
    case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
        *access = 0; *stage = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT; break;
    default:
        *access = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT; *stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT; break;
    }
}

static void vk_image_barrier(VkCommandBuffer cmd, VkImage image, VkImageSubresourceRange range,
                             VkImageLayout before, VkImageLayout after)
{
    VkPipelineStageFlags src, dst;
    VkImageMemoryBarrier barrier = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .oldLayout = before, .newLayout = after, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = image, .subresourceRange = range};
    vk_image_access(before, &barrier.srcAccessMask, &src);
    vk_image_access(after, &barrier.dstAccessMask, &dst);
    vkCmdPipelineBarrier(cmd, src, dst, 0, 0, NULL, 0, NULL, 1, &barrier);
}

static void vk_transition(vk_image *image, VkImageLayout layout)
{
    if (layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL && vk_direct_release)
        vk_direct_release(image, 1);
    /* Even an access needing no layout change makes the old contents live. */
    image->discard_contents = 0;
    if (image->layout == layout) return;
    if (vk.gpu_profile && vk_bound_pass) ++vk.work.layout_breaks;
    vk_end_pass_reason(VK_BREAK_UPLOAD_TRANSITION);
    VkImageSubresourceRange range = {image->aspect, 0, image->levels, 0, image->layers};
    vk_image_barrier(vk_begin(), image->handle, range, image->layout, layout);
    image->layout = layout;
}

static VkImageView vk_attachment_view(vk_attachment attachment)
{
    vk_image *image = attachment.image;
    uint32_t index = attachment.layer * image->levels + attachment.level;
    if (attachment.srgb) index += image->layers * image->levels;
    VkImageView *slot = &image->attachments[index];
    if (!*slot)
        *slot = vk_view(image, attachment.srgb ? image->srgb_format : image->format, VK_IMAGE_VIEW_TYPE_2D, image->aspect,
            (VkComponentMapping){0}, attachment.level, 1, attachment.layer, 1);
    if (!*slot) void_fatal("Vulkan attachment view unavailable");
    return *slot;
}

static VkAttachmentLoadOp vk_load_op(uint32_t ops, unsigned bit)
{
    if (ops & (1u << bit)) return VK_ATTACHMENT_LOAD_OP_CLEAR;
    return ops & (1u << (bit + VK_LOAD_DISCARD_SHIFT)) ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_LOAD;
}

static VkAttachmentStoreOp vk_store_op(uint32_t ops, unsigned bit)
{
    return ops & (1u << (bit + VK_STORE_DISCARD_SHIFT)) ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
}

static int vk_stencil_format(VkFormat format)
{
    return format == VK_FORMAT_D16_UNORM_S8_UINT || format == VK_FORMAT_D24_UNORM_S8_UINT ||
        format == VK_FORMAT_D32_SFLOAT_S8_UINT;
}

static VkRenderPass vk_pass(const vk_targets_key *key, uint32_t clear_mask)
{
    for (vk_render_pass *p = vk_passes; p; p = p->next)
        if (p->clear_mask == clear_mask && !memcmp(&p->key, key, sizeof *key)) return p->handle;
    VkAttachmentDescription descriptions[5];
    VkAttachmentReference colors[4], depth = {VK_ATTACHMENT_UNUSED, VK_IMAGE_LAYOUT_UNDEFINED};
    uint32_t active = 0, color_slots = 0;
    for (uint32_t i = 0; i < 4; ++i) {
        colors[i] = (VkAttachmentReference){VK_ATTACHMENT_UNUSED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        if (key->color[i] == VK_FORMAT_UNDEFINED) continue;
        colors[i].attachment = active;
        color_slots = i + 1;
        descriptions[active++] = (VkAttachmentDescription){.format = key->color[i], .samples = key->samples,
            .loadOp = vk_load_op(clear_mask, i),
            .storeOp = vk_store_op(clear_mask, i),
            .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = colors[i].layout, .finalLayout = colors[i].layout};
    }
    if (key->depth != VK_FORMAT_UNDEFINED) {
        depth = (VkAttachmentReference){active, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        descriptions[active++] = (VkAttachmentDescription){.format = key->depth, .samples = key->samples,
            .loadOp = vk_load_op(clear_mask, 4),
            .storeOp = vk_store_op(clear_mask, 4),
            .stencilLoadOp = vk_stencil_format(key->depth) ? vk_load_op(clear_mask, 5) : VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = vk_stencil_format(key->depth) ? vk_store_op(clear_mask, 5) : VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout = depth.layout, .finalLayout = depth.layout};
    }
    VkSubpassDescription subpass = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .colorAttachmentCount = color_slots, .pColorAttachments = colors, .pDepthStencilAttachment = &depth};
    const VkPipelineStageFlags attachments = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    VkSubpassDependency boundary = {.srcSubpass = VK_SUBPASS_EXTERNAL, .dstSubpass = 0,
        .srcStageMask = attachments, .dstStageMask = attachments,
        .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                         VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT};
    VkRenderPassCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
        .attachmentCount = active, .pAttachments = descriptions, .subpassCount = 1, .pSubpasses = &subpass,
        .dependencyCount = 1, .pDependencies = &boundary};
    vk_render_pass *p = calloc(1, sizeof *p);
    if (!p) void_fatal("Vulkan render pass cache exhausted host memory");
    vk_require(vkCreateRenderPass(vk.device, &ci, NULL, &p->handle), "create render pass");
    p->key = *key;
    p->clear_mask = clear_mask;
    p->next = vk_passes;
    vk_passes = p;
    return p->handle;
}

static VkFramebuffer vk_framebuffer_for(VkRenderPass pass, const VkImageView *views, uint32_t count,
                                         uint32_t width, uint32_t height)
{
    for (vk_framebuffer *f = vk_framebuffers; f; f = f->next)
        if (f->pass == pass && f->count == count && f->width == width && f->height == height &&
            !memcmp(f->views, views, count * sizeof *views)) return f->handle;
    vk_framebuffer *f = calloc(1, sizeof *f);
    if (!f) void_fatal("Vulkan framebuffer cache exhausted host memory");
    VkFramebufferCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
        .renderPass = pass, .attachmentCount = count, .pAttachments = views, .width = width, .height = height, .layers = 1};
    vk_require(vkCreateFramebuffer(vk.device, &ci, NULL, &f->handle), "create framebuffer");
    f->pass = pass;
    f->width = width;
    f->height = height;
    f->count = count;
    memcpy(f->views, views, count * sizeof *views);
    f->next = vk_framebuffers;
    vk_framebuffers = f;
    return f->handle;
}

static void vk_dispose_framebuffer(void *object)
{
    vk_framebuffer *f = object;
    vkDestroyFramebuffer(vk.device, f->handle, NULL);
    free(f);
}

static void vk_remove_image(vk_image *image)
{
    if (!image) return;
    if (vk_direct_release) vk_direct_release(image, 0);
    vk_end_pass();
    vk_defer(vk_dispose_image, image);
    vk_framebuffer **at = &vk_framebuffers;
    while (*at) {
        vk_framebuffer *f = *at;
        int matches = 0;
        if (image->attachments)
            for (uint32_t i = 0; i < image->layers * image->levels * (image->srgb_format ? 2u : 1u); ++i)
                for (uint32_t j = 0; j < f->count; ++j)
                    matches |= image->attachments[i] == f->views[j];
        if (matches) { *at = f->next; vk_defer(vk_dispose_framebuffer, f); }
        else at = &f->next;
    }
}

static int vk_attachment_same(vk_attachment a, vk_attachment b)
{
    return a.image == b.image && a.level == b.level && a.layer == b.layer && a.srgb == b.srgb;
}

static int vk_same_targets(const vk_targets *a, const vk_targets *b)
{
    if (a->width != b->width || a->height != b->height || !vk_attachment_same(a->depth, b->depth)) return 0;
    for (unsigned i = 0; i < 4; ++i)
        if (!vk_attachment_same(a->color[i], b->color[i])) return 0;
    return 1;
}

/* A native clear has no sampled inputs. Retain an unused physical depth view
 * only while the exact colour views and extent continue the current pass.
 * Logical clear aspects were selected before this helper and stay unchanged. */
static int vk_retain_clear_depth(vk_targets *target, int enabled)
{
    if (!enabled || target->depth.image || !vk_bound_pass) return 0;
    if (!target->width || !target->height || target->width != vk_bound_targets.width ||
        target->height != vk_bound_targets.height) return 0;
    vk_attachment depth = vk_bound_targets.depth;
    if (!depth.image || depth.image->layout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL ||
        (depth.image->extent.width >> depth.level) < target->width ||
        (depth.image->extent.height >> depth.level) < target->height) return 0;
    int colors = 0;
    for (unsigned i = 0; i < 4; ++i) {
        if (!vk_attachment_same(target->color[i], vk_bound_targets.color[i])) return 0;
        if (target->color[i].image) {
            if (target->color[i].image->samples != depth.image->samples) return 0;
            colors = 1;
        }
    }
    if (!colors) return 0;
    target->depth = depth;
    return 1;
}

static int vk_supported_targets(const vk_targets *target)
{
    for (unsigned i = 0; i < 5; ++i) {
        vk_image *image = i == 4 ? target->depth.image : target->color[i].image;
        if (image && image->samples != VK_SAMPLE_COUNT_1_BIT) return 0;
    }
    return 1;
}

/* Cold QA lookup: no transitions, attachment views, target switches or commands. */
static VkRenderPass vk_shadow_pass(const vk_targets *target)
{
    if (!vk_supported_targets(target) || !target->width || !target->height) return VK_NULL_HANDLE;
    vk_targets_key key = {.samples = VK_SAMPLE_COUNT_1_BIT};
    int active = 0;
    for (unsigned i = 0; i < 4; ++i) if (target->color[i].image) {
        key.color[i] = target->color[i].srgb ? target->color[i].image->srgb_format : target->color[i].image->format;
        active = 1;
    }
    if (target->depth.image) { key.depth = target->depth.image->format; active = 1; }
    return active ? vk_pass(&key, 0) : VK_NULL_HANDLE;
}

static int vk_target_views(const vk_targets *target, VkImageView views[5], uint32_t *count, vk_targets_key *key)
{
    *count = 0;
    *key = (vk_targets_key){0};
    if (!vk_supported_targets(target)) return 0;
    for (unsigned i = 0; i < 4; ++i) if (target->color[i].image) {
        vk_image *image = target->color[i].image;
        if (target->color[i].srgb && vk_direct_release) vk_direct_release(image, 1);
        vk_transition(image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        key->color[i] = target->color[i].srgb ? image->srgb_format : image->format;
        key->samples = image->samples;
        views[(*count)++] = vk_attachment_view(target->color[i]);
    }
    if (target->depth.image) {
        vk_image *image = target->depth.image;
        vk_transition(image, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
        key->depth = image->format;
        key->samples = image->samples;
        views[(*count)++] = vk_attachment_view(target->depth);
    }
    return *count && target->width && target->height;
}

/* Bind without beginning. Transitions run before the new bound state is stored, so vk_end_pass inside
 * vk_transition cannot flush a clear that belongs to this target. */
static void vk_bind_targets(const vk_targets *target)
{
    /* A DISCARD backbuffer's first use needs no previous pixels, including
     * fullscreen shader draws for which opaque coverage cannot be inferred. */
    if (vk_direct_target && target->color[0].image && target->color[0].image->discard_contents)
        vk_direct_target(target->color[0]);
    if (vk_bound_pass && vk_same_targets(&vk_bound_targets, target)) return;
    if (!vk_supported_targets(target)) return;
    /* A simultaneous colour/extent and depth change belongs to colour. */
    enum vk_pass_break reason = VK_BREAK_DEPTH;
    if (vk_bound_targets.width != target->width || vk_bound_targets.height != target->height)
        reason = VK_BREAK_COLOR;
    for (unsigned i = 0; i < 4; ++i)
        if (!vk_attachment_same(vk_bound_targets.color[i], target->color[i])) reason = VK_BREAK_COLOR;
    vk_end_pass_reason(reason);
    uint32_t undefined = 0;
    for (unsigned i = 0; i < 4; ++i)
        if (target->color[i].image && (target->color[i].image->layout == VK_IMAGE_LAYOUT_UNDEFINED ||
            target->color[i].image->discard_contents))
            undefined |= 1u << i;
    if (target->depth.image && (target->depth.image->layout == VK_IMAGE_LAYOUT_UNDEFINED ||
        target->depth.image->discard_contents)) undefined |= 3u << 4;
    VkImageView views[5];
    uint32_t count = 0;
    vk_targets_key key = {0};
    if (!vk_target_views(target, views, &count, &key)) return;
    /* Framebuffers and pipelines stay on the load-everything pass. Begin uses a compatible clear variant. */
    VkRenderPass pass = vk_pass(&key, 0);
    vk_bound_framebuffer = vk_framebuffer_for(pass, views, count, target->width, target->height);
    vk_bound_key = key;
    vk_bound_pass = pass;
    vk_bound_targets = *target;
    vk_pass_open = 0;
    vk_pending_clear = 0;
    vk_pending_discard_load = undefined;
    vk_pending_discard_store = 0;
}

static void vk_count_attachment_ops(uint32_t ops, unsigned bit)
{
    VkAttachmentLoadOp load = vk_load_op(ops, bit);
    vk.work.loads += load == VK_ATTACHMENT_LOAD_OP_LOAD;
    vk.work.clears += load == VK_ATTACHMENT_LOAD_OP_CLEAR;
    vk.work.load_discards += load == VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    vk.work.stores += vk_store_op(ops, bit) == VK_ATTACHMENT_STORE_OP_STORE;
    vk.work.store_discards += vk_store_op(ops, bit) == VK_ATTACHMENT_STORE_OP_DONT_CARE;
}

static void vk_open_pass(void)
{
    if (!vk_bound_pass || vk_pass_open) return;
    VkClearValue clears[5];
    uint32_t count = 0;
    for (uint32_t i = 0; i < 4; ++i) {
        if (vk_bound_key.color[i] == VK_FORMAT_UNDEFINED) continue;
        clears[count++] = vk_pending_clear & (1u << i) ? vk_pending_values[i] : (VkClearValue){0};
    }
    if (vk_bound_key.depth != VK_FORMAT_UNDEFINED) {
        VkClearValue ds = {0};
        if (vk_pending_clear & (1u << 4)) ds.depthStencil.depth = vk_pending_values[4].depthStencil.depth;
        if (vk_pending_clear & (1u << 5)) ds.depthStencil.stencil = vk_pending_values[5].depthStencil.stencil;
        clears[count++] = ds;
    }
    uint32_t ops = vk_pending_clear | (vk_pending_discard_load << VK_LOAD_DISCARD_SHIFT) |
        (vk_pending_discard_store << VK_STORE_DISCARD_SHIFT);
    VkRenderPass pass = vk_pass(&vk_bound_key, ops);
    VkRenderPassBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass,
        .framebuffer = vk_bound_framebuffer,
        .renderArea = {{0, 0}, {vk_bound_targets.width, vk_bound_targets.height}},
        .clearValueCount = count, .pClearValues = clears};
    vkCmdBeginRenderPass(vk_begin(), &bi, VK_SUBPASS_CONTENTS_INLINE);
    for (unsigned i = 0; i < 4; ++i)
        if (vk_bound_key.color[i] != VK_FORMAT_UNDEFINED) vk_count_attachment_ops(ops, i);
    if (vk_bound_key.depth != VK_FORMAT_UNDEFINED) {
        vk_count_attachment_ops(ops, 4);
        if (vk_stencil_format(vk_bound_key.depth)) vk_count_attachment_ops(ops, 5);
    }
    ++vk.work.passes;
    vk_pass_open = 1;
    vk_pass_draws = 0;
    vk_pending_clear = 0;
}

static VkRenderPass vk_begin_pass(const vk_targets *target)
{
    vk_bind_targets(target);
    if (!vk_bound_pass || !vk_same_targets(&vk_bound_targets, target)) return VK_NULL_HANDLE;
    vk_open_pass();
    return vk_bound_pass;
}

/* Returns 0 when the pass is already open: the caller records vkCmdClearAttachments. */
static int vk_clear_whole(const vk_targets *t, uint32_t mask, const VkClearValue values[6])
{
    if ((mask & 1u) && vk_direct_target) vk_direct_target(t->color[0]);
    if (vk_bound_pass && vk_pass_open && vk_same_targets(&vk_bound_targets, t)) return 0;
    if (!(vk_bound_pass && vk_same_targets(&vk_bound_targets, t))) {
        vk_between_draws = 1;
        vk_bind_targets(t);
        vk_between_draws = 0;
        if (!vk_bound_pass || !vk_same_targets(&vk_bound_targets, t)) return 0;
    }
    for (uint32_t bit = 0; bit < 6; ++bit)
        if (mask & (1u << bit)) {
            vk_pending_clear |= 1u << bit;
            vk_pending_values[bit] = values[bit];
        }
    return 1;
}

/* Only an unopened terminal clear can change its stores on Vulkan 1.0.
 * Open passes and depth reused by earlier/later passes retain STORE. */
static void vk_end_frame_pass(vk_image *discard_depth)
{
    if (!vk_pass_open && vk_pending_clear && discard_depth && vk_bound_targets.depth.image == discard_depth)
        vk_pending_discard_store = 3u << 4;
    vk_end_pass_reason(VK_BREAK_PRESENT);
}

static void vk_targets_destroy(void)
{
    while (vk_framebuffers) {
        vk_framebuffer *f = vk_framebuffers;
        vk_framebuffers = f->next;
        vk_dispose_framebuffer(f);
    }
    while (vk_passes) {
        vk_render_pass *p = vk_passes;
        vk_passes = p->next;
        vkDestroyRenderPass(vk.device, p->handle, NULL);
        free(p);
    }
}
