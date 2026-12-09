/* Vulkan resources and commands live on the render thread. A frame slot
 * recycles its command pool, staging and deferred frees after its fence. */
#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>
#include <android/native_window.h>

enum { VK_FRAME_COUNT = 3, VK_QUERY_CAPACITY = 4096 };
enum vk_pass_break {
    VK_BREAK_DEPTH, VK_BREAK_COLOR, VK_BREAK_QUERY, VK_BREAK_UPLOAD_TRANSITION,
    VK_BREAK_PRESENT, VK_BREAK_OTHER, VK_BREAK_COUNT
};

typedef struct { VkDeviceSize offset, size; } vk_range;
typedef struct vk_block {
    struct vk_block *next;
    VkDeviceMemory memory;
    VkDeviceSize size;
    uint8_t *map;
    uint32_t type, live;
    int linear, dedicated;
    vk_range *free;
    uint32_t free_count, free_capacity;
} vk_block;

typedef struct {
    vk_block *block;
    VkDeviceSize offset, size;
} vk_allocation;

typedef struct {
    VkBuffer handle;
    vk_allocation storage;
} vk_buffer;

typedef struct vk_staging {
    struct vk_staging *next;
    vk_buffer buffer;
    VkDeviceSize size, used;
} vk_staging;

typedef struct vk_cleanup {
    struct vk_cleanup *next;
    void (*destroy)(void *);
    void *object;
} vk_cleanup;

typedef struct {
    VkCommandPool pool;
    VkCommandBuffer commands;
    VkFence complete;
    VkSemaphore acquired;
    VkQueryPool queries, timestamps;
    vk_staging *staging;
    vk_cleanup *cleanup;
    int submitted;
    int timing_pending;
    uint64_t serial;
    uint32_t next_query, reset_queries;
} vk_frame;

static struct {
    VkInstance instance;
    VkPhysicalDevice physical;
    VkPhysicalDeviceProperties props;
    VkPhysicalDeviceFeatures features;
    VkPhysicalDeviceCustomBorderColorFeaturesEXT border_features;
    int custom_border, precise_occlusion, negative_viewport_amd;
    VkPhysicalDeviceMemoryProperties memory;
    VkDevice device;
    VkQueue queue;
    uint32_t family, timestamp_bits;
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;
    VkExtent2D extent;
    struct { VkImage image; VkImageView view; VkSemaphore ready; } *display;
    uint32_t image_count;
    VkFormat display_format;
    int direct_supported;
    VkSemaphore acquire_wait; /* consumed by the first submission touching an acquired image */
    void (*drop_display)(void);
    int rebuild_swapchain;
    vk_frame frames[VK_FRAME_COUNT];
    unsigned index;
    int recording;
    uint64_t next_serial, completed, submitted_serial;
    uint64_t submissions, timing_count;
    double gpu_ns;
    int gpu_profile;
    int separate_depth_clear;
    struct {
        uint64_t passes, layout_breaks, upload_breaks, release_breaks, geometry_breaks, geometry_bytes;
        uint64_t streamed_bytes, query_resets, query_pass_breaks;
        uint64_t loads, clears, load_discards, stores, store_discards;
        uint64_t direct_presents, blit_presents;
        uint64_t pass_ends[VK_BREAK_COUNT]; /* actual vkCmdEndRenderPass calls, one reason each */
    } work;
    void (*recycle)(vk_frame *);
    vk_block *blocks;
} vk;

static VkDeviceSize vk_align(VkDeviceSize n, VkDeviceSize alignment)
{
    return (n + alignment - 1u) & ~(alignment - 1u);
}

static void vk_require(VkResult result, const char *where)
{
    if (result == VK_ERROR_DEVICE_LOST && ut3_renderer_failed) {
        /* the device cannot be used again: the launcher's renderer failure, the game ends (renderer_failure.h) */
        char reason[200];
        snprintf(reason, sizeof reason, "Vulkan %s: VK_ERROR_DEVICE_LOST (-4)", where);
        ut3_renderer_failed(reason, 1);
    }
    if (result != VK_SUCCESS) void_fatal("Vulkan %s failed (%d)", where, (int)result);
}

