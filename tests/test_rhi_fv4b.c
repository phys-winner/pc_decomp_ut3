#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
typedef void ANativeWindow;
#define VK_KHR_ANDROID_SURFACE_EXTENSION_NAME "VK_KHR_android_surface"
/* STATE */
static char vk_failure[512], logged[128];
static uint32_t vk_instance_api, loader_api;
static uint32_t physical_api, requested_api;
static int vk_core11, has_extension, has_border, has_precise, has_features2, has_properties2;
static int queried, device_creates, expect_window;
static int has_maintenance = 1, has_negative_amd;
static int vk_open_dispatch(void) { return 1; }
static uint32_t vk_loader_version(void) { return loader_api; }
static int vk_new_surface(ANativeWindow *window) { assert(window); return 1; }
static int vk_driver_matches(VkPhysicalDevice physical, const VkPhysicalDeviceProperties *props)
{ (void)physical; (void)props; return 1; }
static const char *vk_driver_label(void) { return "mock"; }
static int vk_device_extension(VkPhysicalDevice physical, const char *name)
{
    (void)physical;
    if (!strcmp(name, VK_KHR_MAINTENANCE1_EXTENSION_NAME)) return has_maintenance;
    if (!strcmp(name, VK_AMD_NEGATIVE_VIEWPORT_HEIGHT_EXTENSION_NAME)) return has_negative_amd;
    return !strcmp(name, VK_KHR_SWAPCHAIN_EXTENSION_NAME) || has_extension;
}
static int vk_find_graphics(VkPhysicalDevice physical, uint32_t *family)
{ (void)physical; *family = 0; return 1; }
static uint32_t vk_memory_type(uint32_t mask, VkMemoryPropertyFlags flags)
{ (void)mask; (void)flags; return 0; }
static int vk_frame_init(vk_frame *frame, int profile) { (void)frame; (void)profile; return 1; }
static int vk_load_instance(VkInstance instance) { (void)instance; return 1; }
static int vk_load_device(VkDevice device) { (void)device; return 1; }
static void vk_context_destroy(void) { memset(&vk, 0, sizeof vk); }
static void void_log(const char *format, ...)
{ va_list args; va_start(args, format); vsnprintf(logged, sizeof logged, format, args); va_end(args); }
static void destroy_instance(VkInstance instance, const VkAllocationCallbacks *allocator)
{ (void)instance; (void)allocator; }
static void destroy_device(VkDevice device, const VkAllocationCallbacks *allocator)
{ (void)device; (void)allocator; }
static PFN_vkDestroyInstance mock_destroy_instance = destroy_instance;
static PFN_vkDestroyDevice mock_destroy_device = destroy_device;
#define vkDestroyInstance mock_destroy_instance
#define vkDestroyDevice mock_destroy_device
VKAPI_ATTR VkResult VKAPI_CALL vkCreateInstance(const VkInstanceCreateInfo *ci,
    const VkAllocationCallbacks *allocator, VkInstance *instance)
{
    (void)allocator;
    requested_api = ci->pApplicationInfo->apiVersion;
    assert(ci->enabledExtensionCount == (unsigned)(2*expect_window + (requested_api < VK_API_VERSION_1_1 && has_properties2)));
    *instance = (VkInstance)(uintptr_t)1; return VK_SUCCESS;
}
VKAPI_ATTR VkResult VKAPI_CALL vkEnumeratePhysicalDevices(VkInstance instance, uint32_t *count, VkPhysicalDevice *devices)
{ (void)instance; *count = 1; if (devices) devices[0] = (VkPhysicalDevice)(uintptr_t)2; return VK_SUCCESS; }
VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceProperties(VkPhysicalDevice physical, VkPhysicalDeviceProperties *props)
{
    (void)physical; memset(props, 0, sizeof *props); props->apiVersion = physical_api ? physical_api : loader_api;
    props->deviceType = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU; props->limits.maxVertexInputBindings = 16;
    strcpy(props->deviceName, "mock GPU");
}
VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceFeatures(VkPhysicalDevice physical, VkPhysicalDeviceFeatures *features)
{ (void)physical; memset(features, 0, sizeof *features); features->independentBlend = 1; features->occlusionQueryPrecise = has_precise; }
VKAPI_ATTR void VKAPI_CALL vkGetPhysicalDeviceMemoryProperties(VkPhysicalDevice physical, VkPhysicalDeviceMemoryProperties *props)
{ (void)physical; memset(props, 0, sizeof *props); }
VKAPI_ATTR void VKAPI_CALL vkGetDeviceQueue(VkDevice device, uint32_t family, uint32_t index, VkQueue *queue)
{ (void)device; (void)family; (void)index; *queue = (VkQueue)(uintptr_t)4; }
static void get_features2(VkPhysicalDevice physical, VkPhysicalDeviceFeatures2 *features)
{
    (void)physical; ++queried; assert(has_extension && has_features2);
    VkPhysicalDeviceCustomBorderColorFeaturesEXT *border = features->pNext;
    assert(border->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT);
    border->customBorderColors = has_border; border->customBorderColorWithoutFormat = 1;
}
static VkResult enumerate_instance_extensions(const char *layer, uint32_t *count, VkExtensionProperties *props)
{
    (void)layer; *count = has_properties2;
    if (props && has_properties2) strcpy(props[0].extensionName, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
    return VK_SUCCESS;
}
static PFN_vkVoidFunction vk_instance_proc(VkInstance instance, const char *name)
{
    (void)instance;
    if (!strcmp(name, "vkEnumerateInstanceExtensionProperties")) return (PFN_vkVoidFunction)enumerate_instance_extensions;
    assert(!strcmp(name, "vkGetPhysicalDeviceFeatures2") || !strcmp(name, "vkGetPhysicalDeviceFeatures2KHR"));
    return has_features2 ? (PFN_vkVoidFunction)get_features2 : NULL;
}
static int fixture_no_precise;
VKAPI_ATTR VkResult VKAPI_CALL vkCreateDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo *ci,
    const VkAllocationCallbacks *allocator, VkDevice *device)
{
    (void)physical; (void)allocator; ++device_creates;
    int custom = has_extension && has_border && has_features2 && (loader_api >= VK_API_VERSION_1_1 || has_properties2);
    assert(ci->pEnabledFeatures->occlusionQueryPrecise == (unsigned)(has_precise && !fixture_no_precise));
    assert(ci->pEnabledFeatures->independentBlend);
    unsigned negative = requested_api < VK_API_VERSION_1_1 || (physical_api ? physical_api : loader_api) < VK_API_VERSION_1_1;
    assert(ci->enabledExtensionCount == (unsigned)(expect_window + custom + negative));
    unsigned borders = 0, swaps = 0, maintenance = 0, amd = 0;
    for (unsigned i = 0; i < ci->enabledExtensionCount; ++i) {
        borders += !strcmp(ci->ppEnabledExtensionNames[i], VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME);
        swaps += !strcmp(ci->ppEnabledExtensionNames[i], VK_KHR_SWAPCHAIN_EXTENSION_NAME);
        maintenance += !strcmp(ci->ppEnabledExtensionNames[i], VK_KHR_MAINTENANCE1_EXTENSION_NAME);
        amd += !strcmp(ci->ppEnabledExtensionNames[i], VK_AMD_NEGATIVE_VIEWPORT_HEIGHT_EXTENSION_NAME);
    }
    assert(borders == (unsigned)custom && swaps == (unsigned)expect_window);
    assert(maintenance == (negative && has_maintenance));
    assert(amd == (negative && !has_maintenance && has_negative_amd));
    assert(!!ci->pNext == custom);
    if (custom) {
        const VkPhysicalDeviceCustomBorderColorFeaturesEXT *border = ci->pNext;
        assert(border->customBorderColors && !border->customBorderColorWithoutFormat && !border->pNext);
    }
    *device = (VkDevice)(uintptr_t)3; return VK_SUCCESS;
}
static int vk_no_precise_enabled(void) { return fixture_no_precise; }
/* INIT */
int main(void)
{
    fixture_no_precise = !!getenv("W6_NO_PRECISE");
    /* FV7.1: refuse plain 1.0, enable precisely one legal negative-height path. */
    if (getenv("FV7_CASE")) {
        loader_api = VK_API_VERSION_1_0;
        has_maintenance = has_negative_amd = 0;
        assert(!vk_context_init(NULL, 0, 0) && !device_creates);
        assert(strstr(vk_failure, "negative viewport"));
        has_maintenance = 1;
        assert(vk_context_init(NULL, 0, 0));
        vk_context_destroy(); has_maintenance = 0; has_negative_amd = 1;
        assert(vk_context_init(NULL, 0, 0));
        vk_context_destroy(); loader_api = VK_API_VERSION_1_1; has_negative_amd = 0;
        assert(vk_context_init(NULL, 0, 0));
        vk_context_destroy(); physical_api = VK_API_VERSION_1_0; has_negative_amd = 1;
        assert(!vk_context_init(NULL, 0, 0)); /* AMD cannot be enabled on a 1.1 instance. */
        has_maintenance = 1; assert(vk_context_init(NULL, 0, 0));
        puts("PASS FV7.1 plain-1.0 refusal / maintenance1 / AMD / core-1.1");
        return 0;
    }
    for (unsigned bits = 0; bits < 128; ++bits) {
        vk_context_destroy(); queried = device_creates = 0;
        has_extension = !!(bits & 1); has_border = !!(bits & 2); has_precise = !!(bits & 4);
        has_features2 = !!(bits & 8); has_properties2 = !!(bits & 16); expect_window = !!(bits & 32);
        loader_api = bits & 64 ? VK_API_VERSION_1_1 : VK_API_VERSION_1_0;
        assert(vk_context_init(expect_window ? (ANativeWindow *)(uintptr_t)1 : NULL, 0, 0));
        int custom = has_extension && has_border && has_features2 && (loader_api >= VK_API_VERSION_1_1 || has_properties2);
        assert(vk.custom_border == custom && vk.precise_occlusion == (has_precise && !fixture_no_precise) && device_creates == 1);
        assert(queried == (has_extension && has_features2 && (loader_api >= VK_API_VERSION_1_1 || has_properties2)));
        char expected[128]; snprintf(expected, sizeof expected, "[vk] custom-border=%d precise-occlusion=%d", custom, has_precise && !fixture_no_precise);
        assert(!strcmp(logged, expected));
    }
    puts("PASS optional Vulkan features: 128 extension/feature/query/WSI/API combinations select and enable correctly");
    return 0;
}
