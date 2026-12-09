#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>
#include <sys/system_properties.h>
/* The launcher base (tools/build_android.py adds its native folder to this file's include path): the
 * game loads its Vulkan driver through the same entry point as the launcher's driver check. */
#include "panvk_identity.h"
#include "replacements/vulkan_driver.h"

enum { VK_DRIVER_SYSTEM, VK_DRIVER_TURNIP, VK_DRIVER_PANVK };
#define UT3_TURNIP_DRIVER "libut3_turnip.so"

static PFN_vkGetInstanceProcAddr vk_instance_proc;
static PFN_vkCreateInstance vkCreateInstance;
static int vk_driver_mode;            /* the driver the launcher selected */
static int vk_core11;                 /* instance and device are Vulkan 1.1: the *2 queries are loaded */
static uint32_t vk_instance_api;
static char vk_driver_path[1024];     /* the external driver library; empty for the system driver */
static char vk_failure[512];          /* why this Vulkan mode did not start */

#define VK_INSTANCE_FUNCTION(name) static PFN_##name name;
#define VK_DEVICE_FUNCTION(name) static PFN_##name name;
#define VK_INSTANCE_FUNCTION_11(name) static PFN_##name name;
#define VK_DEVICE_FUNCTION_11(name) static PFN_##name name;
#include "rhi_vk_entrypoints.inc"
#undef VK_INSTANCE_FUNCTION
#undef VK_DEVICE_FUNCTION
#undef VK_INSTANCE_FUNCTION_11
#undef VK_DEVICE_FUNCTION_11

static const char *vk_driver_label(void)
{
    return vk_driver_mode == VK_DRIVER_TURNIP ? "Turnip" : vk_driver_mode == VK_DRIVER_PANVK ? "PanVK" : "system";
}

/* System, Turnip or PanVK. An external driver is the one the launcher probed: the bundled library of
 * the native library folder, or the player's own (PORT_TURNIP_DRIVER / PORT_PANVK_DRIVER, a full path).
 * The system driver's version plays no part in loading an external one. */
static int vk_open_dispatch(void)
{
    const char *driver = getenv("UT3_VULKAN_DRIVER");
    vk_driver_mode = driver && !strcmp(driver, "turnip") ? VK_DRIVER_TURNIP :
                     driver && !strcmp(driver, "panvk") ? VK_DRIVER_PANVK : VK_DRIVER_SYSTEM;
    vk_driver_path[0] = 0;
    vk_instance_proc = NULL;
    if (vk_driver_mode == VK_DRIVER_SYSTEM) {
        vk_instance_proc = port_open_system_vulkan();
        if (!vk_instance_proc) snprintf(vk_failure, sizeof vk_failure, "no system Vulkan loader");
    } else {
        int panvk = vk_driver_mode == VK_DRIVER_PANVK;
        Dl_info app;
        const char *slash = dladdr((void *)vk_open_dispatch, &app) && app.dli_fname ? strrchr(app.dli_fname, '/') : NULL;
        char directory[1024];
        const char *custom = getenv(panvk ? "PORT_PANVK_DRIVER" : "PORT_TURNIP_DRIVER");
        if (custom && !*custom) custom = NULL;
        const char *name = custom ? custom : panvk ? PORT_PANVK_DRIVER : UT3_TURNIP_DRIVER;
        const char *page_error = panvk ? port_panvk_page_size_error(!custom) : NULL;
        if (!slash || snprintf(directory, sizeof directory, "%.*s", (int)(slash - app.dli_fname), app.dli_fname) >= (int)sizeof directory)
            snprintf(vk_failure, sizeof vk_failure, "native library directory unknown");
        else if (custom && custom[0] != '/')
            snprintf(vk_failure, sizeof vk_failure, "the external Vulkan driver path must be absolute");
        else if (page_error || (panvk && access("/dev/mali0", R_OK | W_OK)))
            snprintf(vk_failure, sizeof vk_failure, "%s", page_error ? page_error : "PanVK requires an accessible Mali GPU (/dev/mali0)");
        else if (snprintf(vk_driver_path, sizeof vk_driver_path, "%s%s%s", custom ? "" : directory, custom ? "" : "/", name) >=
                 (int)sizeof vk_driver_path) {
            vk_driver_path[0] = 0;
            snprintf(vk_failure, sizeof vk_failure, "Vulkan driver path too long");
        } else {
            char product[PROP_VALUE_MAX];
            /* The begonia (Redmi Note 8 Pro) gralloc cannot display the image layout PanVK otherwise selects. */
            if (panvk && __system_property_get("ro.product.device", product) > 0 && !strcmp(product, "begonia"))
                setenv("MESA_GRALLOC_LINEAR", "1", 0);
            vk_instance_proc = port_open_vulkan_driver(directory, name, vk_failure, sizeof vk_failure);
        }
    }
    vkCreateInstance = vk_instance_proc ? (PFN_vkCreateInstance)vk_instance_proc(VK_NULL_HANDLE, "vkCreateInstance") : NULL;
    if (vk_instance_proc && !vkCreateInstance) snprintf(vk_failure, sizeof vk_failure, "incomplete Vulkan loader");
    return vkCreateInstance != NULL;
}

