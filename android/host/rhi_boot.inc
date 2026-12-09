/* RH19 preparation. This is an independent boot candidate and observer, NOT
 * a native-only device. Keep the compatibility bootstrap until every lifted
 * device consumer and the direct-call builder hooks have been migrated. */
static RhiBootCounters rhi_boot_counts;
static unsigned rhi_boot_phase; /* serialized producer: 0 closed, 1 adapter,
                                 2 backend ready, 3 device, 4 completed */

static void rhi_boot_check(int equal)
{
    __atomic_fetch_add(&rhi_boot_counts.compares, 1, __ATOMIC_RELAXED);
    if (!equal) __atomic_fetch_add(&rhi_boot_counts.mismatches, 1, __ATOMIC_RELAXED);
}
void rhi_boot_counters(RhiBootCounters *out)
{
#define BOOT_LOAD(field) out->field = __atomic_load_n(&rhi_boot_counts.field, __ATOMIC_RELAXED)
    BOOT_LOAD(adapters); BOOT_LOAD(devices); BOOT_LOAD(com_boot);
    BOOT_LOAD(backend_ready); BOOT_LOAD(resets); BOOT_LOAD(teardowns);
    BOOT_LOAD(compares); BOOT_LOAD(mismatches); BOOT_LOAD(expected_legacy);
#undef BOOT_LOAD
}
static void rhi_boot_resource(const char *family)
{
    if (!strcmp(family, "IDirect3D9")) {
        rhi_boot_phase = 1;
        __atomic_fetch_add(&rhi_boot_counts.adapters, 1, __ATOMIC_RELAXED);
    }
    if (!strcmp(family, "IDirect3DDevice9"))
        __atomic_fetch_add(&rhi_boot_counts.devices, 1, __ATOMIC_RELAXED);
    if (rhi_boot_phase && rhi_boot_phase < 4)
        __atomic_fetch_add(&rhi_boot_counts.com_boot, 1, __ATOMIC_RELAXED);
}
enum { RHI_BOOT_READY, RHI_BOOT_DEVICE, RHI_BOOT_COMPLETE, RHI_BOOT_RESET, RHI_BOOT_DESTROY };
static void rhi_boot_step(unsigned step)
{
    if (rhi_mode != 2 && !rhi_trace_enabled) return;
    if (step == RHI_BOOT_READY) {
        if (rhi_mode == 2) {
            /* Legacy asks the virtual adapter before starting the renderer.
             * Native must probe first. Only this known difference is exempt. */
            rhi_boot_check(rhi_boot_phase == 1);
            if (rhi_boot_phase == 1)
                __atomic_fetch_add(&rhi_boot_counts.expected_legacy, 1, __ATOMIC_RELAXED);
        }
        rhi_boot_phase = 2;
        if (rhi_trace_enabled) __atomic_fetch_add(&rhi_boot_counts.backend_ready, 1, __ATOMIC_RELAXED);
    } else if (step == RHI_BOOT_DEVICE) {
        if (rhi_mode == 2) rhi_boot_check(rhi_boot_phase == 2);
        rhi_boot_phase = 3;
    } else if (step == RHI_BOOT_COMPLETE) {
        if (rhi_mode == 2) rhi_boot_check(rhi_boot_phase == 3);
        rhi_boot_phase = 4;
    } else if (step == RHI_BOOT_RESET) {
        if (rhi_trace_enabled) __atomic_fetch_add(&rhi_boot_counts.resets, 1, __ATOMIC_RELAXED);
    } else if (step == RHI_BOOT_DESTROY) {
        rhi_boot_phase = 0;
        if (rhi_trace_enabled) __atomic_fetch_add(&rhi_boot_counts.teardowns, 1, __ATOMIC_RELAXED);
    }
}

/* A byte candidate uses the retained PC capability contract, not fill_caps's
 * guest output. Limits are selected-backend observations; no GL/VK call here. */
