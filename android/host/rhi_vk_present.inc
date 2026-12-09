/* Separate WSI waits: queueBuffer backpressure must not masquerade as acquire. */
static uint64_t vk_acquire_wait_ns, vk_present_wait_ns;
static vk_image *vk_direct_candidate, *vk_direct_image;
static vk_image vk_direct_saved;
static uint32_t vk_acquired_index;
static int vk_has_acquired;

#include "rhi_vk_prerotate.inc"

static uint32_t vk_swapchain_images(const VkSurfaceCapabilitiesKHR *caps)
{
    /* FIFO triple buffering avoids the old Mali MAILBOX/queueBuffer policy.
     * UT3_VK_IMAGES=2 permits a controlled double-buffer comparison. */
    const char *choice = getenv("UT3_VK_IMAGES");
    uint32_t count = choice && !strcmp(choice, "2") ? 2u : 3u;
    if (count < caps->minImageCount) count = caps->minImageCount;
    if (caps->maxImageCount && count > caps->maxImageCount) count = caps->maxImageCount;
    return count;
}

static int vk_acquire_image(void)
{
    if (vk_has_acquired) return 1;
    if (!vk.swapchain || vk.rebuild_swapchain) return 0;
    vk_begin(); /* recycle an old slot before borrowing its acquire semaphore */
    uint64_t start = void_perf_now_ns();
    VkSemaphore acquired = vk_current()->acquired;
    VkResult result = vkAcquireNextImageKHR(vk.device, vk.swapchain, UINT64_MAX,
        acquired, VK_NULL_HANDLE, &vk_acquired_index);
    vk_acquire_wait_ns += void_perf_now_ns() - start;
    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_ERROR_SURFACE_LOST_KHR) {
        vk.rebuild_swapchain = 1;
        return 0;
    }
    if (result != VK_SUBOPTIMAL_KHR) vk_require(result, "acquire present image");
    vk.acquire_wait = acquired;
    vk_has_acquired = 1;
    return 1;
}

/* Restore ownership before any sRGB/sample use, removal or swapchain rebuild.
 * Copies/readback while attached use the acquired image directly. */