static uint32_t vk_memory_type(uint32_t mask, VkMemoryPropertyFlags flags)
{
    for (uint32_t i = 0; i < vk.memory.memoryTypeCount; ++i)
        if ((mask & (1u << i)) && (vk.memory.memoryTypes[i].propertyFlags & flags) == flags) return i;
    return UINT32_MAX;
}

static void vk_insert_free(vk_block *b, unsigned at, vk_range added)
{
    if (b->free_count == b->free_capacity) {
        uint32_t capacity = b->free_capacity ? b->free_capacity * 2 : 16;
        vk_range *grown = realloc(b->free, capacity * sizeof *grown);
        if (!grown) void_fatal("Vulkan free ranges exhausted host memory");
        b->free = grown;
        b->free_capacity = capacity;
    }
    memmove(b->free + at + 1, b->free + at, (b->free_count - at) * sizeof *b->free);
    b->free[at] = added;
    ++b->free_count;
}

static int vk_take(vk_block *b, VkDeviceSize size, VkDeviceSize align, VkDeviceSize *offset)
{
    for (unsigned i = 0; i < b->free_count; ++i) {
        vk_range r = b->free[i];
        VkDeviceSize at = vk_align(r.offset, align), prefix = at - r.offset;
        if (prefix > r.size || size > r.size - prefix) continue;
        VkDeviceSize tail = r.size - prefix - size;
        if (prefix) {
            b->free[i].size = prefix;
            if (tail) vk_insert_free(b, i + 1, (vk_range){at + size, tail});
        } else if (tail) {
            b->free[i] = (vk_range){at + size, tail};
        } else {
            --b->free_count;
            memmove(b->free + i, b->free + i + 1, (b->free_count - i) * sizeof *b->free);
        }
        *offset = at;
        ++b->live;
        return 1;
    }
    return 0;
}

static void vk_destroy_block(vk_block *b)
{
    if (b->map) vkUnmapMemory(vk.device, b->memory);
    if (b->memory) vkFreeMemory(vk.device, b->memory, NULL);
    free(b->free);
    free(b);
}

static int vk_alloc(const VkMemoryRequirements *req, VkMemoryPropertyFlags flags, int linear,
                    const VkMemoryDedicatedAllocateInfo *object, int must_dedicate, vk_allocation *out)
{
    uint32_t type = vk_memory_type(req->memoryTypeBits, flags);
    if (type == UINT32_MAX) return 0;
    VkDeviceSize chunk = flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT ? 8u << 20 : 32u << 20;
    int dedicated = must_dedicate || req->size >= chunk / 2;
    VkDeviceSize at;
    if (!dedicated)
        for (vk_block *b = vk.blocks; b; b = b->next)
            if (b->type == type && b->linear == linear && !b->dedicated &&
                (!(flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) || b->map) &&
                vk_take(b, req->size, req->alignment, &at)) {
                *out = (vk_allocation){b, at, req->size};
                return 1;
            }

    vk_block *b = calloc(1, sizeof *b);
    if (!b) return 0;
    b->size = dedicated ? req->size : chunk;
    b->type = type;
    b->linear = linear;
    b->dedicated = dedicated;
    VkMemoryAllocateInfo ai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = dedicated ? object : NULL, .allocationSize = b->size, .memoryTypeIndex = type};
    if (vkAllocateMemory(vk.device, &ai, NULL, &b->memory) != VK_SUCCESS ||
        ((flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) &&
         vkMapMemory(vk.device, b->memory, 0, b->size, 0, (void **)&b->map) != VK_SUCCESS)) {
        vk_destroy_block(b);
        return 0;
    }
    vk_insert_free(b, 0, (vk_range){0, b->size});
    if (!vk_take(b, req->size, req->alignment, &at)) void_fatal("Vulkan allocation exceeds new block");
    b->next = vk.blocks;
    vk.blocks = b;
    *out = (vk_allocation){b, at, req->size};
    return 1;
}