static void rhi_boot_caps(uint8_t out[304])
{
    for (unsigned i = 0; i < 304; ++i) {
        char byte[3] = {pc_caps_hex[2*i], pc_caps_hex[2*i+1], 0};
        out[i] = (uint8_t)strtoul(byte, NULL, 16);
    }
    const unsigned offsets[] = {88, 92, 96, 104, 260};
    const uint32_t limits[] = {
        d3d_gl_limits.max_texture ? d3d_gl_limits.max_texture : 8192,
        d3d_gl_limits.max_texture ? d3d_gl_limits.max_texture : 8192,
        d3d_gl_limits.max_3d_texture ? d3d_gl_limits.max_3d_texture : 2048,
        d3d_gl_limits.max_texture ? d3d_gl_limits.max_texture : 8192,
        d3d_gl_limits.max_draw_buffers ? d3d_gl_limits.max_draw_buffers : 4};
    for (unsigned i = 0; i < 5; ++i) {
        uint32_t value; memcpy(&value, out + offsets[i], 4);
        if (value > limits[i]) memcpy(out + offsets[i], &limits[i], 4);
    }
}
static uint32_t rhi_boot_number(const char *name, uint32_t low, uint32_t high, uint32_t fallback)
{
    const char *s = getenv(name);
    if (!s || *s < '0' || *s > '9') return fallback;
    char *end; unsigned long n = strtoul(s, &end, 10);
    return !*end && n >= low && n <= high ? (uint32_t)n : fallback;
}
static int rhi_boot_display(uint32_t size[2])
{
    uint32_t limit = d3d_gl_limits.max_texture ? d3d_gl_limits.max_texture : 8192;
    size[0] = rhi_boot_number("UT3_RENDER_WIDTH", 8, limit, 0);
    size[1] = rhi_boot_number("UT3_RENDER_HEIGHT", 8, limit, 0);
    if (size[0] && size[1] && size[0] >= size[1]) return 1;
    int w = 0, h = 0;
    if (!void_android_display_size || !void_android_display_size(&w, &h)) void_input_screen_size(&w, &h);
    size[0] = (uint32_t)w; size[1] = (uint32_t)h;
    return w > 0 && h > 0 && (uint32_t)w <= limit && (uint32_t)h <= limit;
}
static unsigned rhi_boot_modes(uint32_t out[25][2])
{
    static const uint32_t pc[][2] = {{640,480},{800,600},{1024,768},{1152,864},
        {1280,720},{1280,768},{1280,800},{1280,960},{1280,1024},{1360,768},
        {1366,768},{1440,900},{1560,720},{1600,900},{1600,1200},{1680,1050},
        {1920,1080},{2340,1080}};
    memcpy(out, pc, sizeof pc);
    uint32_t extra[7][2]; unsigned extras = 0, count = 18;
    if (rhi_boot_display(extra[extras])) ++extras;
    int w = 0, h = 0;
    uint32_t limit = d3d_gl_limits.max_texture ? d3d_gl_limits.max_texture : 8192;
    if (void_android_display_size && void_android_display_size(&w, &h) && h >= 16 && w >= h && w <= 8192) {
        for (unsigned p = 50; p <= 90; p += 10) {
            uint32_t x = ((uint32_t)w*p + 50)/100;
            if (x <= limit) { extra[extras][0] = x; extra[extras++][1] = ((uint32_t)h*p + 50)/100; }
        }
        uint32_t x = ((uint32_t)w + 7) & ~7u;
        if (x <= limit) { extra[extras][0] = x; extra[extras++][1] = (uint32_t)h; }
    }
    for (unsigned i = 0; i < extras; ++i) {
        unsigned j = 0;
        while (j < count && (out[j][0] != extra[i][0] || out[j][1] != extra[i][1])) ++j;
        if (j == count) { memcpy(out[count], extra[i], sizeof extra[i]); ++count; }
    }
    return count;
}
static uint32_t rhi_boot_format(uint32_t usage, uint32_t type, uint32_t format)
{
    const d3d_format *f = d3d_format_find(format);
    if (!f || type == 6 || type == 7) return D3DERR_NOTAVAILABLE;
    int supported;
    if (usage & 2) supported = f->depth && (type == 1 || (type == 3 &&
        (format == FOURCC('I','N','T','Z') || format == FOURCC('D','F','2','4') || format == FOURCC('D','F','1','6'))));
    else if (f->depth) supported = 0;
    else if (usage & 1) supported = f->render_target && (format != FOURCC('N','U','L','L') || type == 1);
    else if (type == 4 && f->block_bytes) supported = 1;
    else if (usage & 0x100000) supported = f->is_float || format == 21;
    else if (usage & 0x80000) supported = 1;
    else if (usage & 0x20000) supported = format != 114 && format != 115 && format != 116 && format != 34 && format != 36 && format != 81;
    else if (usage & 0x40000) supported = format == 21 || format == 22 || format == FOURCC('D','X','T','1') || format == FOURCC('D','X','T','3') || format == FOURCC('D','X','T','5');
    else if (usage & 0x10000) supported = format == 21 || format == 22;
    else supported = format != FOURCC('N','U','L','L');
    return !supported ? D3DERR_NOTAVAILABLE : (usage & D3DUSAGE_AUTOGENMIPMAP) &&
        (f->block_bytes || f->conv != CONV_NONE) ? D3DOK_NOAUTOGEN : D3D_OK;
}
static void rhi_boot_adapter_observe(unsigned slot, uint32_t result)
{
    uint32_t sizes[25][2], expected[4];
    unsigned n;
    uint32_t hr = D3D_OK;
    switch (slot) {
    case 4: rhi_boot_check(result == 1); return;
    case 5:
        if (ARG(1)) hr = D3DERR_INVALIDCALL;
        else {
            uint8_t identifier[1100] = {0};
            const uint32_t version[] = {0x0010069C, 0x00200000, 0x10DE, 0x2882, 0x51611462, 161};
            memcpy(identifier, "nvldumd.dll", sizeof "nvldumd.dll");
            memcpy(identifier + 512, "NVIDIA GeForce RTX 4060", sizeof "NVIDIA GeForce RTX 4060");
            memcpy(identifier + 1024, "\\\\.\\DISPLAY1", sizeof "\\\\.\\DISPLAY1");
            memcpy(identifier + 1056, version, sizeof version);
            rhi_boot_check(!memcmp(GPTR(ARG(3)), identifier, sizeof identifier));
        }
        break;
    case 6:
        n = rhi_boot_modes(sizes);
        rhi_boot_check(result == (!ARG(1) && (ARG(2) == 22 || ARG(2) == 23) ? n : 0)); return;
    case 7:
        n = rhi_boot_modes(sizes);
        if (ARG(1) || (ARG(2) != 22 && ARG(2) != 23) || ARG(3) >= n) hr = D3DERR_INVALIDCALL;
        else {
            expected[0] = sizes[ARG(3)][0]; expected[1] = sizes[ARG(3)][1];
            expected[2] = rhi_boot_number("UT3_FPS_LIMIT", 1, 1000, 60); expected[3] = ARG(2);
            rhi_boot_check(!memcmp(GPTR(ARG(4)), expected, sizeof expected));
        }
        break;
    case 8:
        if (ARG(1) || !rhi_boot_display(expected)) hr = D3DERR_INVALIDCALL;
        else {
            expected[2] = rhi_boot_number("UT3_FPS_LIMIT", 1, 1000, 60); expected[3] = 22;
            rhi_boot_check(!memcmp(GPTR(ARG(2)), expected, sizeof expected));
        }
        break;
    case 9:
        if ((ARG(3) != 22 && ARG(3) != 23) || (ARG(4) != 0 && ARG(4) != 21 && ARG(4) != 22 && ARG(4) != 23)) hr = D3DERR_NOTAVAILABLE;
        break;
    case 10: hr = rhi_boot_format(ARG(4), ARG(5), ARG(6)); break;
    case 14: {
        uint8_t caps[304]; rhi_boot_caps(caps);
        rhi_boot_check(!memcmp(GPTR(ARG(3)), caps, sizeof caps)); break;
    }
    default: return;
    }
    rhi_boot_check(result == hr);
}

