/* Mock only the Vulkan API/staging boundary; run the production binding code. */
#include <vulkan/vulkan.h>
/* PRODUCTION_VK_PROGRAM */
typedef struct { VkImageView view, srgb; VkImageLayout layout; } vk_image;
typedef struct { vk_image *vk; int mips_dirty; } d3d_texture;
typedef struct { int unused; } vk_targets;
#define TEX_RT(t) (t)
static vk_image *dummy_texture[3];
static d3d_shader vk_screen_vertex;
static struct { int shadow_break; } vk_direct_qa;
static int vk_direct_mips_break(d3d_texture *t, vk_image *i) { (void)t; (void)i; return 0; }
static struct { VkDevice device; VkPhysicalDeviceProperties props; } vk;
static struct { uint64_t serial; } vk_frame_test = {1};
#define vk_current() (&vk_frame_test)
static uint8_t arena[1 << 20];
static unsigned arena_used, stage_calls;
static void vk_begin(void) {}
static int vk_target_alias(const vk_targets *t, vk_image *i) { (void)t; (void)i; return 0; }
static void d3d_generate_mips(d3d_texture *t) { (void)t; }
static void vk_transition(vk_image *i, VkImageLayout layout) { i->layout = layout; }
static VkSampler vk_get_sampler(const uint32_t *s, d3d_texture *t, vk_image *i)
{ (void)s; (void)t; (void)i; return (VkSampler)(uintptr_t)1; }
static void *vk_stage(VkDeviceSize bytes, VkDeviceSize alignment, VkBuffer *buffer, VkDeviceSize *offset)
{
    *buffer = (VkBuffer)(uintptr_t)1;
    arena_used = (arena_used + alignment - 1) & ~(alignment - 1);
    *offset = arena_used; arena_used += bytes; ++stage_calls;
    assert(arena_used <= sizeof arena); return arena + *offset;
}
static void vk_allocate_descriptors(unsigned count, const VkDescriptorSetLayout *layouts, VkDescriptorSet *sets, ...)
{ (void)layouts; for (unsigned i = 0; i < count; ++i) sets[i] = (VkDescriptorSet)(uintptr_t)(i + 1); }
VKAPI_ATTR void VKAPI_CALL vkUpdateDescriptorSets(VkDevice d, uint32_t n, const VkWriteDescriptorSet *w,
    uint32_t copies, const VkCopyDescriptorSet *c)
{ (void)d; (void)n; (void)w; (void)copies; (void)c; }
/* PRODUCTION_VK_BINDINGS */
static void test_vk(void)
{
    d3d_state s = {0}; RhiConstants c = {.data = &s.constants, .generation = 1, .stage = {1, 1}};
    vk.props.limits.minUniformBufferOffsetAlignment = 16;
    uint8_t vs[64] = {0}, ps[16] = {0}, other_vs[64] = {0}, other_ps[16] = {0};
    d3d_shader shader;
    vk_program p = {.vs = &shader};
    p.stage[0].uniform[0] = (vk_uniform_ref){0, 2, 30};
    p.stage[0].uniform[1] = (vk_uniform_ref){1, 1, 1};
    p.stage[0].uniform[2] = (vk_uniform_ref){2, 1, 2};
    p.stage[0].uniform_count = 3; p.stage[0].uniform_bytes = 64; p.stage[0].uniform_data = vs;
    p.stage[1].uniform[0] = (vk_uniform_ref){0, 1, 7};
    p.stage[1].uniform_count = 1; p.stage[1].uniform_bytes = 16; p.stage[1].uniform_data = ps;
    vk_targets targets; uint32_t offsets[2], old[2];
    assert(vk_draw_bindings(&p, &s, &c, &targets, offsets, 0) == 2 && stage_calls == 2);
    memcpy(old, offsets, sizeof old);
    vk_draw_bindings(&p, &s, &c, &targets, offsets, 0); assert(stage_calls == 2);
    uint32_t vector[4] = {1, 2, 3, 0x7fc01234};
    rhi_constants_write(&c, 0, 31, 1, vector, 0);
    vk_draw_bindings(&p, &s, &c, &targets, offsets, 0);
    assert(stage_calls == 3 && offsets[1] == old[1] && offsets[0] != old[0]);
    uint8_t zero[64] = {0}; assert(!memcmp(arena + old[0], zero, 64)); /* Earlier draw immutable. */
    assert(!memcmp(arena + offsets[0] + 16, vector, 16));
    vk_program q = p; q.constant_owner = NULL;
    q.stage[0].uniform_data = other_vs; q.stage[1].uniform_data = other_ps;
    q.stage[0].serial = q.stage[1].serial = 0;
    vk_draw_bindings(&q, &s, &c, &targets, offsets, 0); assert(stage_calls == 5);
    rhi_constants_write(&c, 0, 100, 1, vector, 0); /* Undeclared register: both programs skip. */
    vk_draw_bindings(&p, &s, &c, &targets, offsets, 0);
    vk_draw_bindings(&q, &s, &c, &targets, offsets, 0); assert(stage_calls == 5);
    vector[0] = 9; rhi_constants_write(&c, 0, 30, 1, vector, 0);
    vk_draw_bindings(&q, &s, &c, &targets, offsets, 0);
    vk_draw_bindings(&p, &s, &c, &targets, offsets, 0);
    assert(stage_calls == 7 && !memcmp(arena + offsets[0], vector, 16));
    int32_t boolean = 2; rhi_constants_write(&c, 2, 2, 1, &boolean, 0);
    vk_draw_bindings(&p, &s, &c, &targets, offsets, 0); assert(stage_calls == 8);
    boolean = -7; rhi_constants_write(&c, 2, 2, 1, &boolean, 0);
    vk_draw_bindings(&p, &s, &c, &targets, offsets, 0); assert(stage_calls == 8);
    ++vk_frame_test.serial;
    vk_draw_bindings(&p, &s, &c, &targets, offsets, 0); assert(stage_calls == 10);
    /* Reset the backend and replay identical S; Vulkan must stage it again. */
    uint32_t replay[4] = {0x111u, 0x222u, 0x333u, 0x444u};
    rhi_constants_write(&c, 0, 30, 1, replay, 0);
    vk_draw_bindings(&p, &s, &c, &targets, offsets, 0);
    unsigned reset_calls = stage_calls; ++vk_frame_test.serial; rhi_constants_invalidate(&c);
    rhi_constants_write(&c, 0, 30, 1, replay, 0);
    vk_draw_bindings(&p, &s, &c, &targets, offsets, 0);
    assert(stage_calls > reset_calls);
    /* POSITIONT c0 is viewport-derived and changes independently of constants. */
    p.vs = &vk_screen_vertex; p.stage[0].uniform[0] = (vk_uniform_ref){0, 1, 0};
    p.stage[0].uniform_count = 1; p.stage[0].uniform_bytes = 16; p.stage[0].seen = 0;
    s.viewport[2] = 320; s.viewport[3] = 240;
    vk_draw_bindings(&p, &s, &c, &targets, offsets, 0); unsigned calls = stage_calls;
    vk_draw_bindings(&p, &s, &c, &targets, offsets, 0); assert(stage_calls == calls);
    s.viewport[0] = 10;
    vk_draw_bindings(&p, &s, &c, &targets, offsets, 0); assert(stage_calls == calls + 1);
}
