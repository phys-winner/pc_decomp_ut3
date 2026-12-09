/* UT3's PC hardware appraisal cannot classify Android renderers or CPUs. */
#include "host.h"
#include "native_mode.inc"

static void_fn physx_scene, physx_cloth, physx_fluid;
extern void __real_sub_010FC820(void);

void __wrap_sub_010FC820(void)
{
    static int last=-1;
    __real_sub_010FC820();
    if ((int)g_eax != last) {
        last=(int)g_eax;
        void_log("[physx] original effects switch: %s",last?"on (CPU compatibility)":"off");
    }
}

static void physx_cpu_create(void_fn original, uint32_t offset, uint32_t hardware, const char *kind)
{
    uint32_t descriptor = ARG(0);
    if (descriptor > UINT32_MAX - offset - 4 || !void_vm_writable(descriptor + offset, 4))
        void_fatal("Invalid PhysX %s descriptor", kind);
    uint32_t field = descriptor + offset, previous = MEM32(field);
    /* PhysX 2.7.3: scene.simType=1, cloth.flags & 0x2000, fluid.flags & 0x10 select the PPU. */
    uint32_t cpu = hardware ? previous & ~hardware : previous == 1 ? 0 : previous;
    uint32_t compartment = hardware == 0x2000 && cpu != previous ? descriptor + 0x10C : 0;
    if (compartment && !void_vm_writable(compartment, 4)) void_fatal("Invalid PhysX cloth compartment");
    uint32_t previous_compartment = compartment ? MEM32(compartment) : 0;
    /* SDK 2.7.3 rejects a cloth compartment unless NX_CLF_HARDWARE is set (1E13CCBB). */
    if (compartment) MEM32(compartment) = 0;
    MEM32(field) = cpu;
    original();
    MEM32(field) = previous;
    if (compartment) MEM32(compartment) = previous_compartment;
    if (cpu != previous) {
        static unsigned reports;
        if (reports++ < 16) void_log("[physx] %s hardware effects -> original CPU simulation: %s", kind, g_eax ? "created" : "creation failed");
    }
}

static void physx_cpu_scene(void) { physx_cpu_create(physx_scene, 0x38, 0, "scene"); }
static void physx_cpu_cloth(void) { physx_cpu_create(physx_cloth, 0x100, 0x2000, "cloth"); }
static void physx_cpu_fluid(void) { physx_cpu_create(physx_fluid, 0x11C, 0x10, "fluid"); }

static void physx_effects_available(void)
{
    /* The compatibility processor implements the effects on the CPU; no PPU/CUDA device is enumerated. */
    g_eax = 1;
    g_esp += 4;
}

void __wrap_sub_00B6AF10(void)
{
    uint32_t result = ARG(0);
    if (!void_vm_writable(result, 12)) void_fatal("Invalid compatibility result buffer");
    /* Match the disabled appraisal's saved levels; keep the player's SystemSettings. */
    MEM32(result) = MEM32(result + 4) = MEM32(result + 8) = 5;
    g_eax = result;
    g_esp += 4;
}

extern void void_physx_native_init(void);
extern void __wrap_sub_1E1E5840(void);
extern void void_render_native_init(void);
extern void void_game_native_init(void);
extern void void_render_hash_init(void);
extern void void_render_draw_native_init(void);
extern void void_render_visibility_native_init(void);
extern void void_render_sparse_native_init(void);
extern void void_render_bitarray_native_init(void);
extern void void_render_light_native_init(void);
extern void void_render_occlusion_native_init(void);
extern void void_ai_native_init(void);
extern void void_ai_reach_native_init(void);
extern void void_ai_perception_native_init(void);
extern void void_ai_trace_native_init(void);
extern void void_crt_native_init(void);
extern void void_core_native_init(void);
extern void void_collision_native_init(void);
extern void void_lzo_native_init(void);
extern void void_particle_native_init(void);
extern void void_site_cache_init(void);
extern void void_query_wait_init(void);
extern void void_rhi_native_init(void);
extern void rhi_trace_init(void);
extern void rhi_boot_install(void);
extern int rhi_boot_mode(void);
extern void rhi_boot_capture(void);
extern void __wrap_sub_0158D870(void), __wrap_sub_0158BC90(void), __wrap_sub_0158CD20(void);
extern void __wrap_sub_0158B6B0(void);
extern void __wrap_sub_0158C950(void);
extern void __wrap_sub_01596A70(void);
extern int rhi_boot_native_enabled(void);
extern void rhi_boot_event_init(void);