static void vk_release(vk_allocation *a)
{
    vk_block *b = a->block;
    if (!b) return;
    a->block = NULL;
    if (--b->live == 0) {
        vk_block **at = &vk.blocks;
        while (*at != b) at = &(*at)->next;
        *at = b->next;
        vk_destroy_block(b);
        return;
    }
    unsigned i = 0;
    while (i < b->free_count && b->free[i].offset < a->offset) ++i;
    vk_insert_free(b, i, (vk_range){a->offset, a->size});
    if (i && b->free[i - 1].offset + b->free[i - 1].size == a->offset) --i;
    while (i + 1 < b->free_count && b->free[i].offset + b->free[i].size == b->free[i + 1].offset) {
        b->free[i].size += b->free[i + 1].size;
        --b->free_count;
        memmove(b->free + i + 1, b->free + i + 2, (b->free_count - i - 1) * sizeof *b->free);
    }
}

static void vk_buffer_dispose(vk_buffer *b)
{
    if (b->handle) vkDestroyBuffer(vk.device, b->handle, NULL);
    vk_release(&b->storage);
    memset(b, 0, sizeof *b);
}

static int vk_make_buffer(VkDeviceSize bytes, VkBufferUsageFlags usage, VkMemoryPropertyFlags flags, vk_buffer *b)
{
    VkBufferCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = bytes, .usage = usage};
    if (!bytes || vkCreateBuffer(vk.device, &ci, NULL, &b->handle) != VK_SUCCESS) return 0;
    VkBufferMemoryRequirementsInfo2 ri = {.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_REQUIREMENTS_INFO_2, .buffer = b->handle};
    VkMemoryDedicatedRequirements dedicated = {.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
    VkMemoryRequirements2 req = {.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2, .pNext = &dedicated};
    /* Vulkan 1.0 has neither the query nor the dedicated-allocation structure: plain requirements. */
    if (vk_core11) vkGetBufferMemoryRequirements2(vk.device, &ri, &req);
    else vkGetBufferMemoryRequirements(vk.device, b->handle, &req.memoryRequirements);
    VkMemoryDedicatedAllocateInfo object = {.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .buffer = b->handle};
    if (vk_alloc(&req.memoryRequirements, flags, 1, vk_core11 ? &object : NULL, dedicated.requiresDedicatedAllocation, &b->storage) &&
        vkBindBufferMemory(vk.device, b->handle, b->storage.block->memory, b->storage.offset) == VK_SUCCESS) return 1;
    vk_buffer_dispose(b);
    return 0;
}

static uint8_t *vk_buffer_map(vk_buffer *b) { return b->storage.block->map + b->storage.offset; }

static vk_frame *vk_current(void) { return &vk.frames[vk.index]; }
static VkCommandBuffer vk_begin(void);

static void vk_run_cleanup(vk_frame *frame)
{
    while (frame->cleanup) {
        vk_cleanup *entry = frame->cleanup;
        frame->cleanup = entry->next;
        entry->destroy(entry->object);
        free(entry);
    }
}

static void vk_defer(void (*destroy)(void *), void *object)
{
    vk_begin();
    vk_cleanup *entry = malloc(sizeof *entry);
    if (!entry) void_fatal("Vulkan deferred destruction exhausted host memory");
    vk_frame *f = vk_current();
    *entry = (vk_cleanup){f->cleanup, destroy, object};
    f->cleanup = entry;
}