static void vk_release_direct(vk_image *image, int preserve)
{
    if (!preserve && image == vk_direct_candidate) vk_direct_candidate = NULL;
    if (!image || image != vk_direct_image) return;
    vk_end_pass();
    if (preserve) {
        vk_transition(image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        vk_transition(&vk_direct_saved, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageCopy copy = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .extent = image->extent};
        vkCmdCopyImage(vk_begin(), image->handle, image->layout,
            vk_direct_saved.handle, vk_direct_saved.layout, 1, &copy);
    }
    *image = vk_direct_saved;
    vk_direct_image = NULL;
}

static int vk_try_direct(vk_attachment target)
{
    vk_image *image = target.image;
    if (image && image == vk_direct_image) return !target.srgb;
    if (!image || image != vk_direct_candidate || target.srgb || target.level || target.layer ||
        !vk.direct_supported || image->format != vk.display_format ||
        image->extent.width != vk.extent.width || image->extent.height != vk.extent.height ||
        image->extent.depth != 1 || image->levels != 1 || image->layers != 1 ||
        image->samples != VK_SAMPLE_COUNT_1_BIT || image->aspect != VK_IMAGE_ASPECT_COLOR_BIT)
        return 0;
    vk_end_pass();
    if (!vk_acquire_image()) return 0;
    vk_direct_saved = *image;
    /* Never destroy these borrowed handles through vk_dispose_image. */
    image->handle = vk.display[vk_acquired_index].image;
    image->attachments = &vk.display[vk_acquired_index].view;
    image->view = image->srgb = VK_NULL_HANDLE;
    image->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    vk_direct_image = image;
    return 1;
}

/* Called after the queue is idle, before destroying borrowed swapchain views. */
static void vk_drop_display_targets(void)
{
    vk_release_direct(vk_direct_image, 0);
    vk_rot_drop_framebuffers();
    vk_has_acquired = 0;
    vk.acquire_wait = VK_NULL_HANDLE;
    vk_framebuffer **at = &vk_framebuffers;
    while (*at) {
        vk_framebuffer *f = *at;
        int borrowed = 0;
        for (uint32_t i = 0; i < vk.image_count; ++i)
            for (uint32_t j = 0; j < f->count; ++j)
                borrowed |= vk.display[i].view && f->views[j] == vk.display[i].view;
        if (borrowed) { *at = f->next; vk_dispose_framebuffer(f); }
        else at = &f->next;
    }
}

static int vk_make_swapchain(int vsync)
{
    VkSurfaceCapabilitiesKHR caps;
    if (!vk.surface || vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.physical, vk.surface, &caps) != VK_SUCCESS ||
        !(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
        !(caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)) return 0;
    uint32_t count = 0;
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(vk.physical, vk.surface, &count, NULL) != VK_SUCCESS || !count) return 0;
    VkSurfaceFormatKHR *formats = malloc(count * sizeof *formats);
    if (!formats) return 0;
    VkSurfaceFormatKHR format = {VK_FORMAT_UNDEFINED, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    if (vkGetPhysicalDeviceSurfaceFormatsKHR(vk.physical, vk.surface, &count, formats) == VK_SUCCESS)
        for (uint32_t i = 0; i < count; ++i) {
            VkFormat f = formats[i].format == VK_FORMAT_UNDEFINED ? VK_FORMAT_R8G8B8A8_UNORM : formats[i].format;
            if (f != VK_FORMAT_R8G8B8A8_UNORM && f != VK_FORMAT_B8G8R8A8_UNORM) continue;
            VkFormatProperties info;
            vkGetPhysicalDeviceFormatProperties(vk.physical, f, &info);
            if (!(info.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT)) continue;
            format = (VkSurfaceFormatKHR){f, formats[i].colorSpace};
            if (f == VK_FORMAT_R8G8B8A8_UNORM) break;
        }
    free(formats);
    if (format.format == VK_FORMAT_UNDEFINED) return 0;
    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX || !extent.width || !extent.height) return 0;

    VkPresentModeKHR present = VK_PRESENT_MODE_FIFO_KHR;
    int legacy_mali = vk.props.vendorID == 0x13b5 && vk.props.apiVersion < VK_API_VERSION_1_1;
    if (!vsync && !legacy_mali && vkGetPhysicalDeviceSurfacePresentModesKHR(vk.physical, vk.surface, &count, NULL) == VK_SUCCESS && count) {
        VkPresentModeKHR *modes = malloc(count * sizeof *modes);
        if (modes && vkGetPhysicalDeviceSurfacePresentModesKHR(vk.physical, vk.surface, &count, modes) == VK_SUCCESS)
            for (uint32_t i = 0; i < count; ++i) {
                if (modes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) present = modes[i];
                if (modes[i] == VK_PRESENT_MODE_MAILBOX_KHR) { present = modes[i]; break; }
            }
        free(modes);
    }
    uint32_t images = vk_swapchain_images(&caps);
    VkImageUsageFlags direct_usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkFormatProperties info;
    vkGetPhysicalDeviceFormatProperties(vk.physical, format.format, &info);
    int direct = (caps.supportedUsageFlags & direct_usage) == direct_usage &&
        (info.optimalTilingFeatures & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT);
    VkCompositeAlphaFlagBitsKHR alpha = caps.supportedCompositeAlpha & (~caps.supportedCompositeAlpha + 1u);
    if (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    /* Pre-rotation draws into the swapchain image: it needs the colour-attachment usage of direct rendering. */
    VkSurfaceTransformFlagBitsKHR transform = vk_rot_wanted(&caps);
    vk_rot.unavailable = 0;
    if (transform != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR && (!direct || !vk_rot_objects(format.format))) {
        transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
        vk_rot.unavailable = 1;
    }
    VkExtent2D image_extent = transform == VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR ? extent :
        (VkExtent2D){extent.height, extent.width};
    VkSwapchainCreateInfoKHR ci = {.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, .surface = vk.surface,
        .minImageCount = images, .imageFormat = format.format, .imageColorSpace = format.colorSpace,
        .imageExtent = image_extent, .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | (direct ? direct_usage : 0),
        .preTransform = transform, .compositeAlpha = alpha, .presentMode = present, .clipped = VK_TRUE};
    VkResult created = vkCreateSwapchainKHR(vk.device, &ci, NULL, &vk.swapchain);
    if (created == VK_ERROR_DEVICE_LOST) vk_require(created, "create swapchain");
    if (created != VK_SUCCESS) {
        /* A driver may reject the optional usage combination; keep the transfer path. */
        ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        direct = 0;
        if (transform != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) {
            transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
            vk_rot.unavailable = 1;
        }
        ci.preTransform = transform;
        image_extent = ci.imageExtent = extent;
        created = vkCreateSwapchainKHR(vk.device, &ci, NULL, &vk.swapchain);
        if (created == VK_ERROR_DEVICE_LOST) vk_require(created, "create transfer swapchain");
        if (created != VK_SUCCESS) return 0;
    }
    VkImage *list = NULL;
    if (vkGetSwapchainImagesKHR(vk.device, vk.swapchain, &count, NULL) != VK_SUCCESS || !count ||
        !(list = malloc(count * sizeof *list)) ||
        vkGetSwapchainImagesKHR(vk.device, vk.swapchain, &count, list) != VK_SUCCESS) goto fail;
    vk.display = calloc(count, sizeof *vk.display);
    if (!vk.display) goto fail;
    vk.image_count = count;
    VkSemaphoreCreateInfo sem = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (uint32_t i = 0; i < count; ++i) {
        vk.display[i].image = list[i];
        if (vkCreateSemaphore(vk.device, &sem, NULL, &vk.display[i].ready) != VK_SUCCESS) goto fail;
        if (direct) {
            VkImageViewCreateInfo view = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = list[i], .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format.format,
                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
            if (vkCreateImageView(vk.device, &view, NULL, &vk.display[i].view) != VK_SUCCESS) direct = 0;
        }
    }
    free(list);
    list = NULL;
    if (transform != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR && (!direct || !vk_rot_make_framebuffers(count, image_extent)))
        goto fail;
    vk.extent = extent; /* logical (landscape) size; the images are image_extent */
    vk.display_format = format.format;
    vk.direct_supported = direct && transform == VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    vk_rot.transform = transform;
    vk_rot.extent = image_extent;
    vk_rot.checked_ns = 0;
    vk.drop_display = vk_drop_display_targets;
    vk_direct_target = vk_try_direct;
    vk_direct_release = vk_release_direct;
    vk.rebuild_swapchain = 0;
    void_log("[vk] swapchain %u images (asked %u, surface min %u max %u), present mode %d, vsync %d, direct %d, "
        "transform %u (surface %u, supported 0x%x), images %ux%u, logical %ux%u",
        count, images, caps.minImageCount, caps.maxImageCount, (int)present, vsync, vk.direct_supported,
        (unsigned)transform, (unsigned)caps.currentTransform, (unsigned)caps.supportedTransforms,
        image_extent.width, image_extent.height, extent.width, extent.height);
    return 1;
fail:
    free(list);
    vk_rot_drop_framebuffers();
    vk_drop_swapchain();
    return 0;
}

static int vk_present_image(vk_image *image)
{
    vk_end_pass();
    if (!image || !vk.swapchain) {
        vk_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
        return 0;
    }
    if (!vk_acquire_image()) {
        vk_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
        return 0;
    }
    uint32_t index = vk_acquired_index;
    VkCommandBuffer cmd = vk_begin();
    VkImage output = vk.display[index].image;
    VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (image == vk_direct_image) {
        vk_transition(image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        vk_release_direct(image, 0); /* DISCARD swap effect: no cross-present contents promised */
        ++vk.work.direct_presents;
    } else if (vk_rot.transform != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR && vk_rot.framebuffers && image->view) {
        if (vk_direct_image) vk_release_direct(vk_direct_image, 1);
        vk_transition(image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        vk_rot_present(vk_begin(), image, index);
        ++vk.work.blit_presents;
    } else {
        if (vk_direct_image) vk_release_direct(vk_direct_image, 1);
        vk_transition(image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        /* ALL_COMMANDS acquire wait covers this transition and every output access. */
        VkImageMemoryBarrier acquire = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = output, .subresourceRange = range};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            0, 0, NULL, 0, NULL, 1, &acquire);
        uint32_t w = vk.extent.width, h = vk.extent.height;
        uint32_t iw = image->extent.width, ih = image->extent.height;
        uint32_t dw = w, dh = (uint32_t)((uint64_t)w * ih / iw);
        if (dh > h) { dh = h; dw = (uint32_t)((uint64_t)h * iw / ih); }
        if (!dw) dw = 1;
        if (!dh) dh = 1;
        if (dw != w || dh != h) {
            VkClearColorValue black = {.float32 = {0, 0, 0, 1}};
            vkCmdClearColorImage(cmd, output, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
            vk_image_barrier(cmd, output, range, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        }
        uint32_t x = (w - dw) / 2, y = (h - dh) / 2;
        VkImageBlit blit = {
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .srcOffsets = {{0, 0, 0}, {(int32_t)iw, (int32_t)ih, 1}},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstOffsets = {{(int32_t)x, (int32_t)y, 0}, {(int32_t)(x + dw), (int32_t)(y + dh), 1}}};
        vkCmdBlitImage(cmd, image->handle, image->layout, output, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        vk_image_barrier(cmd, output, range, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        ++vk.work.blit_presents;
    }
    VkSemaphore ready = vk.display[index].ready;
    vk_submit(VK_NULL_HANDLE, ready);
    VkPresentInfoKHR present = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1, .pWaitSemaphores = &ready,
        .swapchainCount = 1, .pSwapchains = &vk.swapchain, .pImageIndices = &index};
    uint64_t waited = void_perf_now_ns();
    VkResult done = vkQueuePresentKHR(vk.queue, &present);
    vk_present_wait_ns += void_perf_now_ns() - waited;
    vk_has_acquired = 0;
    /* Android can keep reporting SUBOPTIMAL for an identity transform on a
     * rotated display. Surface generations and OUT_OF_DATE request rebuilds. */
    if (done == VK_ERROR_OUT_OF_DATE_KHR || done == VK_ERROR_SURFACE_LOST_KHR) vk.rebuild_swapchain = 1;
    else if (done == VK_SUBOPTIMAL_KHR) vk_rot_follow();
    else vk_require(done, "queue present");
    return done == VK_SUCCESS || done == VK_SUBOPTIMAL_KHR;
}

/* Typed entry shares the exact WSI acquire/submit/present machinery. Window
 * generations, startup failure policy, FIFO/Mali policy and loss recovery stay
 * in vk_follow_window/vk_require; no new wait or swapchain is introduced. */
#ifdef VOID_D3D9_INTERNAL_H
/* RH16 diagnostic declarations: same storage as the legacy entry below. */
static uint64_t vk_draws, vk_failed_draws, vk_archive_hits, vk_shader_misses;
static uint64_t vk_pipeline_failures, vk_descriptor_growth, vk_invalid_stream_draws;
static uint64_t vk_direct_routes[2], vk_direct_compares, vk_direct_mismatches;
static uint64_t vk_last_present_ns, vk_last_submissions, vk_last_timings, vk_last_present_wait_ns, vk_last_fence_wait_ns;
static uint64_t vk_last_acquire_wait_ns;
static d3d_rt_stats_t vk_last_rt;
static uint32_t vk_last_present_frame;
static double vk_last_gpu_ns;
static void vk_save_pipeline_cache(void);
static void rhi_vk_present_diagnostics(uint32_t frame);
extern int rhi_trace_enabled;
/* RH16 diagnostic declarations end. */
static void vk_follow_window(void);
static vk_attachment vk_surface(d3d_surface *);
extern int void_android_render_ready(void) __attribute__((weak));
extern void void_android_frame_presented(void);
int rhi_vk_present_record(const RhiPresentRecord *a)
{
    vk_early_submits_frame = 0;
    vk_image *depth = a->discard_depth && a->auto_depth ? vk_surface(a->auto_depth).image : NULL;
    vk_end_frame_pass(depth);
    vk_follow_window();
    vk_image *image = vk_surface(a->backbuffer).image;
    int ok = (!void_android_render_ready || void_android_render_ready()) && vk_present_image(image);
    if (ok) {
        if (ut3_renderer_presented) ut3_renderer_presented();
        void_android_frame_presented();
    } else d3d_vk_query_flush();
    vk_direct_candidate = a->discard_color && a->backbuffer && !a->backbuffer->container ? image : NULL;
    if (image) image->discard_contents = ok && image == vk_direct_candidate;
    if (depth) depth->discard_contents = ok;
    void_perf_frame_end(a->frame);
    rhi_vk_present_diagnostics(a->frame);
    return ok;
}
/* Keep cache persistence and the existing per-thread/API timing observations. */
static void rhi_vk_present_diagnostics(uint32_t frame)
{
    uint64_t now = void_perf_now_ns();
    if (vk_pcreate_max_ns >= UINT64_C(4000000) &&
        (vk_pcreate_hitch_used < 20 ||
         now - vk_pcreate_hitch_times[vk_pcreate_hitch_next] >= UINT64_C(5000000000))) {
        void_log("[vk] pipeline hitch frame=%u ms=%.3f count=%llu", frame,
            (double)vk_pcreate_max_ns / 1e6, (unsigned long long)vk_pcreate_count);
        vk_pcreate_hitch_times[vk_pcreate_hitch_next] = now;
        vk_pcreate_hitch_next = (vk_pcreate_hitch_next + 1) % 20;
        if (vk_pcreate_hitch_used < 20) ++vk_pcreate_hitch_used;
    }
    vk_pcreate_count = vk_pcreate_ns = vk_pcreate_max_ns = 0;
    if (frame == 1 || !(frame % 300)) {
        void_log("[vk] frame %u, draws %llu, failed %llu, SPIR-V hits %llu runtime %llu pcreate=%llu pc_ms=%.3f pc_max=%.3f",
            frame, (unsigned long long)vk_draws, (unsigned long long)vk_failed_draws,
            (unsigned long long)vk_archive_hits, (unsigned long long)vk_shader_misses,
            (unsigned long long)vk_pcreate_period_count, (double)vk_pcreate_period_ns / 1e6,
            (double)vk_pcreate_period_max_ns / 1e6);
        vk_pcreate_period_count = vk_pcreate_period_ns = vk_pcreate_period_max_ns = 0;
    }
    if (!vk_last_present_ns || now - vk_last_present_ns >= UINT64_C(5000000000)) {
        void_log("[vk] descriptor-growth=%llu pipeline-failures=%llu invalid-stream-draws=%llu (cumulative)",
            (unsigned long long)vk_descriptor_growth, (unsigned long long)vk_pipeline_failures,
            (unsigned long long)vk_invalid_stream_draws);
        if (__builtin_expect(rhi_trace_enabled, 0))
            void_log("[rhi-route] vk-direct=%llu vk-adapter=%llu vk-compares=%llu vk-mismatches=%llu (cumulative; adapter includes legacy/UP)",
                (unsigned long long)vk_direct_routes[1], (unsigned long long)vk_direct_routes[0],
                (unsigned long long)vk_direct_compares, (unsigned long long)vk_direct_mismatches);
        uint32_t frames = frame - vk_last_present_frame;
        if (vk_last_present_ns && frames) {
            vk_save_pipeline_cache();
            void_log("[vk] %.1f FPS, %.2f queue submissions/frame, %.2f ms/frame in acquire, %.2f ms/frame in present, %.2f early submits/frame",
                (double)frames * 1e9 / (now - vk_last_present_ns), (double)(vk.submissions - vk_last_submissions) / frames,
                (double)(vk_acquire_wait_ns - vk_last_acquire_wait_ns) / 1e6 / frames,
                (double)(vk_present_wait_ns - vk_last_present_wait_ns) / 1e6 / frames,
                (double)(vk_early_submits - vk_last_early_submits) / frames);
            void_log("[vk-attachments] per frame: load %.1f clear %.1f discard-load %.1f, store %.1f discard-store %.1f; present direct %.2f blit %.2f",
                (double)vk.work.loads / frames, (double)vk.work.clears / frames, (double)vk.work.load_discards / frames,
                (double)vk.work.stores / frames, (double)vk.work.store_discards / frames,
                (double)vk.work.direct_presents / frames, (double)vk.work.blit_presents / frames);
            void_log("[vk] frame %u, %.1f passes/frame; pass ends/frame: depth %.1f colour %.1f query %.1f upload/transition %.1f present %.1f other %.1f",
                frame, (double)vk.work.passes / frames,
                (double)vk.work.pass_ends[VK_BREAK_DEPTH] / frames,
                (double)vk.work.pass_ends[VK_BREAK_COLOR] / frames,
                (double)vk.work.pass_ends[VK_BREAK_QUERY] / frames,
                (double)vk.work.pass_ends[VK_BREAK_UPLOAD_TRANSITION] / frames,
                (double)vk.work.pass_ends[VK_BREAK_PRESENT] / frames,
                (double)vk.work.pass_ends[VK_BREAK_OTHER] / frames);
            d3d_rt_stats_t rt;
            d3d_rt_stats(&rt);
            void_log("[rt] vk frame %u: render thread %.1f ms busy, %.2f ms on frame fences; game waits per frame %.2f ms "
                "for frames (%.1f), %.2f ms for answers (%.1f), %.2f ms for ring/buffers (%.1f)", frame,
                (double)(rt.render_busy_ns - vk_last_rt.render_busy_ns) / 1e6 / frames,
                (double)(vk_fence_wait_ns - vk_last_fence_wait_ns) / 1e6 / frames,
                (double)(rt.frame_wait_ns - vk_last_rt.frame_wait_ns) / 1e6 / frames,
                (double)(rt.frame_waits - vk_last_rt.frame_waits) / frames,
                (double)(rt.sync_ns - vk_last_rt.sync_ns) / 1e6 / frames, (double)(rt.syncs - vk_last_rt.syncs) / frames,
                (double)(rt.ring_wait_ns - vk_last_rt.ring_wait_ns) / 1e6 / frames,
                (double)(rt.ring_waits - vk_last_rt.ring_waits) / frames);
            if (vk.timing_count > vk_last_timings)
                void_log("[vk-gpu] %.3f ms GPU/frame over %u frames, %llu timed submissions",
                    (vk.gpu_ns - vk_last_gpu_ns) / 1e6 / frames, frames,
                    (unsigned long long)(vk.timing_count - vk_last_timings));
            if (vk.gpu_profile)
                void_log("[vk-work] per frame: %.1f render passes, breaks %.1f geometry / %.1f upload / %.1f layout / %.1f release, %.2f MiB geometry uploaded / %.2f staged, %.1f query slots reset, %.1f query-pass breaks",
                    (double)vk.work.passes / frames, (double)vk.work.geometry_breaks / frames,
                    (double)vk.work.upload_breaks / frames, (double)vk.work.layout_breaks / frames,
                    (double)vk.work.release_breaks / frames, (double)vk.work.geometry_bytes / frames / (1u << 20),
                    (double)vk.work.streamed_bytes / frames / (1u << 20), (double)vk.work.query_resets / frames,
                    (double)vk.work.query_pass_breaks / frames);
        }
        memset(&vk.work, 0, sizeof vk.work);
        vk_last_present_ns = now;
        vk_last_present_frame = frame;
        vk_last_submissions = vk.submissions;
        vk_last_early_submits = vk_early_submits;
        vk_last_present_wait_ns = vk_present_wait_ns;
        vk_last_acquire_wait_ns = vk_acquire_wait_ns;
        vk_last_fence_wait_ns = vk_fence_wait_ns;
        d3d_rt_stats(&vk_last_rt);
        vk_last_timings = vk.timing_count;
        vk_last_gpu_ns = vk.gpu_ns;
    }
}
#endif
