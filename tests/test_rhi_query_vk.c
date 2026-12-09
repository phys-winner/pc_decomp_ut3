/* Production Vulkan logical queries, with command/fence boundaries mocked. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <vulkan/vulkan.h>
#define VK_FRAME_COUNT 2
#define VK_QUERY_CAPACITY 8
#define VK_DRIVER_SYSTEM 0
typedef struct { uint32_t type; int issued; } d3d_query;
typedef struct { d3d_query q; void *vk; } d3d_query_rt;
#define QRY_RT(q) ((d3d_query_rt *)(q))
typedef struct {
    VkCommandBuffer commands;
    VkQueryPool queries;
    VkFence complete;
    uint64_t serial;
    uint32_t next_query;
    int submitted;
} vk_frame;
static struct {
    VkDevice device;
    VkPhysicalDeviceProperties props;
    vk_frame frames[VK_FRAME_COUNT];
    unsigned index;
    int recording;
    int precise_occlusion;
    uint64_t completed, submitted_serial;
} vk;
static int vk_driver_mode, fence_ready;
static unsigned begins, ends, submits;
static uint64_t results[VK_QUERY_CAPACITY];
static vk_frame *vk_current(void) { return &vk.frames[vk.index]; }
static const char *void_data_dir(void) { return "/nonexistent/ut3-query-fixture"; }
static void void_log(const char *format, ...) { (void)format; }
static void void_fatal(const char *format, ...) { (void)format; abort(); }
static void vk_require(VkResult result, const char *label) { (void)label; assert(result == VK_SUCCESS); }
static void vk_begin(void) { vk.recording = 1; }
static void vk_split_query(void);
enum vk_pass_break { VK_BREAK_QUERY };
static void vk_end_pass_reason(enum vk_pass_break reason) { assert(reason == VK_BREAK_QUERY); vk_split_query(); }
static void vk_end_pass(void) { vk_split_query(); }
static void vk_submit(VkSemaphore wait, VkSemaphore signal)
{
    (void)wait; (void)signal;
    ++submits; vk.recording = 0;
    vk_current()->submitted = 1; vk.submitted_serial = vk_current()->serial;
}
VKAPI_ATTR void VKAPI_CALL vkCmdBeginQuery(VkCommandBuffer command, VkQueryPool pool,
    uint32_t slot, VkQueryControlFlags flags)
{
    (void)command; (void)pool; (void)slot;
    assert(flags == (vk.precise_occlusion ? VK_QUERY_CONTROL_PRECISE_BIT : 0)); ++begins;
}
VKAPI_ATTR void VKAPI_CALL vkCmdEndQuery(VkCommandBuffer command, VkQueryPool pool, uint32_t slot)
{ (void)command; (void)pool; (void)slot; ++ends; }
VKAPI_ATTR VkResult VKAPI_CALL vkGetQueryPoolResults(VkDevice device, VkQueryPool pool,
    uint32_t first, uint32_t count, size_t bytes, void *out, VkDeviceSize stride, VkQueryResultFlags flags)
{
    (void)device; (void)pool;
    assert(!first && bytes == count * sizeof(uint64_t) && stride == sizeof(uint64_t));
    assert(flags == VK_QUERY_RESULT_64_BIT);
    memcpy(out, results, bytes); return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkGetFenceStatus(VkDevice device, VkFence fence)
{ (void)device; (void)fence; return fence_ready ? VK_SUCCESS : VK_NOT_READY; }
/* PRODUCTION_VK_QUERIES */

int main(void)
{
    vk.frames[0].serial = 1; vk.frames[1].serial = 2; vk.recording = 1;
    vk.precise_occlusion = 1;
    d3d_query_rt query = {.q.type = 9};
    assert(!d3d_vk_query_issue(&query.q, 2));
    vk_query_before_draw(); results[0] = 2500;
    vk_end_pass(); vk_query_before_draw(); results[1] = 3828;
    assert(d3d_vk_query_issue(&query.q, 1));
    assert(begins == 2 && ends == 2 && d3d_vk_query_needs_submit(&query.q));
    uint32_t samples = 0xa5a55a5a;
    assert(!d3d_vk_query_ready(&query.q, &samples) && samples == 0xa5a55a5a);
    d3d_vk_query_flush(); assert(submits == 1 && !d3d_vk_query_needs_submit(&query.q));
    /* A new pass while the queried frame is submitted must stay open. */
    vk.index = 1; vk.recording = 1;
    assert(!d3d_vk_query_needs_submit(&query.q));
    fence_ready = 1;
    assert(d3d_vk_query_ready(&query.q, &samples) && samples == 6328);
    assert(d3d_vk_query_ready(&query.q, &samples) && samples == 6328 && submits == 1);
    /* Reissue without draws is a measured zero, not the previous generation. */
    assert(!d3d_vk_query_issue(&query.q, 2) && d3d_vk_query_issue(&query.q, 1));
    assert(d3d_vk_query_ready(&query.q, &samples) && !samples);
    d3d_vk_query_free(&query.q);
    d3d_query_rt event = {.q.type = 8};
    assert(d3d_vk_query_issue(&event.q, 1) && d3d_vk_query_needs_submit(&event.q));
    d3d_vk_query_flush(); assert(!d3d_vk_query_needs_submit(&event.q));
    vk.index = 0; vk.frames[0].serial = 3; vk.recording = 1;
    assert(!d3d_vk_query_needs_submit(&event.q));
    assert(d3d_vk_query_ready(&event.q, &samples));
    d3d_vk_query_free(&event.q);
    /* A device without the optional feature still records legal queries. */
    vk.precise_occlusion = 0;
    query = (d3d_query_rt){.q.type = 9};
    assert(!d3d_vk_query_issue(&query.q, 2));
    unsigned before = begins;
    vk_query_before_draw(); assert(begins == before + 1);
    assert(d3d_vk_query_issue(&query.q, 1));
    d3d_vk_query_free(&query.q);
    puts("PASS Vulkan queries: precise flags, 6328 split-pass samples, generation reuse, query-specific submit");
    return 0;
}
