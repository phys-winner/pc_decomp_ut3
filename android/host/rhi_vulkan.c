/* Native Vulkan renderer for the UE3 RHI's existing state and render
 * queue. GLES and DXVK retain their own resource and submission paths. */
#include "d3d9_internal.h"
#include "d3d9_thread.inc"
#include "rhi_constants.inc"
#include "rhi_vk_api.inc"
#include "rhi_slice.inc"
#include "native_mode.inc"
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#define SUPPORT_PROFILE_SPIRV 1
#include "shader_archive.inc"
#include "shader_archive_load.inc"
#include "shader_spirv.inc"
#include "rhi_vk_dispatch.inc"
#include "rhi_vk_context.inc"
#include "rhi_vk_targets.inc"
/* Classify existing transfer/release boundaries without changing scheduling. */
#define vk_end_pass() vk_end_pass_reason(VK_BREAK_UPLOAD_TRANSITION)
/* Drawing-thread-only counters; independent of optional perf profiling. */
static uint64_t vk_pcreate_count, vk_pcreate_ns, vk_pcreate_max_ns;
static uint64_t vk_pcreate_period_count, vk_pcreate_period_ns, vk_pcreate_period_max_ns;
static uint64_t vk_pcreate_hitch_times[20];
static unsigned vk_pcreate_hitch_next, vk_pcreate_hitch_used;
static uint64_t vk_pipeline_now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * UINT64_C(1000000000) + (uint64_t)ts.tv_nsec;
}
static void vk_pipeline_created(uint64_t elapsed)
{
    ++vk_pcreate_count;
    vk_pcreate_ns += elapsed;
    if (elapsed > vk_pcreate_max_ns) vk_pcreate_max_ns = elapsed;
    ++vk_pcreate_period_count;
    vk_pcreate_period_ns += elapsed;
    if (elapsed > vk_pcreate_period_max_ns) vk_pcreate_period_max_ns = elapsed;
}
#include "rhi_vk_present.inc"
#include "rhi_vk_resources.inc"
#undef vk_end_pass
#include "rhi_vk_program.inc"
#include "rhi_vk_draw.inc"
/* Explicit dependency for the builder's direct .inc hashing; already guarded
 * and included at the draw helpers' declaration point. */
#include "rhi_vk_direct.inc"
#include "rhi_vk_queries.inc"
#define vk_end_pass() vk_end_pass_reason(VK_BREAK_UPLOAD_TRANSITION)
#include "rhi_vk_operations.inc"
#undef vk_end_pass

extern void *void_android_window_snapshot(uint32_t *serial, int wait) __attribute__((weak));
extern void void_android_window_ack(uint32_t serial);
extern void void_android_frame_presented(void);
extern int void_android_render_ready(void) __attribute__((weak));
extern void void_android_gpu_strings(const char *renderer, const char *version) __attribute__((weak));
/* android_main.c: GameActivity.onRendererFailed opens the launcher and ends the process. */
extern void void_android_renderer_failed(const char *reason, int device_lost, int recorded) __attribute__((weak));

/* ------------------------------------------------------- renderer failure (rhi_vk_api.inc) */
#include "replacements/renderer_failure.h"
#include <sys/system_properties.h>

static int ut3_presented_frames, ut3_qa_failure;
static char ut3_qa_value[PROP_VALUE_MAX];

void ut3_renderer_failed(const char *reason, int device_lost)
{
    static int reporting;
    if (__atomic_exchange_n(&reporting, 1, __ATOMIC_ACQ_REL)) for (;;) pause();   /* another thread reports and ends the process */
    void_log("[renderer] failure (%s): %s", device_lost ? "GPU device lost" : "did not start", reason);
    void_log_flush();
    /* The launcher's record first, with the time since the first frame this side presented (the activity learns of
       that frame a status poll later); then GameActivity opens the launcher, which offers its next renderer, and
       ends the process (Launch.rendererFailed writes the record itself only when this one could not be written). */
    int recorded = port_renderer_failed(reason, device_lost) == 0;
    if (void_android_renderer_failed) void_android_renderer_failed(reason, device_lost, recorded);
    _exit(1);
}

void ut3_renderer_presented(void)
{
    if (__atomic_fetch_add(&ut3_presented_frames, 1, __ATOMIC_RELAXED)) return;
    port_renderer_presented();
    if (ut3_qa_failure == 2) {
        char reason[160];
        snprintf(reason, sizeof reason, "QA switch debug.ut3.renderer_fail=%s: GPU device loss simulated at the first frame", ut3_qa_value);
        ut3_renderer_failed(reason, 1);
    }
}

