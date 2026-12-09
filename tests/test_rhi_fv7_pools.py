"""FV7 descriptor capacity, pool growth and fenced reuse against production code."""
from pathlib import Path
import os
import subprocess
import tempfile
from fv7_runtime import run

ROOT = Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
backend = Path(os.environ.get("FV7_BASELINE", ROOT / "android/host"))
draw = (backend / "rhi_vk_draw.inc").read_text()
renderer = (backend / "rhi_vulkan.c").read_text()

def function(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end] + "\n"

fixture = r'''
#include <vulkan/vulkan.h>
#include <assert.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
enum { VK_FRAME_COUNT = 3 };
typedef struct { int unused; } vk_frame;
static struct { VkDevice device; unsigned index; vk_frame frames[3]; } vk;
/* TYPES */
static vk_descriptors *descriptor_pools[3], *descriptor_current[3];
static uint64_t vk_descriptor_growth;
static uint32_t vk_descriptor_peak[3], vk_descriptor_used[3][3];
static void void_log(const char *s, ...) { (void)s; }
static void void_fatal(const char *s, ...) { (void)s; abort(); }
static void vk_require(VkResult r, const char *s) { (void)s; assert(r == VK_SUCCESS); }
static void vk_read_queries(vk_frame *f) { (void)f; }
static struct { uint32_t sets, images, ubos, used[3]; } pools[32];
static unsigned created, allocated, need_images = 16, need_ubos;
static VkResult inject;
VKAPI_ATTR VkResult VKAPI_CALL vkCreateDescriptorPool(VkDevice d, const VkDescriptorPoolCreateInfo *ci,
    const VkAllocationCallbacks *a, VkDescriptorPool *out)
{
    (void)d; (void)a; unsigned i = ++created; assert(i < 32);
    pools[i].sets = ci->maxSets;
    for (unsigned j = 0; j < ci->poolSizeCount; ++j) {
        if (ci->pPoolSizes[j].type == VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER) pools[i].images = ci->pPoolSizes[j].descriptorCount;
        if (ci->pPoolSizes[j].type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) pools[i].ubos = ci->pPoolSizes[j].descriptorCount;
    }
    *out = (VkDescriptorPool)(uintptr_t)i; return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkAllocateDescriptorSets(VkDevice d, const VkDescriptorSetAllocateInfo *ai, VkDescriptorSet *out)
{
    (void)d; unsigned i = (unsigned)(uintptr_t)ai->descriptorPool;
    /* Vulkan 1.0 precondition, checked BEFORE returning any pool error. */
    assert(ai->descriptorSetCount <= pools[i].sets - pools[i].used[0]);
    assert(need_images <= pools[i].images - pools[i].used[1]);
    assert(need_ubos <= pools[i].ubos - pools[i].used[2]);
    if (inject) { VkResult r = inject; inject = VK_SUCCESS; return r; }
    pools[i].used[0] += ai->descriptorSetCount; pools[i].used[1] += need_images; pools[i].used[2] += need_ubos;
    for (unsigned j = 0; j < ai->descriptorSetCount; ++j) out[j] = (VkDescriptorSet)(uintptr_t)++allocated;
    return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkResetDescriptorPool(VkDevice d, VkDescriptorPool p, VkDescriptorPoolResetFlags f)
{ (void)d; (void)f; memset(pools[(uintptr_t)p].used, 0, sizeof pools[0].used); return VK_SUCCESS; }
/* FUNCTIONS */
int main(void)
{
    VkDescriptorSetLayout layouts[4] = {0}; VkDescriptorSet sets[4];
    for (unsigned i = 0; i < 513; ++i) { /* ALLOCATE */ }
    assert(created == 2 && allocated == 513);
    vk_recycle(&vk.frames[0]);
    assert(vk_descriptor_peak[1] == 513 * 16);
    unsigned before = created;
    for (unsigned i = 0; i < 513; ++i) { /* ALLOCATE */ }
    assert(created == before);
    need_images = 0; need_ubos = 2;
    for (unsigned i = 0; i < 1100; ++i) { /* ALLOCATE */ }
    inject = VK_ERROR_FRAGMENTED_POOL; { /* ALLOCATE */ }
    inject = VK_ERROR_OUT_OF_POOL_MEMORY; { /* ALLOCATE */ }
    assert(allocated == 2128 && vk_descriptor_growth == created);
    vk_recycle(&vk.frames[0]);
    vk.index = 1; need_images = 16; need_ubos = 0;
    { /* ALLOCATE */ }
    assert(pools[created].images >= 513 * 16 && pools[created].ubos >= 2204);
    for (unsigned slot = 0; slot < 3; ++slot) while (descriptor_pools[slot]) {
        vk_descriptors *p = descriptor_pools[slot]; descriptor_pools[slot] = p->next; free(p);
    }
    puts("PASS FV7.2 16-sampler draw 513, UBO exhaustion, both pool errors, fenced chain reset and measured peaks");
}
'''
fixture = fixture.replace("/* TYPES */", draw[draw.index("typedef struct vk_descriptors {"):draw.index("typedef struct vk_sampler {")])
fixture = fixture.replace("/* FUNCTIONS */", function(draw, "static VkDescriptorPool vk_descriptor_pool(") +
                          function(draw, "static void vk_allocate_descriptors(") + function(renderer, "static void vk_recycle("))
args = ", need_images, need_ubos" if "uint32_t samplers_needed" in draw else ""
fixture = fixture.replace("/* ALLOCATE */", f"vk_allocate_descriptors(1, layouts, sets{args});")
with tempfile.TemporaryDirectory(prefix="ut3-fv7-pools-") as temp:
    path, binary = Path(temp) / "test.c", Path(temp) / "test"
    path.write_text(fixture)
    flags = ["cc", "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror", "-Wno-unused-variable", "-Wno-unused-function",
             "-I" + str(_SL5 / "reference/dxvk/include/vulkan/include")]
    for sanitizer in ([], ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]):
        subprocess.run([*flags, *sanitizer, str(path), "-o", str(binary)], check=True)
        run(binary)