/* Vulkan 1.0 loaders have no vkEnumerateInstanceVersion. */
static uint32_t vk_loader_version(void)
{
    PFN_vkEnumerateInstanceVersion version =
        (PFN_vkEnumerateInstanceVersion)vk_instance_proc(VK_NULL_HANDLE, "vkEnumerateInstanceVersion");
    uint32_t api = VK_API_VERSION_1_0;
    if (version && version(&api) != VK_SUCCESS) api = VK_API_VERSION_1_0;
    return api;
}

static int vk_load_instance(VkInstance instance)
{
    int available = 1;
#define VK_INSTANCE_FUNCTION(name) \
    name = (PFN_##name)vk_instance_proc(instance, #name); \
    if (!name) { void_log("[vk] missing Vulkan entry point %s", #name); available = 0; }
#define VK_INSTANCE_FUNCTION_11(name) \
    name = vk_instance_api >= VK_API_VERSION_1_1 ? (PFN_##name)vk_instance_proc(instance, #name) : NULL;
#define VK_DEVICE_FUNCTION(name)
#define VK_DEVICE_FUNCTION_11(name)
#include "rhi_vk_entrypoints.inc"
#undef VK_INSTANCE_FUNCTION
#undef VK_DEVICE_FUNCTION
#undef VK_INSTANCE_FUNCTION_11
#undef VK_DEVICE_FUNCTION_11
    if (!available) snprintf(vk_failure, sizeof vk_failure, "the driver lacks Vulkan 1.0 instance functions");
    return available;
}

static int vk_load_device(VkDevice device)
{
    int available = 1;
#define VK_INSTANCE_FUNCTION(name)
#define VK_INSTANCE_FUNCTION_11(name)
#define VK_DEVICE_FUNCTION(name) \
    name = (PFN_##name)vkGetDeviceProcAddr(device, #name); \
    if (!name) { void_log("[vk] missing Vulkan entry point %s", #name); available = 0; }
#define VK_DEVICE_FUNCTION_11(name) \
    name = vk_core11 ? (PFN_##name)vkGetDeviceProcAddr(device, #name) : NULL; \
    if (vk_core11 && !name) vk_core11 = 0;
#include "rhi_vk_entrypoints.inc"
#undef VK_INSTANCE_FUNCTION
#undef VK_DEVICE_FUNCTION
#undef VK_INSTANCE_FUNCTION_11
#undef VK_DEVICE_FUNCTION_11
    if (!available) snprintf(vk_failure, sizeof vk_failure, "the driver lacks Vulkan 1.0 device functions");
    return available;
}

static VkDriverId vk_driver_id(VkPhysicalDevice physical, const VkPhysicalDeviceProperties *props)
{
    if (!vkGetPhysicalDeviceProperties2 || props->apiVersion < VK_API_VERSION_1_2) return (VkDriverId)0;
    VkPhysicalDeviceDriverProperties driver = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 properties = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &driver};
    vkGetPhysicalDeviceProperties2(physical, &properties);
    return driver.driverID;
}

/* The selected external driver really is the one that answers: the same identity test as the launcher's
 * driver check (vulkan_probe.c). A system driver that answered instead is refused, never used silently. */
static int vk_driver_matches(VkPhysicalDevice physical, const VkPhysicalDeviceProperties *props)
{
    if (vk_driver_mode == VK_DRIVER_SYSTEM) return 1;
    VkDriverId id = vk_driver_id(physical, props);
    int identity = vk_driver_mode == VK_DRIVER_PANVK ? props->vendorID == 0x13B5 && id == VK_DRIVER_ID_MESA_PANVK
                                                     : port_vulkan_is_turnip(props, id);
    return identity && port_vulkan_driver_mapped(vk_driver_path);
}