/* Only cold adapter entries use this macro; draw/setter paths are untouched. */
#define RHI_BOOT_ADAPTER(name, nargs, slot) \
    static uint32_t d3d9_##name##_impl(void); \
    static void d3d9_##name(void) { \
        if (__builtin_expect(rhi_trace_enabled, 0)) rhi_trace_com(#name, d3d9_##name, THIS_); \
        uint32_t result = d3d9_##name##_impl(); \
        if (rhi_mode == 2) rhi_boot_adapter_observe(slot, result); \
        g_eax = result; g_esp += 4u + 4u*(nargs); \
    } \
    static uint32_t d3d9_##name##_impl(void)

/* These wrappers forward exactly once unless userdata/rhi-boot is "1",
 * userdata/rhi-token is "1" (both read once at startup) and the startup mode
 * is 1. make_backbuffer still COM-wraps until slice 3, so a boot byte without
 * the token byte must stay on the lifted path. --wrap and same-unit rewriting
 * are still required; dispatcher registration alone is insufficient.
 * rhi_trace.inc keeps the frozen "native-only-contexts=0 cutover=blocked" line. */
#include <stdio.h>
extern const char *void_data_dir(void);
extern uint32_t void_call_guest_this(uint32_t va, uint32_t this_ptr, int nargs, const uint32_t *args);
extern void sub_00E65540(void);
extern uint32_t d3d_boot_open(uint32_t width, uint32_t height);
extern uint32_t d3d_boot_reset(uint32_t width, uint32_t height);
extern void d3d_boot_frame(void);
extern void d3d_boot_close(void);