/* The renderer this start runs (UT3_RENDERER, UT3_VULKAN_DRIVER from nativeStart): the launcher's mode id. */
static const char *ut3_started_renderer(void)
{
    const char *renderer = getenv("UT3_RENDERER"), *driver = getenv("UT3_VULKAN_DRIVER");
    if (!renderer || strcmp(renderer, "vulkan")) return renderer && *renderer ? renderer : "gles";
    return driver && !strcmp(driver, "turnip") ? "vulkan-turnip" : driver && !strcmp(driver, "panvk") ? "vulkan-panvk" : "vulkan";
}

/* debug.ut3.renderer_fail=<renderer>[:lost] (QA; unset by default): the renderer of that id (gles, vulkan, vulkan-turnip,
   vulkan-panvk; "all" any) reports a start failure, with ":lost" a GPU device loss at its first presented frame,
   through the same path as a real failure. Render thread, before the renderer starts. */
void ut3_renderer_qa_start(void)
{
    port_renderer_failure_init();      /* the record's path and PORT_RENDERER, on this normal thread */
    char v[PROP_VALUE_MAX] = "";
    __system_property_get("debug.ut3.renderer_fail", v);
    if (!v[0]) return;
    snprintf(ut3_qa_value, sizeof ut3_qa_value, "%s", v);
    char *colon = strchr(v, ':');
    int lost = colon && !strcmp(colon + 1, "lost");
    if (colon) *colon = 0;
    const char *mode = ut3_started_renderer();
    if (strcmp(v, "all") && strcmp(v, mode)) {
        void_log("[renderer] QA switch debug.ut3.renderer_fail=%s: not this renderer (%s)", ut3_qa_value, mode);
        return;
    }
    if (!lost) {
        char reason[160];
        snprintf(reason, sizeof reason, "QA switch debug.ut3.renderer_fail=%s: start failure simulated", ut3_qa_value);
        ut3_renderer_failed(reason, 0);
    }
    ut3_qa_failure = 2;
    void_log("[renderer] QA switch debug.ut3.renderer_fail=%s: %s will report a GPU device loss at its first frame", ut3_qa_value, mode);
}

int d3d_vk_active;
static ANativeWindow *vk_window;
static uint32_t vk_window_serial;
static int vk_vsync = 1;
static uint64_t vk_last_present_ns, vk_last_submissions, vk_last_timings, vk_last_present_wait_ns, vk_last_fence_wait_ns;
static uint64_t vk_last_acquire_wait_ns;
static d3d_rt_stats_t vk_last_rt;
static uint32_t vk_last_present_frame;
static double vk_last_gpu_ns;
static char vk_pipeline_cache_path[1100];
enum { VK_PIPELINE_CACHE_LIMIT = 16 << 20 };

static int vk_create_pipeline_cache(void)
{
    VkPipelineCacheCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    VkPipelineCacheHeaderVersionOne header;
    const char *dir = void_cache_dir();
    const char *name = vk_driver_mode == VK_DRIVER_TURNIP ? "turnip-pipelines.bin" :
                       vk_driver_mode == VK_DRIVER_PANVK ? "panvk-pipelines.bin" : "vulkan-pipelines.bin";
    void *data = NULL;
    if (dir && snprintf(vk_pipeline_cache_path, sizeof vk_pipeline_cache_path, "%s/%s", dir, name) <
        (int)sizeof vk_pipeline_cache_path) {
        FILE *f = fopen(vk_pipeline_cache_path, "rb");
        struct stat st;
        if (f && !fstat(fileno(f), &st) && S_ISREG(st.st_mode) &&
            st.st_size > (off_t)sizeof header && st.st_size <= VK_PIPELINE_CACHE_LIMIT &&
            fread(&header, sizeof header, 1, f) == 1 && header.headerSize == sizeof header &&
            header.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE && header.vendorID == vk.props.vendorID &&
            header.deviceID == vk.props.deviceID && !memcmp(header.pipelineCacheUUID, vk.props.pipelineCacheUUID, VK_UUID_SIZE) &&
            !fseek(f, 0, SEEK_SET) && (data = malloc((size_t)st.st_size)) && fread(data, (size_t)st.st_size, 1, f) == 1) {
            ci.initialDataSize = (size_t)st.st_size;
            ci.pInitialData = data;
        }
        if (f) fclose(f);
    } else vk_pipeline_cache_path[0] = 0;
    VkResult result = vkCreatePipelineCache(vk.device, &ci, NULL, &vk_pipeline_cache);
    free(data);
    if (ci.initialDataSize && result == VK_SUCCESS)
        void_log("[vk] pipeline cache loaded (%zu bytes)", ci.initialDataSize);
    if (ci.initialDataSize && result != VK_SUCCESS) {
        ci.initialDataSize = 0;
        ci.pInitialData = NULL;
        result = vkCreatePipelineCache(vk.device, &ci, NULL, &vk_pipeline_cache);
    }
    return result == VK_SUCCESS;
}