static int vk_device_extension(VkPhysicalDevice physical, const char *name)
{
    uint32_t count = 0;
    if (vkEnumerateDeviceExtensionProperties(physical, NULL, &count, NULL) != VK_SUCCESS || !count) return 0;
    VkExtensionProperties *exts = malloc(count * sizeof *exts);
    if (!exts) return 0;
    int found = 0;
    if (vkEnumerateDeviceExtensionProperties(physical, NULL, &count, exts) == VK_SUCCESS)
        for (unsigned i = 0; i < count; ++i) found |= !strcmp(exts[i].extensionName, name);
    free(exts);
    return found;
}

static int vk_find_graphics(VkPhysicalDevice physical, uint32_t *family)
{
    uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, NULL);
    if (!count) return 0;
    VkQueueFamilyProperties *queues = malloc(count * sizeof *queues);
    if (!queues) return 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, queues);
    int found = 0;
    for (uint32_t i = 0; i < count; ++i) {
        if (!queues[i].queueCount || !(queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) continue;
        VkBool32 present = VK_TRUE;
        if (vk.surface && vkGetPhysicalDeviceSurfaceSupportKHR(physical, i, vk.surface, &present) != VK_SUCCESS) continue;
        if (!present) continue;
        *family = i;
        vk.timestamp_bits = queues[i].timestampValidBits;
        found = 1;
        break;
    }
    free(queues);
    return found;
}

static int vk_new_surface(ANativeWindow *window)
{
    VkAndroidSurfaceCreateInfoKHR ci = {.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR, .window = window};
    return vkCreateAndroidSurfaceKHR(vk.instance, &ci, NULL, &vk.surface) == VK_SUCCESS;
}

static int vk_frame_init(vk_frame *f, int gpu_profile)
{
    VkCommandPoolCreateInfo pool = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, .queueFamilyIndex = vk.family};
    VkFenceCreateInfo fence = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkSemaphoreCreateInfo sem = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkQueryPoolCreateInfo query = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
        .queryType = VK_QUERY_TYPE_OCCLUSION, .queryCount = VK_QUERY_CAPACITY};
    if (vkCreateCommandPool(vk.device, &pool, NULL, &f->pool) != VK_SUCCESS) return 0;
    VkCommandBufferAllocateInfo commands = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = f->pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    if (vkAllocateCommandBuffers(vk.device, &commands, &f->commands) != VK_SUCCESS) return 0;
    if (!(vkCreateFence(vk.device, &fence, NULL, &f->complete) == VK_SUCCESS &&
        vkCreateSemaphore(vk.device, &sem, NULL, &f->acquired) == VK_SUCCESS &&
        vkCreateQueryPool(vk.device, &query, NULL, &f->queries) == VK_SUCCESS)) return 0;
    f->reset_queries = VK_QUERY_CAPACITY;
    if (gpu_profile && vk.timestamp_bits) {
        query.queryType = VK_QUERY_TYPE_TIMESTAMP;
        query.queryCount = 2;
        if (vkCreateQueryPool(vk.device, &query, NULL, &f->timestamps) != VK_SUCCESS) f->timestamps = VK_NULL_HANDLE;
    }
    return 1;
}

static void vk_drop_swapchain(void)
{
    if (vk.drop_display) vk.drop_display();
    for (uint32_t i = 0; i < vk.image_count; ++i) {
        if (vk.display[i].view) vkDestroyImageView(vk.device, vk.display[i].view, NULL);
        if (vk.display[i].ready) vkDestroySemaphore(vk.device, vk.display[i].ready, NULL);
    }
    free(vk.display);
    vk.display = NULL;
    vk.image_count = 0;
    vk.direct_supported = 0;
    if (vk.swapchain) vkDestroySwapchainKHR(vk.device, vk.swapchain, NULL);
    vk.swapchain = VK_NULL_HANDLE;
}