static int rhi_boot_file, rhi_boot_token, rhi_boot_captured;
static uint32_t rhi_boot_status_value;
static int rhi_boot_have;
static uint32_t rhi_boot_w, rhi_boot_h;
static int rhi_boot_bound;
static uint32_t rhi_boot_bound_rhi;
static void *rhi_boot_bound_legacy;

static int rhi_boot_switch(const char *name)
{
    char path[1100];
    snprintf(path, sizeof path, "%s/%s", void_data_dir(), name);
    FILE *file = fopen(path, "rb");
    int value = file ? fgetc(file) : EOF;
    if (file) fclose(file);
    return value == '1';
}
void rhi_boot_capture(void)
{
    if (rhi_boot_captured) return;
    rhi_boot_captured = 1;
    rhi_boot_file = rhi_boot_switch("rhi-boot");
    /* Second startup read. The frame path does not open either file again. */
    rhi_boot_token = rhi_boot_switch("rhi-token");
}
/* Native open still reaches make_backbuffer's COM wrap. Stay on __real unless
 * slice 3's token is on as well. */
static int rhi_boot_native_on(void)
{
    return rhi_boot_file && rhi_boot_token && rhi_mode == 1;
}
/* features.c registers 0158B6B0 only through this. The predicate stays static. */
int rhi_boot_native_enabled(void)
{
    return rhi_boot_native_on();
}
uint32_t rhi_boot_status(void) { return rhi_boot_status_value; }

static void rhi_boot_bind(uint32_t rhi, void *legacy, int with_assoc)
{
    if (!rhi) return;
    if (!(rhi_boot_bound && rhi_boot_bound_rhi == rhi && rhi_boot_bound_legacy == legacy)) {
        if (rhi_boot_bound && rhi_boot_bound_rhi == rhi) rhi_context_unregister(rhi);
        if (rhi_context_register(rhi, legacy)) {
            rhi_boot_bound = 1;
            rhi_boot_bound_rhi = rhi;
            rhi_boot_bound_legacy = legacy;
        }
    }
    if (with_assoc && rhi_mode != 1)
        rhi_context_associate(rhi, MEM32(rhi + 0xC), rhi_mode);
    rhi_context_binding = (RhiContextBinding){rhi, MEM32(rhi + 0xC), legacy};
}
static void rhi_boot_unbind(uint32_t rhi)
{
    rhi_context_unregister(rhi);
    if (rhi_boot_bound_rhi == rhi) {
        rhi_boot_bound = 0;
        rhi_boot_bound_rhi = 0;
        rhi_boot_bound_legacy = NULL;
    }
    if (rhi_context_binding.guest == rhi) rhi_context_binding = (RhiContextBinding){0};
}

/* Guest ctor outputs from functions_0692.c sub_0158D870: caps+0xCC is the
 * pixel-shader version (stack+0xF4) and caps+0xEC is the bitfield (stack+0x114). */