static void vk_save_pipeline_cache_data(void)
{
    if (!vk_pipeline_cache_dirty || !vk_pipeline_cache_path[0]) return;
    vk_pipeline_cache_dirty = 0;
    size_t bytes;
    if (vkGetPipelineCacheData(vk.device, vk_pipeline_cache, &bytes, NULL) != VK_SUCCESS ||
        bytes <= sizeof(VkPipelineCacheHeaderVersionOne) || bytes > VK_PIPELINE_CACHE_LIMIT) return;
    void *data = malloc(bytes);
    if (!data) return;
    if (vkGetPipelineCacheData(vk.device, vk_pipeline_cache, &bytes, data) == VK_SUCCESS) {
        char partial[sizeof vk_pipeline_cache_path + 8];
        snprintf(partial, sizeof partial, "%s.XXXXXX", vk_pipeline_cache_path);
        int fd = mkstemp(partial);
        if (fd >= 0) {
            FILE *file = fdopen(fd, "wb");
            int written = file && fwrite(data, bytes, 1, file) == 1;
            if (file ? fclose(file) : close(fd)) written = 0;
            if (written && !rename(partial, vk_pipeline_cache_path))
                void_log("[vk] pipeline cache saved (%zu bytes)", bytes);
            else unlink(partial);
        }
    }
    free(data);
}

static void vk_save_pipeline_cache(void)
{
    if (!vk_pipeline_cache_dirty || !vk_pipeline_cache_path[0]) return;
    uint64_t start = vk_pipeline_now_ns();
    vk_save_pipeline_cache_data();
    uint64_t elapsed = vk_pipeline_now_ns() - start;
    void_log("[vk] vk_save_pipeline_cache ms=%.3f", (double)elapsed / 1e6);
}


/* A converted texture (ETC2 or ASTC) this driver samples. */
int d3d_vk_native_texture(const d3d_native_format *format)
{
    return format && vk_block_format(vk_format_of(format->internal));
}

/* The game's own DXT blocks go to this driver unchanged: the converted cache is not consulted then. */
int d3d_vk_original_texture(const d3d_format *format)
{
    return format && format->block_bytes && vk_block_format(vk_bc_of(format));
}

static void vk_destroy_renderer(void)
{
    if (vk.device) {
        vk_end_pass();
        vk_release_direct(vk_direct_image, 0);
        vk_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
        vkDeviceWaitIdle(vk.device);
        for (unsigned i = 0; i < VK_FRAME_COUNT; ++i) {
            while (descriptor_pools[i]) {
                vk_descriptors *pool = descriptor_pools[i];
                descriptor_pools[i] = pool->next;
                vkDestroyDescriptorPool(vk.device, pool->handle, NULL);
                free(pool);
            }
            descriptor_current[i] = NULL;
            vk_read_queries(&vk.frames[i]);
            vk_run_cleanup(&vk.frames[i]);
        }
        for (unsigned i = 0; i < sizeof vk_programs / sizeof *vk_programs; ++i)
            while (vk_programs[i]) {
                vk_program *p = vk_programs[i];
                vk_programs[i] = p->next;
                vk_program_dispose(p);
            }
        while (samplers) {
            vk_sampler *s = samplers;
            samplers = s->next;
            vkDestroySampler(vk.device, s->handle, NULL);
            free(s);
        }
        vk_targets_destroy();
        for (unsigned i = 0; i < 3; ++i)
            if (dummy_texture[i]) { vk_dispose_image(dummy_texture[i]); dummy_texture[i] = NULL; }
        vk_buffer_dispose(&vk_default_vertex);
        if (vk_pipeline_cache) vkDestroyPipelineCache(vk.device, vk_pipeline_cache, NULL);
        vk_pipeline_cache = VK_NULL_HANDLE;
        vk_pipeline_cache_dirty = 0;
    }
    vk_context_destroy();
    MOJOSHADER_freeParseData(vk_screen_bytecode);
    vk_screen_bytecode = NULL;
    if (vk_window) ANativeWindow_release(vk_window);
    vk_window = NULL;
    vk_window_serial = 0;
    vk_logical_query = NULL;
    vk_active_query = UINT32_MAX;
    vk_end_queries = NULL;
    vk_pipeline_serial = 0;
    vk_dynamic.serial = 0;
    vk_bound_pipeline = VK_NULL_HANDLE;
    vk_descriptor_binding.serial = 0;
    vk_direct_qa.pending = vk_direct_qa.phase = 0;
    vk_direct_candidate = vk_direct_image = NULL;
    vk_direct_target = NULL;
    vk_direct_release = NULL;
    vk_has_acquired = 0;
    vk_last_present_ns = vk_last_submissions = vk_last_timings = 0;
    vk_last_present_frame = 0;
    vk_last_gpu_ns = 0;
}