static void vk_context_destroy(void)
{
    if (vk.device) {
        vkDeviceWaitIdle(vk.device);
        vk_drop_swapchain();
        for (unsigned i = 0; i < VK_FRAME_COUNT; ++i) {
            vk_frame *f = &vk.frames[i];
            vk_run_cleanup(f);
            while (f->staging) {
                vk_staging *s = f->staging;
                f->staging = s->next;
                vk_buffer_dispose(&s->buffer);
                free(s);
            }
            if (f->queries) vkDestroyQueryPool(vk.device, f->queries, NULL);
            if (f->timestamps) vkDestroyQueryPool(vk.device, f->timestamps, NULL);
            if (f->acquired) vkDestroySemaphore(vk.device, f->acquired, NULL);
            if (f->complete) vkDestroyFence(vk.device, f->complete, NULL);
            if (f->pool) vkDestroyCommandPool(vk.device, f->pool, NULL);
        }
        vkDestroyDevice(vk.device, NULL);
    }
    if (vk.surface) vkDestroySurfaceKHR(vk.instance, vk.surface, NULL);
    if (vk.instance) vkDestroyInstance(vk.instance, NULL);
    memset(&vk, 0, sizeof vk);
}

/* The renderer needs Vulkan 1.0 with independent blending and 16 vertex
 * bindings; Vulkan 1.1 only improves the memory queries (dedicated allocations). force_api10 runs the
 * 1.0 path on any driver (userdata/vulkan-api10), which is how that path is checked on new devices. */
static int vk_no_precise_enabled(void);

