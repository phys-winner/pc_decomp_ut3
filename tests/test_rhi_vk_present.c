/* Mock only the Vulkan driver; exercise the production target/WSI/submit code. */
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <vulkan/vulkan.h>
/* PRODUCTION_STATE */

static uintptr_t next_handle = 100;
#define HANDLE(type) ((type)(uintptr_t)++next_handle)
static VkAttachmentDescription last_attachments[5];
static struct { VkRenderPass handle; uint32_t count; VkAttachmentDescription attachments[5]; } passes[64];
static unsigned pass_count;
static unsigned last_attachment_count, pass_begins, pass_ends, copies, blits, submits, presents, acquires;
static unsigned destroyed_views, destroyed_framebuffers;
static VkSubmitInfo last_submit;
static VkPipelineStageFlags last_wait_stage;
static VkSemaphore last_wait, last_signal;
static VkResult acquire_result = VK_SUCCESS;
static VkResult swapchain_result;
static unsigned swapchain_calls, loss_calls, image_creates, framebuffer_creates;
static jmp_buf loss_escape;
static int lose_transfer_retry;
static int reject_direct_usage, fail_view_create;
static VkSwapchainCreateInfoKHR last_swapchain;
static VkSurfaceCapabilitiesKHR caps;

static uint64_t void_perf_now_ns(void) { static uint64_t time; return time += 1000; }
static void void_log(const char *format, ...) { (void)format; }
static void void_fatal(const char *format, ...) { fprintf(stderr, "%s\n", format); abort(); }
static void vk_require(VkResult result, const char *where)
{ (void)where; if (result == VK_ERROR_DEVICE_LOST) { ++loss_calls; longjmp(loss_escape, 1); } assert(result == VK_SUCCESS); }
static vk_frame *vk_current(void) { return &vk.frames[vk.index]; }
static VkCommandBuffer vk_begin(void) { vk.recording = 1; return vk_current()->commands; }
static void vk_release(vk_allocation *allocation) { (void)allocation; }
static int vk_core11;
static int vk_alloc(const VkMemoryRequirements *r, VkMemoryPropertyFlags f, int l,
                    const VkMemoryDedicatedAllocateInfo *o, int d, vk_allocation *a)
{ (void)r; (void)f; (void)l; (void)o; (void)d; (void)a; return 0; }
static void vk_defer(void (*destroy)(void *), void *object) { destroy(object); }
static void vk_drop_swapchain(void);
/* PRODUCTION_SUBMIT */
#include "rhi_vk_targets.inc"
#include "rhi_vk_present.inc"
typedef struct { uint32_t width, height, format; vk_image *image; } d3d_surface;
static vk_attachment vk_surface(d3d_surface *s) { return (vk_attachment){.image = s->image}; }
static int format_features = 1;
static int vk_format_features(VkFormat format, VkFormatFeatureFlags flags)
{ (void)format; (void)flags; return format_features; }
/* PRODUCTION_OPERATIONS */