static void rhi_boot_publish(uint32_t self)
{
    uint8_t caps[304];
    rhi_boot_caps(caps);
    uint32_t ps, bits;
    memcpy(&ps, caps + 0xCC, 4);
    memcpy(&bits, caps + 0xEC, 4);
    MEM32(0x1DF1380) = bits & 1u;
    MEM32(0x1DF1384) = bits & 1u;
    MEM32(0x1DF1388) = (bits >> 1) & 1u;
    MEM32(0x1DF1394) = (bits >> 2) & 1u;
    MEM32(0x1DF1398) = (bits >> 8) & 1u;
    if ((ps & 0xFF00u) < 0x300u) MEM32(0x1DECB50) = 3u;
    if (MEM32(0x1DBDD0C)) MEM32(0x1DECB50) = 0;
    {
        uint32_t plat = MEM32(0x1DECB50);
        MEM32(0x1DECB54) = MEM32(plat * 4u + 0x1763918u);
    }
    MEM32(0x1D19F40) = 0;
    MEM32(0x1D19F64) = 0x74u;
    MEM32(0x1D19F88) = 0x15u;
    MEM32(0x1D19FAC) = 0x32u;
    MEM32(0x1D19FD0) = 0;
    MEM32(0x1D19FF4) = 0x31545844u;
    MEM32(0x1D1A018) = 0x33545844u;
    MEM32(0x1D1A03C) = 0x35545844u;
    MEM32(0x1D1A060) = 0x59565955u;
    MEM32(0x1D1A0CC) = 0x4Bu;
    MEM32(0x1D1A0F0) = 0x4Du;
    MEM32(0x1D1A114) = 0x4Du;
    MEM32(0x1D1A138) = 0x72u;
    MEM32(0x1D1A15C) = 0x22u;
    MEM32(0x1D1A180) = 0x70u;
    MEM32(0x1D1A1A4) = 0x73u;
    MEM32(0x1D1A210) = 0x34324644u;
    for (uint32_t i = 0; i < 0xA4u; i += 4u) MEM32(self + i) = 0;
    MEM32(self) = 0x01BA8970u;
    MEM32(self + 0x3C) = 0x01BA8950u;
    MEM32(self + 0x50) = self;
    MEM32(self + 0x58) = self;
    MEM32(self + 0x6C) = 8u;
}
static void rhi_boot_viewport_size(uint32_t rhi, uint32_t *w, uint32_t *h)
{
    *w = *h = 0;
    uint32_t count = MEM32(rhi + 0x18), array = MEM32(rhi + 0x14);
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t vp = MEM32(array + i * 4u);
        uint32_t vw = MEM32(vp + 0x10), vh = MEM32(vp + 0x14);
        if (vw > *w) *w = vw;
        if (vh > *h) *h = vh;
    }
}
static void rhi_boot_walk(unsigned slot)
{
    sub_00E65540();
    for (uint32_t node = g_eax ? MEM32(g_eax) : 0; node; node = MEM32(node + 4u)) {
        uint32_t obj = MEM32(node);
        void_call_guest_this(MEM32(MEM32(obj) + slot), obj, 0, NULL);
    }
}
static void rhi_boot_notify(void)
{
    uint32_t a = g_eax, b = g_ebx, c = g_ecx, d = g_edx, sp = g_esp, p = g_ebp, s = g_esi, i = g_edi;
    /* 0158C765 asserts 0, then 0158C789 publishes 1 before both walks.
     * This is GIsRHIInitialized: later InitResource (00E656A0) must call
     * InitDynamicRHI/InitRHI, including vertex-declaration creation. Keep it
     * set until the existing release/cleanup path clears it. */
    MEM32(0x1DF1340) = 1;
    rhi_boot_walk(4u);
    rhi_boot_walk(0xCu);
    g_eax = a; g_ebx = b; g_ecx = c; g_edx = d; g_esp = sp; g_ebp = p; g_esi = s; g_edi = i;
}
/* Mode 1 accepts the boot device through the registered instance
 * (rhi_device / rhi_viewport_device), and those helpers compare [RHI+0xC]
 * with com.guest. d3d_boot_open leaves com.guest 0 and the store below writes
 * that 0, so the two match once the context exists. CreateTexture2D's hook
 * calls the lift while unbound, and the lift's vtable load of [this+0xC] is
 * ADDR(0). Bind before either walk. */
/* The lifted update completes these GPixelFormats fields, not the ctor.
 * Native boot bypasses both routines. Use the same host CheckDeviceFormat
 * contract, including float target byte sizes and UYVY support/flags. */