static void vk_recycle(vk_frame *f)
{
    vk_read_queries(f);
    unsigned index = (unsigned)(f - vk.frames);
    for (vk_descriptors *pool = descriptor_pools[index]; pool; pool = pool->next) {
        vk_require(vkResetDescriptorPool(vk.device, pool->handle, 0), "reset descriptor pool");
        pool->sets = pool->samplers = pool->uniforms = 0;
    }
    for (unsigned i = 0; i < 3; ++i) {
        if (vk_descriptor_used[index][i] > vk_descriptor_peak[i]) vk_descriptor_peak[i] = vk_descriptor_used[index][i];
        vk_descriptor_used[index][i] = 0;
    }
    descriptor_current[index] = NULL;
}

static int vk_init_renderer(void)
{
    vk_window = void_android_window_snapshot(&vk_window_serial, 1);
    char profile[1100], api10[1100];
    snprintf(profile, sizeof profile, "%s/gpu-profile", void_data_dir());
    /* Developer check of the Vulkan 1.0 path on a newer driver: userdata/vulkan-api10. */
    snprintf(api10, sizeof api10, "%s/vulkan-api10", void_data_dir());
    if (!vk_window) { snprintf(vk_failure, sizeof vk_failure, "no window"); return 0; }
    if (!vk_context_init(vk_window, access(profile, F_OK) == 0, access(api10, F_OK) == 0)) return 0;
    vk_retain_depth();
    vk_queries_off();
    vk_query_pass();
    if (!vk_make_swapchain(vk_vsync) || !vk_prepare_screen_vertex()) {
        snprintf(vk_failure, sizeof vk_failure, "swapchain or screen shader setup failed");
        return 0;
    }
    if (!vk_format_features(VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
        VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)) {
        snprintf(vk_failure, sizeof vk_failure, "RGBA8 cannot be rendered, blitted and filtered");
        return 0;
    }
    if (vk.props.vendorID == 0x1010) { /* Imagination Technologies */
        const int mixed_clear = vk_probe_mixed_depth_clear();
        vk.separate_depth_clear = mixed_clear != 1;
        if (vk.separate_depth_clear)
            void_log("[vk] separate depth/stencil clears (%s)",
                mixed_clear < 0 ? "mixed clear probe unavailable" : "mixed clear probe failed");
    }
    for (unsigned i = 0; i < 3; ++i) {
        uint32_t faces = i == MOJOSHADER_SAMPLER_CUBE ? 6 : 1;
        vk_image *image = vk_make_image(VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_UNDEFINED, VK_IMAGE_ASPECT_COLOR_BIT,
            (VkExtent3D){1, 1, 1}, 1, faces, i == MOJOSHADER_SAMPLER_VOLUME, VK_SAMPLE_COUNT_1_BIT,
            VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, (VkComponentMapping){0});
        if (!(dummy_texture[i] = image)) return 0;
        vk_transition(image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkClearColorValue clear = {.float32 = {0, 0, 0, 1}};
        VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, faces};
        vkCmdClearColorImage(vk_current()->commands, image->handle, image->layout, &clear, 1, &range);
    }
    if (!vk_make_buffer(sizeof(float) * 4, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &vk_default_vertex)) return 0;
    const float default_value[] = {0, 0, 0, 1};
    memcpy(vk_buffer_map(&vk_default_vertex), default_value, sizeof default_value);
    if (!vk_create_pipeline_cache()) return 0;
    vk.recycle = vk_recycle;
    vk_end_queries = vk_split_query;
    vk_query_submit_enabled();
    vk_after_pass_end = vk_query_submit_after_pass;
    vk_draws = vk_failed_draws = vk_archive_hits = vk_shader_misses = 0;
    d3d_gl_limits = (d3d_gl_limits_t){vk.props.limits.maxImageDimension2D, vk.props.limits.maxImageDimension3D,
        vk.props.limits.maxColorAttachments, vk.features.textureCompressionASTC_LDR};
    char version[80];
    snprintf(version, sizeof version, "Vulkan %u.%u.%u (native RHI, %s driver)",
        VK_API_VERSION_MAJOR(vk.props.apiVersion), VK_API_VERSION_MINOR(vk.props.apiVersion),
        VK_API_VERSION_PATCH(vk.props.apiVersion), vk_driver_label());
    if (void_android_gpu_strings) void_android_gpu_strings(vk.props.deviceName, version);
    void_log("[vk] %s %s%s%s, instance API 1.%d, swapchain %ux%u, occlusion precise %d; textures: BC %d (DXT1 %d DXT3 %d DXT5 %d), ETC2 %d, ASTC %d",
        vk.props.deviceName, version, vk_driver_path[0] ? " " : "", vk_driver_path, vk_core11 ? 1 : 0,
        vk.extent.width, vk.extent.height, vk.precise_occlusion, (int)vk.features.textureCompressionBC,
        vk_block_format(VK_FORMAT_BC1_RGBA_UNORM_BLOCK), vk_block_format(VK_FORMAT_BC2_UNORM_BLOCK),
        vk_block_format(VK_FORMAT_BC3_UNORM_BLOCK), vk_block_format(VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK),
        vk_block_format(VK_FORMAT_ASTC_4x4_UNORM_BLOCK));
    void_android_window_ack(vk_window_serial);
    return 1;
}