VKAPI_ATTR VkResult VKAPI_CALL vkCreateRenderPass(VkDevice device, const VkRenderPassCreateInfo *ci,
    const VkAllocationCallbacks *allocator, VkRenderPass *out)
{
    (void)device; (void)allocator;
    last_attachment_count = ci->attachmentCount;
    memcpy(last_attachments, ci->pAttachments, ci->attachmentCount * sizeof *last_attachments);
    *out = HANDLE(VkRenderPass);
    passes[pass_count].handle = *out;
    passes[pass_count].count = ci->attachmentCount;
    memcpy(passes[pass_count++].attachments, ci->pAttachments, ci->attachmentCount * sizeof *last_attachments);
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkCreateFramebuffer(VkDevice d, const VkFramebufferCreateInfo *ci,
    const VkAllocationCallbacks *a, VkFramebuffer *out)
{ (void)d; (void)ci; (void)a; ++framebuffer_creates; *out = HANDLE(VkFramebuffer); return VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL vkCreateImage(VkDevice d, const VkImageCreateInfo *ci,
    const VkAllocationCallbacks *a, VkImage *out)
{ (void)d; (void)ci; (void)a; (void)out; ++image_creates; return VK_ERROR_FORMAT_NOT_SUPPORTED; }
VKAPI_ATTR void VKAPI_CALL vkGetImageMemoryRequirements(VkDevice d, VkImage i, VkMemoryRequirements *r)
{ (void)d; (void)i; memset(r, 0, sizeof *r); }
VKAPI_ATTR void VKAPI_CALL vkGetImageMemoryRequirements2(VkDevice d, const VkImageMemoryRequirementsInfo2 *i, VkMemoryRequirements2 *r)
{ (void)d; (void)i; memset(&r->memoryRequirements, 0, sizeof r->memoryRequirements); }
VKAPI_ATTR VkResult VKAPI_CALL vkBindImageMemory(VkDevice d, VkImage i, VkDeviceMemory m, VkDeviceSize o)
{ (void)d; (void)i; (void)m; (void)o; return VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL vkCreateImageView(VkDevice d, const VkImageViewCreateInfo *ci,
    const VkAllocationCallbacks *a, VkImageView *out)
{
    (void)d; (void)ci; (void)a;
    if (fail_view_create) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    *out = HANDLE(VkImageView); return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkDestroyFramebuffer(VkDevice d, VkFramebuffer f, const VkAllocationCallbacks *a)
{ (void)d; (void)f; (void)a; ++destroyed_framebuffers; }
VKAPI_ATTR void VKAPI_CALL vkDestroyImageView(VkDevice d, VkImageView v, const VkAllocationCallbacks *a)
{ (void)d; (void)v; (void)a; ++destroyed_views; }
VKAPI_ATTR void VKAPI_CALL vkDestroyImage(VkDevice d, VkImage i, const VkAllocationCallbacks *a)
{ (void)d; (void)i; (void)a; }
VKAPI_ATTR void VKAPI_CALL vkCmdPipelineBarrier(VkCommandBuffer c, VkPipelineStageFlags s, VkPipelineStageFlags d,
    VkDependencyFlags f, uint32_t mc, const VkMemoryBarrier *m, uint32_t bc, const VkBufferMemoryBarrier *b,
    uint32_t ic, const VkImageMemoryBarrier *i)
{ (void)c; (void)s; (void)d; (void)f; (void)mc; (void)m; (void)bc; (void)b; (void)ic; (void)i; }
VKAPI_ATTR void VKAPI_CALL vkCmdBeginRenderPass(VkCommandBuffer c, const VkRenderPassBeginInfo *b, VkSubpassContents s)
{
    (void)c; (void)s; ++pass_begins;
    for (unsigned i = 0; i < pass_count; ++i) if (passes[i].handle == b->renderPass) {
        last_attachment_count = passes[i].count;
        memcpy(last_attachments, passes[i].attachments, passes[i].count * sizeof *last_attachments);
        return;
    }
    assert(0);
}
VKAPI_ATTR void VKAPI_CALL vkCmdEndRenderPass(VkCommandBuffer c) { (void)c; ++pass_ends; }
VKAPI_ATTR VkResult VKAPI_CALL vkEndCommandBuffer(VkCommandBuffer c) { (void)c; return VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL vkQueueSubmit(VkQueue q, uint32_t count, const VkSubmitInfo *batch, VkFence fence)
{
    (void)q; assert(count == 1); assert(fence == vk_current()->complete);
    assert(batch->commandBufferCount == 1 && batch->pCommandBuffers[0] == vk_current()->commands);
    last_submit = *batch;
    last_wait = batch->waitSemaphoreCount ? *batch->pWaitSemaphores : VK_NULL_HANDLE;
    last_signal = batch->signalSemaphoreCount ? *batch->pSignalSemaphores : VK_NULL_HANDLE;
    last_wait_stage = batch->waitSemaphoreCount ? *batch->pWaitDstStageMask : 0;
    ++submits;
    return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkCmdWriteTimestamp(VkCommandBuffer c, VkPipelineStageFlagBits s, VkQueryPool p, uint32_t i)
{ (void)c; (void)s; (void)p; (void)i; }
VKAPI_ATTR VkResult VKAPI_CALL vkAcquireNextImageKHR(VkDevice d, VkSwapchainKHR s, uint64_t t,
    VkSemaphore sem, VkFence f, uint32_t *index)
{ (void)d; (void)s; (void)t; assert(sem && !f); ++acquires; *index = 0; return acquire_result; }
VKAPI_ATTR VkResult VKAPI_CALL vkQueuePresentKHR(VkQueue q, const VkPresentInfoKHR *p)
{
    (void)q; assert(p->waitSemaphoreCount == 1 && p->swapchainCount == 1);
    assert(*p->pWaitSemaphores == vk.display[0].ready); ++presents; return VK_SUCCESS;
}
VKAPI_ATTR void VKAPI_CALL vkCmdCopyImage(VkCommandBuffer c, VkImage s, VkImageLayout sl,
    VkImage d, VkImageLayout dl, uint32_t count, const VkImageCopy *r)
{ (void)c; (void)sl; (void)dl; (void)r; assert(s != d && count == 1); ++copies; }
VKAPI_ATTR void VKAPI_CALL vkCmdBlitImage(VkCommandBuffer c, VkImage s, VkImageLayout sl,
    VkImage d, VkImageLayout dl, uint32_t count, const VkImageBlit *r, VkFilter f)
{ (void)c; (void)sl; (void)dl; (void)r; (void)f; assert(s != d && count == 1); ++blits; }
VKAPI_ATTR void VKAPI_CALL vkCmdClearColorImage(VkCommandBuffer c, VkImage i, VkImageLayout l,
    const VkClearColorValue *v, uint32_t count, const VkImageSubresourceRange *r)
{ (void)c; (void)i; (void)l; (void)v; (void)count; (void)r; }
VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceSurfaceCapabilitiesKHR(VkPhysicalDevice p, VkSurfaceKHR s,
    VkSurfaceCapabilitiesKHR *out) { (void)p; (void)s; *out = caps; return VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceSurfaceFormatsKHR(VkPhysicalDevice p, VkSurfaceKHR s,
    uint32_t *count, VkSurfaceFormatKHR *out)
{ (void)p; (void)s; *count = 1; if (out) *out = (VkSurfaceFormatKHR){VK_FORMAT_R8G8B8A8_UNORM, 0}; return VK_SUCCESS; }
VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFormatProperties(VkPhysicalDevice p, VkFormat f, VkFormatProperties *out)
{ (void)p; (void)f; *out = (VkFormatProperties){.optimalTilingFeatures = VK_FORMAT_FEATURE_BLIT_DST_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT}; }
VKAPI_ATTR VkResult VKAPI_CALL vkGetPhysicalDeviceSurfacePresentModesKHR(VkPhysicalDevice p, VkSurfaceKHR s,
    uint32_t *count, VkPresentModeKHR *out)
{ (void)p; (void)s; *count = 2; if (out) { out[0] = VK_PRESENT_MODE_FIFO_KHR; out[1] = VK_PRESENT_MODE_MAILBOX_KHR; } return VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL vkCreateSwapchainKHR(VkDevice d, const VkSwapchainCreateInfoKHR *ci,
    const VkAllocationCallbacks *a, VkSwapchainKHR *out)
{
    (void)d; (void)a; last_swapchain = *ci;
    ++swapchain_calls;
    if (swapchain_result && (!lose_transfer_retry || !(ci->imageUsage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))) return swapchain_result;
    if (reject_direct_usage && (ci->imageUsage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) return VK_ERROR_FORMAT_NOT_SUPPORTED;
    *out = HANDLE(VkSwapchainKHR); return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkGetSwapchainImagesKHR(VkDevice d, VkSwapchainKHR s, uint32_t *count, VkImage *out)
{ (void)d; (void)s; *count = 3; if (out) for (unsigned i = 0; i < 3; ++i) out[i] = HANDLE(VkImage); return VK_SUCCESS; }
VKAPI_ATTR VkResult VKAPI_CALL vkCreateSemaphore(VkDevice d, const VkSemaphoreCreateInfo *ci,
    const VkAllocationCallbacks *a, VkSemaphore *out)
{ (void)d; (void)ci; (void)a; *out = HANDLE(VkSemaphore); return VK_SUCCESS; }
VKAPI_ATTR void VKAPI_CALL vkDestroySemaphore(VkDevice d, VkSemaphore s, const VkAllocationCallbacks *a)
{ (void)d; (void)s; (void)a; }
VKAPI_ATTR void VKAPI_CALL vkDestroySwapchainKHR(VkDevice d, VkSwapchainKHR s, const VkAllocationCallbacks *a)
{ (void)d; (void)s; (void)a; }
VKAPI_ATTR void VKAPI_CALL vkDestroyRenderPass(VkDevice d, VkRenderPass p, const VkAllocationCallbacks *a)
{ (void)d; (void)p; (void)a; }
/* PRODUCTION_DROP */

static vk_image image(VkFormat format, VkImageAspectFlags aspect)
{
    vk_image result = {.handle = HANDLE(VkImage), .format = format, .aspect = aspect,
        .extent = {128, 128, 1}, .levels = 1, .layers = 1, .samples = VK_SAMPLE_COUNT_1_BIT};
    result.attachments = calloc(2, sizeof *result.attachments);
    return result;
}

int main(void)
{
    for (unsigned i = 0; i < VK_FRAME_COUNT; ++i) {
        vk.frames[i].commands = HANDLE(VkCommandBuffer);
        vk.frames[i].complete = HANDLE(VkFence);
        vk.frames[i].acquired = HANDLE(VkSemaphore);
    }
    caps = (VkSurfaceCapabilitiesKHR){.minImageCount = 2, .maxImageCount = 4, .currentExtent = {128, 128},
        .supportedTransforms = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
        .supportedCompositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        .supportedUsageFlags = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
    vk.surface = HANDLE(VkSurfaceKHR);
    vk.props.vendorID = 0x13b5; vk.props.apiVersion = VK_API_VERSION_1_0;
    if (getenv("FV7_CASE") && atoi(getenv("FV7_CASE")) == 8) {
        swapchain_result = VK_ERROR_DEVICE_LOST;
        if (!setjmp(loss_escape)) { (void)vk_make_swapchain(0); assert(!"device loss was hidden"); }
        assert(loss_calls == 1 && swapchain_calls == 1);
        swapchain_calls = 0; lose_transfer_retry = reject_direct_usage = 1;
        if (!setjmp(loss_escape)) { (void)vk_make_swapchain(0); assert(!"retry device loss was hidden"); }
        assert(loss_calls == 2 && swapchain_calls == 2);
        puts("PASS FV7.8 device loss on first/retry swapchain creation is terminal"); return 0;
    }
    assert(vk_make_swapchain(0));
    assert(last_swapchain.presentMode == VK_PRESENT_MODE_FIFO_KHR && last_swapchain.minImageCount == 3);
    setenv("UT3_VK_IMAGES", "2", 1); assert(vk_swapchain_images(&caps) == 2);
    caps.minImageCount = 3; assert(vk_swapchain_images(&caps) == 3);
    unsetenv("UT3_VK_IMAGES"); caps.minImageCount = 1;
    caps.maxImageCount = 2; assert(vk_swapchain_images(&caps) == 2);
    caps.minImageCount = 2; caps.maxImageCount = 4; unsetenv("UT3_VK_IMAGES");

    vk_image color = image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT);
    vk_image depth = image(VK_FORMAT_D24_UNORM_S8_UINT, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
    vk_targets target = {.color = {{.image = &color}}, .depth = {.image = &depth}, .width = 128, .height = 128};
    if (getenv("FV7_CASE") && atoi(getenv("FV7_CASE")) == 9) {
        depth.samples = VK_SAMPLE_COUNT_4_BIT;
        assert(!vk_begin_pass(&target));
        assert(!pass_count && !framebuffer_creates && !pass_begins);
        VkComponentMapping components = {0};
        assert(!vk_make_image(VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_UNDEFINED, depth.aspect,
            depth.extent, 1, 1, 0, VK_SAMPLE_COUNT_4_BIT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, components));
        assert(!image_creates);
        depth.samples = VK_SAMPLE_COUNT_1_BIT; color.samples = VK_SAMPLE_COUNT_4_BIT;
        assert(!vk_begin_pass(&target) && !pass_count && !framebuffer_creates);
        free(color.attachments); free(depth.attachments); vk_drop_swapchain();
        puts("PASS FV7.9 mismatched explicit samples rejected before image/pass/framebuffer creation"); return 0;
    }
    VkClearValue values[6] = {0};
    assert(vk_begin_pass(&target));
    assert(last_attachment_count == 2 && last_attachments[0].loadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE);
    assert(last_attachments[1].loadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE);
    assert(last_attachments[1].storeOp == VK_ATTACHMENT_STORE_OP_STORE);
    vk_end_pass();
    assert(vk_begin_pass(&target));
    assert(last_attachments[0].loadOp == VK_ATTACHMENT_LOAD_OP_LOAD);
    vk_end_frame_pass(&depth); /* already-open depth must retain STORE */
    assert(!vk.work.store_discards);
    assert(vk_clear_whole(&target, 1u | (3u << 4), values));
    vk_end_frame_pass(&depth); /* unopened terminal clear can discard */
    assert(last_attachments[1].loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR);
    assert(last_attachments[1].storeOp == VK_ATTACHMENT_STORE_OP_DONT_CARE);
    assert(last_attachments[1].stencilStoreOp == VK_ATTACHMENT_STORE_OP_DONT_CARE);
    assert(vk.work.loads == 3 && vk.work.clears == 3 && vk.work.load_discards == 3 && vk.work.store_discards == 2);
    color.discard_contents = depth.discard_contents = 1;
    assert(vk_begin_pass(&target));
    assert(last_attachments[0].loadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE);
    assert(last_attachments[1].loadOp == VK_ATTACHMENT_LOAD_OP_DONT_CARE);
    assert(!color.discard_contents && !depth.discard_contents);
    vk_end_pass();

    /* A full overwrite starts a direct final pass; partial/noncandidate binds don't acquire. */
    unsigned acquire_before = acquires;
    assert(!vk_try_direct(target.color[0])); assert(acquires == acquire_before);
    vk_direct_candidate = &color;
    VkImage original = color.handle;
    assert(vk_clear_whole(&target, 1u, values));
    assert(color.handle == vk.display[0].image && vk_has_acquired);
    assert(vk_begin_pass(&target));
    unsigned submit_before = submits;
    assert(vk_present_image(&color));
    assert(color.handle == original && !vk_direct_image && !vk_has_acquired);
    assert(submits == submit_before + 1 && presents == 1 && !blits);
    assert(last_wait && last_signal && last_wait_stage == VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
    assert(vk_acquire_wait_ns == 1000 && vk_present_wait_ns == 1000);

    /* The next DISCARD frame's first target use can be a fullscreen shader
     * draw without Clear/StretchRect; an intervening upload/read blocks it. */
    vk_direct_candidate = &color; color.discard_contents = 1;
    assert(vk_begin_pass(&target)); assert(vk_direct_image == &color);
    assert(vk_present_image(&color));
    color.discard_contents = 1; vk_direct_candidate = &color;
    vk_transition(&color, color.layout); /* same-layout accesses still preserve new data */
    assert(!color.discard_contents);
    assert(vk_begin_pass(&target)); assert(!vk_direct_image);
    vk_end_pass();

    /* sRGB cannot alias a Vulkan 1.0 UNORM swapchain. Restore with a copy. */
    vk_direct_candidate = &color; color.srgb_format = VK_FORMAT_R8G8B8A8_SRGB;
    assert(vk_try_direct(target.color[0]));
    target.color[0].srgb = 1;
    assert(vk_begin_pass(&target));
    assert(!vk_direct_image && color.handle == original && copies == 1);
    assert(vk_bound_key.color[0] == VK_FORMAT_R8G8B8A8_SRGB);
    assert(vk_present_image(&color)); assert(blits == 1);
    target.color[0].srgb = 0;

    /* An explicit query/readback submission consumes acquire once; the later
     * present signals ready without waiting on the same binary semaphore again. */
    vk_direct_candidate = &color; assert(vk_try_direct(target.color[0]));
    vk_submit(VK_NULL_HANDLE, VK_NULL_HANDLE); assert(last_wait && !last_signal);
    assert(vk_present_image(&color)); assert(!last_wait && last_signal);

    vk_image scene = image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT);
    d3d_surface source = {128, 128, 0, &scene}, destination = {128, 128, 0, &color};
    uint32_t full[] = {0, 0, 128, 128}, partial[] = {0, 0, 64, 128};
    const int32_t bounds[] = {0, 0, 128, 128}, partial_rect[] = {0, 0, 64, 128};
    VkClearAttachment clear = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT};
    vk_direct_candidate = &color;
    acquire_before = acquires;
    assert(!vk_clear_load_op(&target, &clear, 1, bounds, 1, partial_rect));
    assert(acquires == acquire_before && !vk_direct_image);
    d3d_vk_blit(&source, full, &destination, partial, 1);
    assert(acquires == acquire_before && !vk_direct_image);
    /* A rejected full blit must not discard the old destination. */
    scene.format = VK_FORMAT_B8G8R8A8_UNORM; format_features = 0;
    d3d_vk_blit(&source, full, &destination, full, 1);
    assert(acquires == acquire_before && color.handle == original);
    scene.format = VK_FORMAT_R8G8B8A8_UNORM; format_features = 1;
    d3d_vk_blit(&source, full, &destination, full, 1);
    assert(vk_direct_image == &color && color.layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    unsigned blits_before = blits;
    assert(vk_begin_pass(&target)); /* subsequent HUD */
    assert(vk_present_image(&color)); assert(blits == blits_before);
    free(scene.attachments);

    /* No alias when dimensions, format, sample count or sRGB differ. */
    vk_direct_candidate = &color; target.color[0].srgb = 1; assert(!vk_try_direct(target.color[0]));
    target.color[0].srgb = 0; color.extent.width = 64; assert(!vk_try_direct(target.color[0]));
    color.extent.width = 128; color.format = VK_FORMAT_B8G8R8A8_UNORM; assert(!vk_try_direct(target.color[0]));
    color.format = VK_FORMAT_R8G8B8A8_UNORM; color.samples = VK_SAMPLE_COUNT_2_BIT; assert(!vk_try_direct(target.color[0]));
    color.samples = VK_SAMPLE_COUNT_1_BIT;

    acquire_result = VK_ERROR_OUT_OF_DATE_KHR;
    submit_before = submits;
    assert(!vk_present_image(&color) && vk.rebuild_swapchain && !vk_has_acquired);
    assert(submits == submit_before + 1 && !last_wait);
    acquire_result = VK_SUCCESS; vk.rebuild_swapchain = 0;

    /* Rebuild releases cached framebuffers before borrowed views are destroyed. */
    vk_direct_candidate = &color; assert(vk_try_direct(target.color[0]));
    assert(vk_begin_pass(&target)); vk_end_pass();
    vk_release_direct(&color, 1); vk_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
    vk_drop_swapchain(); assert(destroyed_framebuffers && destroyed_views == 3);
    assert(!vk_has_acquired && !vk.acquire_wait && color.handle == original);
    assert(pass_begins == pass_ends);
    assert(!vk.direct_supported);
    vk.props.apiVersion = VK_API_VERSION_1_1;
    reject_direct_usage = 1;
    assert(vk_make_swapchain(0));
    assert(last_swapchain.presentMode == VK_PRESENT_MODE_MAILBOX_KHR && !vk.direct_supported);
    assert(last_swapchain.imageUsage == VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    vk_drop_swapchain(); reject_direct_usage = 0; fail_view_create = 1;
    assert(vk_make_swapchain(1) && !vk.direct_supported);
    assert(last_swapchain.presentMode == VK_PRESENT_MODE_FIFO_KHR);
    vk_drop_swapchain(); fail_view_create = 0;
    caps.supportedUsageFlags = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    assert(vk_make_swapchain(0) && !vk.direct_supported);
    vk_drop_swapchain();
    vk_targets_destroy();
    free(color.attachments); free(depth.attachments);
    puts("PASS Vulkan attachment ops, direct/fallback present, lifetime, FIFO/image count and one-submit semaphore handling");
    return 0;
}