static int vk_context_init(ANativeWindow *window, int gpu_profile, int force_api10)
{
    int no_precise = vk_no_precise_enabled();
    VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "UT3",
        .apiVersion = VK_API_VERSION_1_0};
    const char *surfaces[3] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
    VkInstanceCreateInfo instance = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app,
        .enabledExtensionCount = window ? 2 : 0, .ppEnabledExtensionNames = surfaces};
    VkPhysicalDevice *devices = NULL;
    uint32_t count = 0;
    vk_failure[0] = 0;
    if (!vk_open_dispatch()) goto fail;
    vk_instance_api = force_api10 || vk_loader_version() < VK_API_VERSION_1_1 ? VK_API_VERSION_1_0 : VK_API_VERSION_1_1;
    app.apiVersion = vk_instance_api;
    /* Query extension features on the Vulkan 1.0 path as well. */
    int query_features2 = vk_instance_api >= VK_API_VERSION_1_1;
    if (vk_instance_api < VK_API_VERSION_1_1) {
        PFN_vkEnumerateInstanceExtensionProperties enumerate = (PFN_vkEnumerateInstanceExtensionProperties)
            vk_instance_proc(VK_NULL_HANDLE, "vkEnumerateInstanceExtensionProperties");
        uint32_t extensions = 0;
        if (enumerate && enumerate(NULL, &extensions, NULL) == VK_SUCCESS) {
            VkExtensionProperties *props = calloc(extensions, sizeof *props);
            if (props && enumerate(NULL, &extensions, props) == VK_SUCCESS)
                for (uint32_t i = 0; i < extensions; ++i)
                    if (!strcmp(props[i].extensionName, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME)) {
                        surfaces[instance.enabledExtensionCount++] = VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME;
                        query_features2 = 1;
                        break;
                    }
            free(props);
        }
    }
    VkResult created = vkCreateInstance(&instance, NULL, &vk.instance);
    if (created != VK_SUCCESS) {
        snprintf(vk_failure, sizeof vk_failure, "vkCreateInstance failed (%d)", (int)created);
        goto fail;
    }
    if (!vk_load_instance(vk.instance)) {
        if (!vkDestroyInstance) vk.instance = VK_NULL_HANDLE;
        goto fail;
    }
    if ((window && !vk_new_surface(window)) ||
        vkEnumeratePhysicalDevices(vk.instance, &count, NULL) != VK_SUCCESS || !count) {
        snprintf(vk_failure, sizeof vk_failure, "no Vulkan surface or GPU");
        goto fail;
    }
    devices = malloc(count * sizeof *devices);
    if (!devices || vkEnumeratePhysicalDevices(vk.instance, &count, devices) != VK_SUCCESS) goto fail;
    PFN_vkGetPhysicalDeviceFeatures2KHR get_features2 = query_features2 ? (PFN_vkGetPhysicalDeviceFeatures2KHR)
        vk_instance_proc(vk.instance, vk_instance_api >= VK_API_VERSION_1_1 ?
            "vkGetPhysicalDeviceFeatures2" : "vkGetPhysicalDeviceFeatures2KHR") : NULL;
    for (uint32_t i = 0; i < count; ++i) {
        VkPhysicalDeviceProperties props;
        VkPhysicalDeviceFeatures features;
        vkGetPhysicalDeviceProperties(devices[i], &props);
        vkGetPhysicalDeviceFeatures(devices[i], &features);
        VkPhysicalDeviceCustomBorderColorFeaturesEXT border = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CUSTOM_BORDER_COLOR_FEATURES_EXT};
        if (get_features2 && vk_device_extension(devices[i], VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME)) {
            VkPhysicalDeviceFeatures2 query = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &border};
            get_features2(devices[i], &query);
        }
        const char *lacks = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? "a GPU (software device)" :
            !vk_driver_matches(devices[i], &props) ? "the selected driver (another driver answered)" :
            !features.independentBlend ? "independent blending" :
            props.limits.maxVertexInputBindings < 16 ? "16 vertex input bindings" :
            !(vk_instance_api >= VK_API_VERSION_1_1 && props.apiVersion >= VK_API_VERSION_1_1) &&
                !vk_device_extension(devices[i], VK_KHR_MAINTENANCE1_EXTENSION_NAME) &&
                (vk_instance_api >= VK_API_VERSION_1_1 ||
                 !vk_device_extension(devices[i], VK_AMD_NEGATIVE_VIEWPORT_HEIGHT_EXTENSION_NAME)) ? "negative viewport height support" :
            window && !vk_device_extension(devices[i], VK_KHR_SWAPCHAIN_EXTENSION_NAME) ? "VK_KHR_swapchain" :
            !vk_find_graphics(devices[i], &vk.family) ? "a graphics queue that presents" : NULL;
        if (lacks) {
            snprintf(vk_failure, sizeof vk_failure, "%s (%s Vulkan %u.%u.%u) lacks %s", props.deviceName, vk_driver_label(),
                VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion),
                VK_API_VERSION_PATCH(props.apiVersion), lacks);
            continue;
        }
        vk.physical = devices[i];
        vk.props = props;
        vk.features = features;
        vk.border_features = border;
        vk.custom_border = !!border.customBorderColors;
        vk.precise_occlusion = !!features.occlusionQueryPrecise && !no_precise;
        break;
    }
    if (!vk.physical) goto fail;
    vk_failure[0] = 0;
    vk_core11 = vk_instance_api >= VK_API_VERSION_1_1 && vk.props.apiVersion >= VK_API_VERSION_1_1;
    vkGetPhysicalDeviceMemoryProperties(vk.physical, &vk.memory);
    if (vk_memory_type(UINT32_MAX, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) == UINT32_MAX) {
        snprintf(vk_failure, sizeof vk_failure, "no host-visible coherent memory type");
        goto fail;
    }
    float priority = 1.0f;
    VkDeviceQueueCreateInfo queue = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = vk.family, .queueCount = 1, .pQueuePriorities = &priority};
    VkPhysicalDeviceFeatures enabled = {.occlusionQueryPrecise = vk.precise_occlusion, .independentBlend = VK_TRUE,
        /* Kept on: without it Mali-G51 (system Vulkan 1.1) lost the device in DM-Deck (25 Nov 2026). */
        .robustBufferAccess = vk.features.robustBufferAccess,
        .samplerAnisotropy = vk.features.samplerAnisotropy, .textureCompressionASTC_LDR = vk.features.textureCompressionASTC_LDR,
        .textureCompressionETC2 = vk.features.textureCompressionETC2, .textureCompressionBC = vk.features.textureCompressionBC,
        .fillModeNonSolid = vk.features.fillModeNonSolid, .largePoints = vk.features.largePoints,
        .depthBiasClamp = vk.features.depthBiasClamp};
    vk.border_features.customBorderColorWithoutFormat = VK_FALSE;
    const char *extensions[3];
    uint32_t extension_count = 0;
    if (window) extensions[extension_count++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    if (vk.custom_border) extensions[extension_count++] = VK_EXT_CUSTOM_BORDER_COLOR_EXTENSION_NAME;
    const char *negative_viewport = "core-1.1";
    if (!vk_core11) {
        negative_viewport = vk_device_extension(vk.physical, VK_KHR_MAINTENANCE1_EXTENSION_NAME) ?
            VK_KHR_MAINTENANCE1_EXTENSION_NAME : VK_AMD_NEGATIVE_VIEWPORT_HEIGHT_EXTENSION_NAME;
        extensions[extension_count++] = negative_viewport;
        vk.negative_viewport_amd = !strcmp(negative_viewport, VK_AMD_NEGATIVE_VIEWPORT_HEIGHT_EXTENSION_NAME);
    }
    void_log("[vk] negative-viewport=%s", negative_viewport);
    VkDeviceCreateInfo device = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1,
        .pNext = vk.custom_border ? &vk.border_features : NULL,
        .pQueueCreateInfos = &queue, .enabledExtensionCount = extension_count, .ppEnabledExtensionNames = extensions,
        .pEnabledFeatures = &enabled};
    created = vkCreateDevice(vk.physical, &device, NULL, &vk.device);
    if (created != VK_SUCCESS) {
        snprintf(vk_failure, sizeof vk_failure, "vkCreateDevice failed (%d)", (int)created);
        goto fail;
    }
    if (!vk_load_device(vk.device)) {
        if (vkDestroyDevice) vkDestroyDevice(vk.device, NULL);
        vk.device = VK_NULL_HANDLE;
        goto fail;
    }
    vkGetDeviceQueue(vk.device, vk.family, 0, &vk.queue);
    for (unsigned i = 0; i < VK_FRAME_COUNT; ++i)
        if (!vk_frame_init(&vk.frames[i], gpu_profile)) {
            snprintf(vk_failure, sizeof vk_failure, "command pool, fence or query pool creation failed");
            goto fail;
        }
    vk.gpu_profile = gpu_profile;
    vk.next_serial = 1;
    void_log("[vk] custom-border=%d precise-occlusion=%d", vk.custom_border, vk.precise_occlusion);
    free(devices);
    return 1;