static int format_supported(uint32_t usage, uint32_t rtype, uint32_t format);
static void rhi_boot_target_formats(void)
{
    /* 0158C23A..27E: an unsupported float RT clears the existing capability;
     * a supported format must not re-enable a configuration-disabled one. */
    if (!format_supported(1, D3DRTYPE_TEXTURE, 113)) MEM32(0x1DED7A0) = 0;
    int float_targets = MEM32(0x1DED7A0) != 0;
    MEM32(0x1D1A084) = MEM32(0x1D1A0A8) = float_targets ? 113u : 21u;
    MEM32(0x1D1A07C) = MEM32(0x1D1A0A0) = float_targets ? 8u : 4u;
    /* 0158C375..3C3: the sRGB flag changes only for a supported UYVY texture. */
    int uyvy = format_supported(0x200u, D3DRTYPE_TEXTURE, 0x59565955u);
    MEM32(0x1D1A068) = (uint32_t)uyvy;
    if (uyvy) {
        if (format_supported(0x10000u, D3DRTYPE_TEXTURE, 0x59565955u)) MEM32(0x1D1A064) &= ~1u;
        else MEM32(0x1D1A064) |= 1u;
    }
    MEM32(0x1D1A15C) = format_supported(1, D3DRTYPE_TEXTURE, 34) ? 34u : 21u;
    MEM32(0x1D1A1C8) = format_supported(1, D3DRTYPE_TEXTURE, 31) ? 31u : 21u;
    MEM32(0x1D1A1EC) = MEM32(0x1DED7A0) && format_supported(1, D3DRTYPE_TEXTURE, 36) ? 36u : 21u;
}
void rhi_boot_backbuffer(uint32_t rhi, d3d_surface *surface);
static void rhi_boot_notify_bound(uint32_t self)
{
    /* 0158C714/744 publish the W12 backbuffer before resource callbacks. */
    rhi_boot_backbuffer(self, g_d3d_device->backbuffer);
    rhi_boot_target_formats();
    rhi_boot_bind(self, g_d3d_device, 1);
    rhi_boot_notify();
}
static void rhi_boot_native_ctor(uint32_t self)
{
    /* sub_0158DD20 GMallocs 0xA4 unzeroed and calls this with ECX=that block.
     * +0x14/+0x18 are filled only later, immediately before 0158BC90. */
    rhi_boot_publish(self);
}
static void rhi_boot_native_update(uint32_t self)
{
    uint32_t w, h;
    rhi_boot_viewport_size(self, &w, &h);
    if (!rhi_boot_have) {
        rhi_boot_status_value = d3d_boot_open(w, h);
        if (rhi_boot_status_value == D3D_OK && g_d3d_device) {
            rhi_boot_w = w;
            rhi_boot_h = h;
            rhi_boot_have = 1;
            MEM32(self + 0x24) = 0;
            rhi_boot_notify_bound(self);
        }
    } else if (w != rhi_boot_w || h != rhi_boot_h || MEM32(self + 0x24)) {
        rhi_boot_status_value = d3d_boot_reset(w, h);
        if (rhi_boot_status_value == D3D_OK) {
            rhi_boot_w = w;
            rhi_boot_h = h;
            MEM32(self + 0x24) = 0;
            rhi_boot_notify_bound(self);
        }
    } else {
        d3d_boot_frame();
    }
    if (!g_d3d_device) return;
    MEM32(self + 0xC) = g_d3d_device->com.guest;
    MEM32(0x1E1907C) = MEM32(self + 0xC);
    rhi_boot_bind(self, g_d3d_device, 1);
}
static void rhi_boot_native_cleanup(uint32_t self)
{
    rhi_boot_backbuffer(self, NULL);
    rhi_boot_unbind(self);
    /* Lifted 0158CD68 writes 0. */
    MEM32(0x1DF1340) = 0;
    d3d_boot_close();
    rhi_boot_have = 0;
}
static void rhi_boot_abi(uint32_t sp, uint32_t self, uint32_t b, uint32_t p, uint32_t s, uint32_t d, int constructor)
{
    g_esp = sp + 4u;
    g_ebx = b;
    g_ebp = p;
    g_esi = s;
    g_edi = d;
    if (constructor) g_eax = self;
}

#define RHI_BOOT_BOUNDARY(va, constructor, native_fn) \
    extern void sub_##va(void); \
    extern void __real_sub_##va(void) __attribute__((weak)); \
    void __wrap_sub_##va(void) { \
        uint32_t sp = g_esp, self = g_ecx, b = g_ebx, p = g_ebp, s = g_esi, d = g_edi; \
        if (rhi_boot_native_on()) { \
            native_fn(self); \
            rhi_boot_abi(sp, self, b, p, s, d, constructor == 1); \
        } else { \
            if (constructor == 2) rhi_boot_unbind(self); \
            if (__real_sub_##va) __real_sub_##va(); else sub_##va(); \
            if (rhi_mode == 2) { \
                rhi_boot_check(g_esp == sp + 4 && g_ebx == b && g_ebp == p && g_esi == s && g_edi == d); \
                if (constructor == 1) rhi_boot_check(g_eax == self); \
            } \
            if (constructor == 1) rhi_boot_bind(self, g_d3d_device, 0); \
            else if (constructor == 0) rhi_boot_bind(self, g_d3d_device, 1); \
        } \
    }
RHI_BOOT_BOUNDARY(0158D870, 1, rhi_boot_native_ctor)
RHI_BOOT_BOUNDARY(0158BC90, 0, rhi_boot_native_update)
RHI_BOOT_BOUNDARY(0158CD20, 2, rhi_boot_native_cleanup)
#undef RHI_BOOT_BOUNDARY

/* make_backbuffer's size when the window is not positive (d3d9_device.c:421-422). */
static void rhi_boot_resolution(uint32_t size[2])
{
    if (rhi_boot_display(size) && size[0] && size[1]) return;
    size[0] = 1280;
    size[1] = 720;
}

/* GetSupportedResolution (D3D9Device.cpp, vtable+0x170) is the lifted method
 * that check()s the IDirect3D9 at RHI+8. Native boot never publishes one.
 * No generated TU has RECOMP_CALL(sub_0158B6B0); the vtable ICALL is enough,
 * so this stays off UE3_NATIVE_TARGETS. Switch-absent mode 1 calls the lift. */
