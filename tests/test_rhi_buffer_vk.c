/* Production Vulkan allocation/upload/defer kernels, with ordered GPU commands. */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { VkBuffer handle; } vk_buffer;
typedef struct vk_cleanup { struct vk_cleanup *next; void (*destroy)(void *); void *object; } vk_cleanup;
typedef struct { vk_cleanup *cleanup; } vk_frame;
static struct { int gpu_profile; unsigned index; vk_frame frames[2];
    struct { unsigned release_breaks, geometry_breaks, geometry_bytes; } work; } vk;
static VkRenderPass vk_bound_pass;
typedef struct { uint32_t size; int index; void *vk; } d3d_buffer;
#define BUF_RT(b) ((b))
static unsigned disposed, barriers, end_passes, next_buffer = 1;
static unsigned char geometry[16][128], staging[4096];
static uint32_t stage_cursor;
typedef struct { int draw; unsigned buffer; uint32_t offset, bytes; unsigned char data[128]; } gpu_command;
static gpu_command commands[128];
static unsigned command_count;
_Noreturn static void void_fatal(const char *s, ...) { fprintf(stderr, "%s\n", s); abort(); }
static int vk_make_buffer(uint32_t size, VkBufferUsageFlags usage, VkMemoryPropertyFlags memory, vk_buffer *out) {
    assert(size == 64 && memory == VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    assert(usage == (VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) ||
           usage == (VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT));
    out->handle = (VkBuffer)(uintptr_t)next_buffer++; return 1;
}
static void vk_buffer_dispose(void *p) { vk_buffer *b = p; assert(b->handle); ++disposed; }
static void vk_end_pass(void) { ++end_passes; vk_bound_pass = VK_NULL_HANDLE; }
static VkCommandBuffer vk_begin(void) { return (VkCommandBuffer)(uintptr_t)(vk.index + 1); }
static vk_frame *vk_current(void) { return &vk.frames[vk.index]; }
/* PRODUCTION_DEFER */
static void *vk_stage(uint32_t size, uint32_t alignment, VkBuffer *buffer, VkDeviceSize *offset) {
    assert(alignment == 4 && stage_cursor + size <= sizeof staging); *buffer = (VkBuffer)(uintptr_t)99;
    *offset = stage_cursor; stage_cursor += size; return staging + *offset;
}
static void vkCmdPipelineBarrier(VkCommandBuffer cmd, VkPipelineStageFlags src, VkPipelineStageFlags dst,
    VkDependencyFlags flags, uint32_t memories, const VkMemoryBarrier *m, uint32_t buffers,
    const VkBufferMemoryBarrier *b, uint32_t images, const VkImageMemoryBarrier *i) {
    (void)cmd; (void)src; (void)dst; (void)flags; (void)m; (void)i;
    assert(!memories && !images && buffers == 1 && b->size && b->buffer); ++barriers;
}
static void vkCmdCopyBuffer(VkCommandBuffer cmd, VkBuffer source, VkBuffer destination, uint32_t count, const VkBufferCopy *r) {
    (void)cmd; assert(source == (VkBuffer)(uintptr_t)99 && count == 1 && r->dstOffset + r->size <= 64);
    gpu_command *c = &commands[command_count++]; *c = (gpu_command){.buffer = (unsigned)(uintptr_t)destination,
        .offset = r->dstOffset, .bytes = r->size}; memcpy(c->data, staging + r->srcOffset, r->size);
}
/* PRODUCTION_BUFFERS */
static void draw(d3d_buffer *b, uint32_t offset, uint32_t bytes, unsigned char value) {
    gpu_command *c = &commands[command_count++]; *c = (gpu_command){.draw = 1,
        .buffer = (unsigned)(uintptr_t)((vk_buffer *)b->vk)->handle, .offset = offset, .bytes = bytes};
    memset(c->data, value, bytes);
}
static void fence(unsigned frame) {
    for (unsigned j = 0; j < command_count; ++j) {
        gpu_command *c = &commands[j]; unsigned char *data = geometry[c->buffer] + c->offset;
        if (c->draw) assert(!memcmp(data, c->data, c->bytes)); else memcpy(data, c->data, c->bytes);
    }
    command_count = 0; vk_run_cleanup(&vk.frames[frame]); stage_cursor = 0;
}
int main(void) {
    for (int index = 0; index <= 1; ++index) {
        d3d_buffer b = {.size = 64, .index = index}; unsigned char data[64]; memset(data, 7, sizeof data);
        d3d_vk_buffer_create(&b); d3d_vk_buffer_upload(&b, 0, 64, data); draw(&b, 0, 16, 7);
        memset(data, 9, sizeof data); d3d_vk_buffer_upload(&b, 32, 16, data); draw(&b, 0, 16, 7); draw(&b, 32, 16, 9);
        memset(data, 11, sizeof data); d3d_vk_buffer_upload(&b, 0, 16, data); draw(&b, 0, 16, 11);
        unsigned before = disposed; d3d_vk_buffer_free(&b); assert(!b.vk && disposed == before);
        assert(vk.frames[vk.index].cleanup); fence(vk.index); assert(disposed == before + 1);
        vk.index ^= 1;
    }
    assert(barriers == 12 && end_passes == 8); puts("RH10 Vulkan production kernels: ordered uploads/draws and fence retirement PASS");
    return 0;
}