int d3d_vk_try(void)
{
    if (d3d_vk_active || !void_android_window_snapshot) return d3d_vk_active;
    const char *renderer = getenv("UT3_RENDERER");
    int requested = renderer && !strcmp(renderer, "vulkan");
    if (!requested) {
        char path[1100];
        snprintf(path, sizeof path, "%s/vulkan-native", void_data_dir());
        FILE *flag = fopen(path, "rb");
        requested = flag && fgetc(flag) == '1';
        if (flag) fclose(flag);
    }
    /* The exact execution mode (the port preference executionMode, a diagnosis switch) runs without the native
       renderer: a Vulkan choice cannot start there, and OpenGL ES does not take its place quietly. */
    if (requested && !void_native_mode(requested))
        ut3_renderer_failed("Vulkan: the exact execution mode (port preference executionMode=1) runs without the native renderer", 0);
    if (!void_native_mode(requested)) return 0;
    d3d_vk_active = vk_init_renderer();
    if (!d3d_vk_active) {
        /* The launcher's renderer failure policy: no OpenGL ES in its place (the former fallback with a toast is
           gone); the game stops and the launcher offers its next renderer. */
        char reason[sizeof vk_failure + 64];
        snprintf(reason, sizeof reason, "Vulkan (%s): %s", vk_driver_label(), vk_failure[0] ? vk_failure : "driver or surface requirements unavailable");
        void_log("[vk] %s did not start", reason);
        ut3_renderer_failed(reason, 0);
    }
    return d3d_vk_active;
}

static void run_vk_destroy(void *unused) { (void)unused; vk_destroy_renderer(); }
void d3d_vk_shutdown(void)
{
    d3d_rt_sync(run_vk_destroy, NULL);
    d3d_vk_active = 0;
}

void d3d_vk_interval(int vsync)
{
    if (vk_vsync == vsync) return;
    vk_vsync = vsync;
    vk.rebuild_swapchain = 1;
}