extern void sub_0158B6B0(void);
void __wrap_sub_0158B6B0(void)
{
    uint32_t sp = g_esp, b = g_ebx, p = g_ebp, s = g_esi, d = g_edi;
    if (!rhi_boot_native_on()) { sub_0158B6B0(); return; }
    uint32_t width_ptr = MEM32(sp + 4), height_ptr = MEM32(sp + 8);
    uint32_t size[2];
    rhi_boot_resolution(size);
    if (width_ptr) MEM32(width_ptr) = size[0];
    if (height_ptr) MEM32(height_ptr) = size[1];
    void_log("[rhi-boot] GetSupportedResolution %ux%u", size[0], size[1]);
    g_eax = 1; /* a written size, including the 1280x720 fallback, returns 1 */
    g_ebx = b; g_ebp = p; g_esi = s; g_edi = d;
    g_esp = sp + 12; /* ret 8 */
}

/* GetAvailableResolutions (vtable+0x16C). [this+8]==0 returns eax 0 (functions_0692.c:2475-2487).
 * Otherwise the lift returns eax 1 and appends 12-byte modes through sub_01279C50:
 * Width, Height, RefreshRate. Callers (functions_0095.c:5955, functions_0305.c:17080)
 * skip when eax is 0 and walk Data/Num at stride 12. One mode, the display size.
 * Refresh is adapter_refresh_rate()'s default, written by EnumAdapterModes
 * (d3d9_device.c:116 and :187). Off the gate the lift runs unchanged. */
extern void sub_0158C950(void);
extern void sub_01279C50(void);
void __wrap_sub_0158C950(void)
{
    uint32_t sp = g_esp, b = g_ebx, p = g_ebp, s = g_esi, d = g_edi;
    if (!rhi_boot_native_on()) { sub_0158C950(); return; }
    uint32_t array = MEM32(sp + 4);
    uint32_t size[2];
    rhi_boot_resolution(size);
    if (array) {
        g_ecx = array;
        g_esp = sp - 8u;
        MEM32(g_esp) = 0xDEAD0000u;
        MEM32(g_esp + 4) = 1u; /* TArray<FScreenResolution>::Add(1), ret 4 */
        sub_01279C50();
        uint32_t index = g_eax, data = MEM32(array);
        if (data) {
            uint32_t elem = data + index * 12u;
            MEM32(elem) = size[0];
            MEM32(elem + 4) = size[1];
            MEM32(elem + 8) = 60u;
        }
    }
    void_log("[rhi-boot] GetAvailableResolutions %ux%u", size[0], size[1]);
    g_eax = 1;
    g_ebx = b; g_ebp = p; g_esi = s; g_edi = d;
    g_esp = sp + 12; /* ret 8 */
}

/* SetDepthBoundsTest (01596A70, vtable slot 50, ret 12). Every live path of
 * the lift loads [this+0xC] and calls through that COM device. Native boot
 * leaves the slot 0 for the whole session, so the first movie or frame call
 * is ADDR(0). features.c registers this only while rhi_boot_native_on() is
 * true; the body still forwards to the lift when the gate is off. [RHI+0x38]
 * stays 0 because publish zeros the object, which is the phone path: clip
 * planes 0 and 1, plus the depth-bias global the rasterizer adds. The NVDB
 * path (state 0xB4/0xB6/0xB7) does not write that global. Guest clamps match
 * comiss: an unordered Z becomes 0 before the divide, and an unordered NV
 * quotient becomes the 1.0 at 0x17343D8. */
extern void sub_01596A70(void);
void rhi_boot_depth_publish(d3d_device *d, const void *addr, uint32_t n, unsigned state);