fail:
    free(devices);
    if (!vk_failure[0]) snprintf(vk_failure, sizeof vk_failure, "Vulkan device setup failed");
    vk_context_destroy();
    return 0;
}

/* Render-thread time blocked on frame fences (reported with the [vk] FPS line). */
static uint64_t vk_fence_wait_ns;

static void vk_wait_frame(vk_frame *f)
{
    if (!f->submitted) return;
    uint64_t waited = void_perf_now_ns();
    vk_require(vkWaitForFences(vk.device, 1, &f->complete, VK_TRUE, UINT64_MAX), "wait frame fence");
    vk_fence_wait_ns += void_perf_now_ns() - waited;
    if (f->serial > vk.completed) vk.completed = f->serial;
    f->submitted = 0;
}

static VkCommandBuffer vk_begin(void)
{
    vk_frame *f = vk_current();
    if (!vk.recording) {
        vk_wait_frame(f);
        if (f->timing_pending) {
            uint64_t ticks[2];
            if (vkGetQueryPoolResults(vk.device, f->timestamps, 0, 2, sizeof ticks, ticks, sizeof ticks[0],
                VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
                uint64_t mask = vk.timestamp_bits >= 64 ? UINT64_MAX : (UINT64_C(1) << vk.timestamp_bits) - 1;
                vk.gpu_ns += (double)((ticks[1] - ticks[0]) & mask) * (double)vk.props.limits.timestampPeriod;
                ++vk.timing_count;
            }
            f->timing_pending = 0;
        }
        if (vk.recycle) vk.recycle(f);
        vk_run_cleanup(f);
        vk_require(vkResetFences(vk.device, 1, &f->complete), "reset frame fence");
        vk_require(vkResetCommandPool(vk.device, f->pool, 0), "reset command pool");
        VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        vk_require(vkBeginCommandBuffer(f->commands, &bi), "begin commands");
        if (f->reset_queries) vkCmdResetQueryPool(f->commands, f->queries, 0, f->reset_queries);
        if (vk.gpu_profile) vk.work.query_resets += f->reset_queries;
        if (f->timestamps) {
            vkCmdResetQueryPool(f->commands, f->timestamps, 0, 2);
            vkCmdWriteTimestamp(f->commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, f->timestamps, 0);
        }
        for (vk_staging *s = f->staging; s; s = s->next) s->used = 0;
        f->next_query = 0;
        f->serial = vk.next_serial++;
        vk.recording = 1;
    }
    return f->commands;
}

static void vk_submit(VkSemaphore wait, VkSemaphore signal)
{
    vk_frame *f = vk_current();
    if (!vk.recording) return;
    if (f->timestamps) {
        vkCmdWriteTimestamp(f->commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, f->timestamps, 1);
        f->timing_pending = 1;
    }
    vk_require(vkEndCommandBuffer(f->commands), "end commands");
    if (vk.acquire_wait) wait = vk.acquire_wait;
    /* Direct rendering can touch the image in any stage; ALL_COMMANDS also
     * covers its UNDEFINED layout transition. Never wait on this frame's fence. */
    const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo batch = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .waitSemaphoreCount = wait ? 1u : 0u, .pWaitSemaphores = &wait, .pWaitDstStageMask = &stage,
        .commandBufferCount = 1, .pCommandBuffers = &f->commands,
        .signalSemaphoreCount = signal ? 1u : 0u, .pSignalSemaphores = &signal};
    vk_require(vkQueueSubmit(vk.queue, 1, &batch, f->complete), "submit");
    vk.acquire_wait = VK_NULL_HANDLE;
    ++vk.submissions;
    vk.submitted_serial = f->serial;
    /* Beyond the recorded prefix the slots are still reset. */
    f->reset_queries = f->next_query;
    f->submitted = 1;
    vk.recording = 0;
    vk.index = (vk.index + 1) % VK_FRAME_COUNT;
}