static void vk_follow_window(void)
{
    uint32_t serial;
    ANativeWindow *window = void_android_window_snapshot(&serial, 0);
    if (serial == vk_window_serial && !vk.rebuild_swapchain && (vk.swapchain || !window)) {
        if (window) ANativeWindow_release(window);
        return;
    }
    /* A direct pass may already reference the old surface in unsubmitted commands. */
    vk_release_direct(vk_direct_image, 1);
    vk_end_pass();
    vk_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
    vk_require(vkQueueWaitIdle(vk.queue), "wait for surface change");
    vk_drop_swapchain();
    if (vk.surface) vkDestroySurfaceKHR(vk.instance, vk.surface, NULL);
    vk.surface = VK_NULL_HANDLE;
    if (vk_window) ANativeWindow_release(vk_window);
    vk_window = window;
    vk_window_serial = serial;
    if (window && vk_new_surface(window) && vk_make_swapchain(vk_vsync))
        void_log("[vk] surface %u ready at %ux%u", serial, vk.extent.width, vk.extent.height);
    void_android_window_ack(serial);
    /* Before the first presented frame, a surface or swapchain the driver refuses for the activity's current window
       is the renderer's start failure (a window replaced meanwhile is not: the next one is taken up). */
    if (window && !vk.swapchain && !__atomic_load_n(&ut3_presented_frames, __ATOMIC_RELAXED)) {
        uint32_t now = 0;
        ANativeWindow *current = void_android_window_snapshot(&now, 0);
        if (current) ANativeWindow_release(current);
        if (current && now == serial) {
            char reason[200];
            snprintf(reason, sizeof reason, "Vulkan (%s, %s): surface or swapchain refused for the window before the first frame",
                vk.props.deviceName, vk_driver_label());
            ut3_renderer_failed(reason, 0);
        }
    }
}

void d3d_vk_present(d3d_device *d)
{
    vk_early_submits_frame = 0;
    /* DISCARD_DEPTHSTENCIL applies only to the auto-depth surface, never to
     * sampled scene depth. Vulkan 1.0 cannot retrofit stores on an open pass. */
    vk_image *discard_depth = (d->pp[11] & 2u) && d->auto_depth ? vk_surface(d->auto_depth).image : NULL;
    vk_end_frame_pass(discard_depth);
    vk_follow_window();
    vk_image *image = vk_surface(d->backbuffer).image;
    int presented = (!void_android_render_ready || void_android_render_ready()) && vk_present_image(image);
    if (presented) {
        ut3_renderer_presented();
        void_android_frame_presented();
    }
    else d3d_vk_query_flush();
    /* A texture-backed/non-discard backbuffer needs contents after Present. */
    vk_direct_candidate = d->pp[6] == 1 && d->backbuffer && !d->backbuffer->container ? image : NULL;
    if (image) image->discard_contents = presented && image == vk_direct_candidate;
    if (discard_depth) discard_depth->discard_contents = presented;
    void_perf_frame_end(d->frame);
    if (d->frame == 1 || !(d->frame % 300))
        void_log("[vk] frame %u, draws %llu, failed %llu, SPIR-V hits %llu runtime %llu",
            d->frame, (unsigned long long)vk_draws, (unsigned long long)vk_failed_draws,
            (unsigned long long)vk_archive_hits, (unsigned long long)vk_shader_misses);
    uint64_t now = void_perf_now_ns();
    if (!vk_last_present_ns || now - vk_last_present_ns >= UINT64_C(5000000000)) {
        void_log("[vk] descriptor-growth=%llu pipeline-failures=%llu invalid-stream-draws=%llu (cumulative)",
            (unsigned long long)vk_descriptor_growth, (unsigned long long)vk_pipeline_failures,
            (unsigned long long)vk_invalid_stream_draws);
        if (__builtin_expect(rhi_trace_enabled, 0))
            void_log("[rhi-route] vk-direct=%llu vk-adapter=%llu vk-compares=%llu vk-mismatches=%llu (cumulative; adapter includes legacy/UP)",
                (unsigned long long)vk_direct_routes[1], (unsigned long long)vk_direct_routes[0],
                (unsigned long long)vk_direct_compares, (unsigned long long)vk_direct_mismatches);
        uint32_t frames = d->frame - vk_last_present_frame;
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
                d->frame, (double)vk.work.passes / frames,
                (double)vk.work.pass_ends[VK_BREAK_DEPTH] / frames,
                (double)vk.work.pass_ends[VK_BREAK_COLOR] / frames,
                (double)vk.work.pass_ends[VK_BREAK_QUERY] / frames,
                (double)vk.work.pass_ends[VK_BREAK_UPLOAD_TRANSITION] / frames,
                (double)vk.work.pass_ends[VK_BREAK_PRESENT] / frames,
                (double)vk.work.pass_ends[VK_BREAK_OTHER] / frames);
            d3d_rt_stats_t rt;
            d3d_rt_stats(&rt);
            void_log("[rt] vk frame %u: render thread %.1f ms busy, %.2f ms on frame fences; game waits per frame %.2f ms "
                "for frames (%.1f), %.2f ms for answers (%.1f), %.2f ms for ring/buffers (%.1f)", d->frame,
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
        vk_last_present_frame = d->frame;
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