static float rhi_boot_f32(uint32_t bits)
{
    float f;
    memcpy(&f, &bits, 4);
    return f;
}
static uint32_t rhi_boot_bits(float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}
static void rhi_boot_set_rs(d3d_device *dev, uint32_t state, uint32_t value)
{
    if (!dev || state >= 256u) return;
    if (dev->recording) {
        dev->recording->state.rs[state] = value;
        dev->recording->rec_rs[state] = 1;
        return;
    }
    if (dev->st.rs[state] == value) return;
    dev->st.rs[state] = value;
    rhi_boot_depth_publish(dev, &dev->st.rs[state], 4u, state);
}
static void rhi_boot_set_clip(d3d_device *dev, unsigned index, const float plane[4])
{
    if (!dev || index >= 6u || !plane) return;
    if (dev->recording) {
        memcpy(dev->recording->state.clip_planes[index], plane, 16);
        dev->recording->rec_clip[index] = 1;
        return;
    }
    memcpy(dev->st.clip_planes[index], plane, 16);
    rhi_boot_depth_publish(dev, dev->st.clip_planes[index], 16u, 256u);
}
void __wrap_sub_01596A70(void)
{
    uint32_t sp = g_esp, self = g_ecx, b = g_ebx, p = g_ebp, s = g_esi, saved_edi = g_edi;
    if (!rhi_boot_native_on()) { sub_01596A70(); return; }
    uint32_t enable = MEM32(sp + 4);
    int nv = MEM32(self + 0x38) != 0;
    d3d_device *dev = g_d3d_device;
    if (!enable) {
        if (nv) rhi_boot_set_rs(dev, 0xB4u, 0);
        else {
            rhi_boot_set_rs(dev, 0x98u, 0);
            MEM32(0x01DF1368u) = 0;
        }
    } else if (nv) {
        float one = rhi_boot_f32(MEM32(0x017343D8u));
        uint32_t near_ptr = MEM32(sp + 8), far_ptr = MEM32(sp + 12);
        float nz = rhi_boot_f32(MEM32(near_ptr + 8u));
        float nw = rhi_boot_f32(MEM32(near_ptr + 12u));
        float fz = rhi_boot_f32(MEM32(far_ptr + 8u));
        float fw = rhi_boot_f32(MEM32(far_ptr + 12u));
        float minz, maxz;
        if (!(nz >= 0.f)) nz = 0.f;
        if (!(fz >= 0.f)) fz = 0.f;
        minz = nz / nw;
        maxz = fz / fw;
        if (minz < 0.f) minz = 0.f;
        else if (!(minz < one)) minz = one;
        if (maxz < 0.f) maxz = 0.f;
        else if (!(maxz < one)) maxz = one;
        rhi_boot_set_rs(dev, 0xB4u, 0x4244564Eu);
        if (maxz >= minz) {
            rhi_boot_set_rs(dev, 0xB6u, rhi_boot_bits(minz));
            rhi_boot_set_rs(dev, 0xB7u, rhi_boot_bits(maxz));
        }
    } else {
        float k1 = rhi_boot_f32(MEM32(0x017343D8u));
        float k2 = rhi_boot_f32(MEM32(0x0174C05Cu));
        uint32_t near_ptr = MEM32(sp + 8), far_ptr = MEM32(sp + 12);
        float nz = rhi_boot_f32(MEM32(near_ptr + 8u));
        float nw = rhi_boot_f32(MEM32(near_ptr + 12u));
        float fz = rhi_boot_f32(MEM32(far_ptr + 8u));
        float fw = rhi_boot_f32(MEM32(far_ptr + 12u));
        float plane0[4], plane1[4];
        if (!(nz >= 0.f)) nz = 0.f;
        if (!(fz >= 0.f)) fz = 0.f;
        plane0[0] = 0.f; plane0[1] = 0.f; plane0[2] = k1; plane0[3] = (k2 / nw) * nz;
        plane1[0] = 0.f; plane1[1] = 0.f; plane1[2] = k2; plane1[3] = fz / fw;
        rhi_boot_set_rs(dev, 0x98u, 3u);
        rhi_boot_set_clip(dev, 0, plane0);
        rhi_boot_set_clip(dev, 1, plane1);
        MEM32(0x01DF1368u) = MEM32(0x01872330u);
    }
    g_ebx = b; g_ebp = p; g_esi = s; g_edi = saved_edi;
    g_esp = sp + 16u; /* thiscall, three arguments */
}

int rhi_boot_mode(void) { return rhi_mode; }

/* FD3D9EventQuery::InitDynamicRHI, vtable 01BA8950+4. Unlike the public
 * occlusion creator this cold callback has no native event-token lifecycle.
 * Native boot does not register its embedded event resource. If another
 * resource requests it, report the request before the RHI+0xC reader. */
extern void sub_01590FE0(void);
void rhi_boot_event_init(void)
{
    if (!rhi_boot_native_on()) { sub_01590FE0(); return; }
    /* The disabled, already-empty branch is only a guest load/store and ret. */
    if (MEM32(0x1DBDD6C) && !MEM32(g_ecx + 0x18)) {
        g_eax = 0;
        g_esp += 4;
        return;
    }
    void_fatal("[rhi-boot] EventQuery.InitDynamicRHI cannot use legacy device: resource=%08X rhi=%08X event=%08X disabled=%u",
        g_ecx, MEM32(g_ecx + 0x14), MEM32(g_ecx + 0x18), MEM32(0x1DBDD6C));
}