/* Literal registrations belong in a .c file for builder full-register
 * discovery. Direct generated calls additionally need UE3_NATIVE_TARGETS. */
void rhi_boot_install(void)
{
    rhi_boot_capture(); /* userdata/rhi-boot and userdata/rhi-token, once per process */
    if (!rhi_boot_mode()) return;
    void_dispatch_add(0x0158D870u, __wrap_sub_0158D870);
    void_dispatch_add(0x0158BC90u, __wrap_sub_0158BC90);
    void_dispatch_add(0x0158CD20u, __wrap_sub_0158CD20);
    /* vtable-only. Absent unless rhi-boot=1, rhi-token=1 and mode 1, so the
     * lifted bodies still run for mode 0, mode 2 and switch-absent. None of
     * these addresses is in UE3_NATIVE_TARGETS. 01596A70 is SetDepthBoundsTest:
     * its lift dereferences [RHI+0xC], which stays 0 for the native-boot life. */
    if (rhi_boot_native_enabled()) {
        void_dispatch_add(0x0158B6B0u, __wrap_sub_0158B6B0);
        void_dispatch_add(0x0158C950u, __wrap_sub_0158C950);
        void_dispatch_add(0x01596A70u, __wrap_sub_01596A70);
        void_dispatch_add(0x01590FE0u, rhi_boot_event_init);
    }
}

void void_features_init(void)
{
    void_site_cache_init();
    void_log("[execution] %s; applies until process restart", void_native_mode(1) ?
             "optimal (ARM64 optimizations; experimental defaults preserved)" :
             "exact (recompiled x86 algorithms; manual game kernels disabled)");
    void_physx_native_init();
    void_dispatch_add(0x1E1E5840u, __wrap_sub_1E1E5840);
    void_render_native_init();
    void_game_native_init();
    void_render_hash_init();
    void_render_draw_native_init();
    void_render_visibility_native_init();
    void_render_sparse_native_init();
    void_render_bitarray_native_init();
    void_render_light_native_init();
    void_render_occlusion_native_init();
    void_ai_native_init();
    void_ai_reach_native_init();
    void_ai_perception_native_init();
    void_ai_trace_native_init();
    void_crt_native_init();
    void_core_native_init();
    void_collision_native_init();
    void_lzo_native_init();
    void_particle_native_init();
    void_query_wait_init();
    void_rhi_native_init();
    rhi_trace_init();
    rhi_boot_install();
    void_dispatch_add(0x00B6AF10u, __wrap_sub_00B6AF10);
    physx_scene = void_dispatch_find(0x1E12A1D0u);
    physx_cloth = void_dispatch_find(0x1E13C930u);
    physx_fluid = void_dispatch_find(0x1E13AED0u);
    if (!physx_scene || !physx_cloth || !physx_fluid) void_fatal("PhysX CPU compatibility entry points unavailable");
    void_dispatch_add(0x1E12A1D0u, physx_cpu_scene);
    void_dispatch_add(0x1E13C930u, physx_cpu_cloth);
    void_dispatch_add(0x1E13AED0u, physx_cpu_fluid);
    void_dispatch_add(0x1E1276D0u, physx_effects_available);
    void_dispatch_add(0x010FC820u,__wrap_sub_010FC820);
    void_log("[ut3] PC hardware appraisal disabled; graphics are selected by the player");
    void_log("[physx] hardware-effects compatibility uses the original CPU solver (scenes, cloth, fluids); no PPU/CUDA");
}