static void *vk_stage(VkDeviceSize bytes, VkDeviceSize align, VkBuffer *buffer, VkDeviceSize *offset)
{
    vk_frame *f = vk_current();
    if (!vk.recording || !bytes || !align) return NULL;
    vk_staging *s = f->staging;
    while (s) {
        VkDeviceSize at = vk_align(s->used, align);
        if (at <= s->size && bytes <= s->size - at) break;
        s = s->next;
    }
    if (!s) {
        s = calloc(1, sizeof *s);
        if (!s) return NULL;
        s->size = vk_align(bytes > (8u << 20) ? bytes : (8u << 20), 4096);
        if (!vk_make_buffer(s->size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT |
                VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &s->buffer)) {
            free(s);
            return NULL;
        }
        s->next = f->staging;
        f->staging = s;
    }
    *offset = vk_align(s->used, align);
    *buffer = s->buffer.handle;
    s->used = *offset + bytes;
    return vk_buffer_map(&s->buffer) + *offset;
}

/* Cold QA reads the effective immutable UBO slice, not its mutable packing cache. */
static const void *vk_staged_bytes(VkBuffer buffer, VkDeviceSize offset, size_t bytes)
{
    for (vk_staging *s = vk_current()->staging; s; s = s->next)
        if (s->buffer.handle == buffer && offset <= s->used && bytes <= s->used - offset)
            return vk_buffer_map(&s->buffer) + offset;
    return NULL;
}
