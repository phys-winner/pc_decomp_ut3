/* Opt-in route diagnostics. Declarations/macros are shared without changing a header.
 * Define RHI_TRACE_IMPLEMENTATION only at the end of d3d9_device.c.
 * No guest registers, flags or stack are changed by diagnostics. */
#ifndef UT3_RHI_TRACE_DECL
#define UT3_RHI_TRACE_DECL
#include "rhi_slice.inc"
extern int rhi_trace_enabled;
void rhi_trace_com(const char *method, void_fn entry, uint32_t guest);
void rhi_trace_event(const char *kind, const char *family, const char *name, uint64_t amount);
void rhi_trace_tick(void);
enum { RHI_GOPT_PROMOTE = 0, RHI_GOPT_RGBA = 1, RHI_GOPT_CLEAR = 2, RHI_GOPT_CLEAR_BUFFER = 3 };
void rhi_gopt_note(unsigned kind);
#define RHI_GOPT_NOTE(kind) do { \
    if (__builtin_expect(rhi_trace_enabled, 0)) rhi_gopt_note(kind); \
} while (0)
void rhi_gles_route_count(int direct);
void rhi_gles_route_counters(uint64_t out[2]);
void rhi_trace_init(void);
void rhi_shader_log(void);
void rhi_trace_fallback(const char *reason);
void rhi_trace_finish(void);
void rhi_trace_shader_register(void_com_object *o);
void rhi_route_log(int teardown);
void rhi_route_on_frame(void);
extern int rhi_frame_route_check;
int rhi_route_read_switches(void);
void rhi_route_arm(int mode);
uint64_t rhi_route_device_calls_load(void);
uint64_t rhi_route_resource_calls_load(void);
uint64_t rhi_route_legacy_fallbacks_load(void);
uint64_t rhi_route_d3d_objects(void);
#define RHI_TRACE_EVENT(kind, family, name, amount) do { \
    if (__builtin_expect(rhi_trace_enabled, 0)) rhi_trace_event(kind, family, name, amount); \
} while (0)
#ifdef RHI_TRACE_COM
/* Match com.h's ABI exactly, including evaluating the result before updating ESP. */
#undef COM_METHOD
#define COM_METHOD(prefix, name, nargs) \
    static uint32_t prefix##_##name##_impl(void); \
    static void prefix##_##name(void) { \
        if (__builtin_expect(rhi_trace_enabled, 0)) rhi_trace_com(#name, prefix##_##name, THIS_); \
        uint32_t _r = prefix##_##name##_impl(); g_eax = _r; g_esp += 4u + 4u * (nargs); \
    } \
    static uint32_t prefix##_##name##_impl(void)
#undef COM_TODO
#define COM_TODO(prefix, name) \
    static void prefix##_##name(void) { \
        if (__builtin_expect(rhi_trace_enabled, 0)) rhi_trace_com(#name, prefix##_##name, THIS_); \
        void_log("[com] %s::%s is not implemented (caller %08X)", #prefix, #name, g_cur_func); \
        void_lift_trap(g_cur_func, "unimplemented COM method"); }
/* Count internal COM ownership traffic as well as guest Release calls. These
 * events mean ref operations; only destroy events mean the last reference. */
static inline uint32_t rhi_trace_wrap(void_com_object *o, void_com_class *c, uint32_t extra)
{
    uint32_t result = void_com_wrap(o, c, extra);
    if (__builtin_expect(rhi_trace_enabled, 0)) rhi_trace_event("resource", c->name, "create", 0);
    return result;
}
static inline uint32_t rhi_trace_release(void_com_object *o)
{
    if (__builtin_expect(rhi_trace_enabled, 0)) {
        rhi_trace_event("resource", o ? o->cls->name : "null", "release-ref", 0);
        if (o && o->refs == 1 && !o->destroy) rhi_trace_event("resource", o->cls->name, "destroy", 0);
    }
    return void_com_release(o);
}
#define void_com_wrap(o, c, extra) rhi_trace_wrap(o, c, extra)
#define void_com_release(o) rhi_trace_release(o)
#endif
#endif

#ifdef RHI_TRACE_IMPLEMENTATION
#include "rhi_context.h"
#include <pthread.h>
#include <stdlib.h>
/* All mutable accounting is protected, including logging snapshots. Trace is
 * immutable after startup. TLS route is touched only by installed trace wrappers. */
int rhi_trace_enabled;
static __thread int rhi_trace_slot = -1;
static __thread uint32_t rhi_trace_caller;
static __thread int rhi_trace_com_slot = -1;
#define RHI_TRACE_CAP 32768u
#define RHI_TRACE_TOP 24u
typedef struct {
    const char *kind, *family, *name;
    unsigned long long thread;
    uint32_t caller;
    int slot, com_slot;
    uint64_t count, amount, last_count, last_amount;
} rhi_trace_row;
static rhi_trace_row *rhi_trace_rows;
static unsigned rhi_trace_used;
static uint64_t rhi_trace_dropped, rhi_trace_last_ns, rhi_trace_frames;
static pthread_mutex_t rhi_trace_lock = PTHREAD_MUTEX_INITIALIZER;
static void_fn rhi_trace_original[150];
static unsigned rhi_trace_hash(const char *s, unsigned h)
{
    while (*s) h = (h ^ (unsigned char)*s++) * 16777619u;
    return h;
}
void rhi_trace_event(const char *kind, const char *family, const char *name, uint64_t amount)
{
    if (!strcmp(kind, "resource") && !strcmp(name, "create")) rhi_boot_resource(family);
    unsigned long long thread = (unsigned long long)(uintptr_t)pthread_self();
    uint32_t caller = rhi_trace_caller;
    unsigned h = rhi_trace_hash(name, rhi_trace_hash(family, rhi_trace_hash(kind, 2166136261u)));
    h ^= (unsigned)thread ^ (unsigned)(thread >> 32) ^ caller ^ (unsigned)rhi_trace_slot ^ (unsigned)rhi_trace_com_slot;
    pthread_mutex_lock(&rhi_trace_lock);
    for (unsigned n = 0; n < RHI_TRACE_CAP; ++n) {
        rhi_trace_row *r = &rhi_trace_rows[(h + n) & (RHI_TRACE_CAP - 1)];
        if (!r->kind) {
            *r = (rhi_trace_row){kind, family, name, thread, caller, rhi_trace_slot, rhi_trace_com_slot, 0, 0, 0, 0};
            ++rhi_trace_used;
        }
        if (r->thread == thread && r->slot == rhi_trace_slot && r->caller == caller && r->com_slot == rhi_trace_com_slot &&
            !strcmp(r->kind, kind) && !strcmp(r->family, family) && !strcmp(r->name, name)) {
            ++r->count;
            r->amount += amount;
            pthread_mutex_unlock(&rhi_trace_lock);
            return;
        }
    }
    ++rhi_trace_dropped;
    pthread_mutex_unlock(&rhi_trace_lock);
}
static uint32_t rhi_trace_guest_caller(void)
{
    uint32_t pc = MEM32(g_esp);
    /* Lifted C calls push a marker, not a real x86 return PC. g_cur_func is
     * maintained only in diagnostic builds; zero explicitly means unknown. */
    return pc == RECOMP_RETADDR ? g_cur_func : pc;
}
void rhi_trace_com(const char *method, void_fn entry, uint32_t guest)
{
    const void_com_object *o = void_com_host(guest);
    /* The actual object's class distinguishes shared buffer/texture implementations. */
    unsigned slot = 0;
    if (o) for (; slot < (unsigned)o->cls->count; ++slot) if (o->cls->methods[slot] == entry) break;
    int saved_slot = rhi_trace_com_slot;
    rhi_trace_com_slot = (int)slot;
    uint32_t saved = rhi_trace_caller;
    if (rhi_trace_slot < 0) rhi_trace_caller = rhi_trace_guest_caller();
    rhi_trace_event("com", o ? o->cls->name : "unknown", method, 0);
    if (!strncmp(method, "Lock", 4) || !strncmp(method, "Unlock", 6))
        rhi_trace_event("resource", o ? o->cls->name : "unknown", method, 0);
    rhi_trace_caller = saved;
    rhi_trace_com_slot = saved_slot;
}
/* Shaders are allocated in another translation unit. Observe their existing
 * COM/destroy callbacks here so this slice needs no shader source/header edit. */
static void (*rhi_trace_shader_destroy_original[2])(void_com_object *);
static void_fn rhi_trace_shader_release_original[2];
static int rhi_trace_shader_index(const void_com_object *o)
{
    return !strcmp(o->cls->name, "IDirect3DPixelShader9");
}
static void rhi_trace_shader_destroy(void_com_object *o)
{
    rhi_trace_event("resource", o->cls->name, "destroy", 0);
    rhi_trace_shader_destroy_original[rhi_trace_shader_index(o)](o);
}
static void rhi_trace_shader_release(void)
{
    void_com_object *o = void_com_host(ARG(0));
    int index = rhi_trace_shader_index(o);
    rhi_trace_com("Release", o->cls->methods[2], ARG(0));
    rhi_trace_event("resource", o->cls->name, "release-ref", 0);
    rhi_trace_shader_release_original[index]();
}
void rhi_trace_shader_register(void_com_object *o)
{
    int index = rhi_trace_shader_index(o);
    rhi_trace_event("resource", o->cls->name, "create", 0);
    if (!rhi_trace_shader_destroy_original[index]) {
        rhi_trace_shader_destroy_original[index] = o->destroy;
        uint32_t va = MEM32(o->cls->vtable + 8);
        rhi_trace_shader_release_original[index] = void_dispatch_find(va);
        void_dispatch_add(va, rhi_trace_shader_release);
    }
    o->destroy = rhi_trace_shader_destroy;
}
void rhi_trace_fallback(const char *reason) { rhi_trace_event("fallback", "native", reason, 0); }
static int rhi_trace_sort(const void *a, const void *b)
{
    const rhi_trace_row *x = a, *y = b;
    uint64_t xc = x->count - x->last_count, yc = y->count - y->last_count;
    return xc < yc ? 1 : xc > yc ? -1 : strcmp(x->name, y->name);
}
static _Atomic uint64_t rhi_gles_routes[2];
static _Atomic uint64_t rhi_up_counts[RHI_UP_COUNTERS];
void rhi_up_event(unsigned event, uint64_t amount)
{
    atomic_fetch_add_explicit(&rhi_up_counts[event], amount, memory_order_relaxed);
}
void rhi_gles_route_count(int direct)
{
    atomic_fetch_add_explicit(&rhi_gles_routes[!!direct], 1, memory_order_relaxed);
}
void rhi_gles_route_counters(uint64_t out[2])
{
    for (unsigned i = 0; i < 2; ++i) out[i] = atomic_load_explicit(&rhi_gles_routes[i], memory_order_relaxed);
}
static _Atomic uint64_t rhi_target_counts[RHI_TARGET_COUNTERS];
void rhi_target_count(unsigned counter)
{
    if (counter < RHI_TARGET_COUNTERS &&
        (__builtin_expect(rhi_trace_enabled, 0) || counter == RHI_TARGET_COMPARE || counter == RHI_TARGET_MISMATCH))
        atomic_fetch_add_explicit(&rhi_target_counts[counter], 1, memory_order_relaxed);
}
void rhi_target_counters(uint64_t out[RHI_TARGET_COUNTERS])
{
    for (unsigned i = 0; i < RHI_TARGET_COUNTERS; ++i)
        out[i] = atomic_load_explicit(&rhi_target_counts[i], memory_order_relaxed);
}
static _Atomic uint64_t rhi_gopt_counts[4];
static uint64_t rhi_gopt_last[4];
void rhi_gopt_note(unsigned kind)
{
    if (kind < 4) atomic_fetch_add_explicit(&rhi_gopt_counts[kind], 1, memory_order_relaxed);
}
static void rhi_gopt_trace(void)
{
    uint64_t now[4];
    if (!rhi_trace_enabled) return;
    for (unsigned i = 0; i < 4; ++i) {
        now[i] = atomic_load_explicit(&rhi_gopt_counts[i], memory_order_relaxed);
        uint64_t delta = now[i] - rhi_gopt_last[i];
        rhi_gopt_last[i] = now[i];
        now[i] = delta;
    }
    void_log("[rhi-gopt] promote=%llu rgba8=%llu glClear=%llu glClearBuffer=%llu (10s)",
        (unsigned long long)now[0], (unsigned long long)now[1],
        (unsigned long long)now[2], (unsigned long long)now[3]);
}
static _Atomic uint64_t rhi_postfx_counts[RHI_POSTFX_COUNTERS];
void rhi_postfx_event(unsigned event, uint64_t count)
{
    if (event < RHI_POSTFX_COUNTERS && (rhi_trace_enabled || event >= RHI_POSTFX_COMPARE))
        atomic_fetch_add_explicit(&rhi_postfx_counts[event], count, memory_order_relaxed);
}
void rhi_postfx_counters(uint64_t out[RHI_POSTFX_COUNTERS])
{
    for (unsigned i=0;i<RHI_POSTFX_COUNTERS;++i)
        out[i]=atomic_load_explicit(&rhi_postfx_counts[i],memory_order_relaxed);
}
static void rhi_trace_dump(int shutdown)
{
    if (!rhi_trace_enabled) return;
    uint64_t targets[RHI_TARGET_COUNTERS];
    rhi_target_counters(targets);
    void_log("[rhi-target] switches=%llu clear-color=%llu clear-depth=%llu clear-stencil=%llu clear-rect=%llu pass-breaks-avoided=%llu LOAD_OP_CLEAR-folds=%llu FBO-binds=%llu FBO-skipped=%llu compares=%llu mismatches=%llu (cumulative)",
        (unsigned long long)targets[0], (unsigned long long)targets[1], (unsigned long long)targets[2],
        (unsigned long long)targets[3], (unsigned long long)targets[4], (unsigned long long)targets[5],
        (unsigned long long)targets[6], (unsigned long long)targets[7], (unsigned long long)targets[8],
        (unsigned long long)targets[9], (unsigned long long)targets[10]);
    rhi_gopt_trace();
    uint64_t up[RHI_UP_COUNTERS];
    for (unsigned i = 0; i < RHI_UP_COUNTERS; ++i)
        up[i] = atomic_load_explicit(&rhi_up_counts[i], memory_order_relaxed);
    void_log("[rhi-up] calls=%llu bytes=%llu copies=%llu stalls=%llu compat-branch=%llu compares=%llu mismatches=%llu (native RHI calls; bytes/copies/stalls=direct uploads; stalls=queue waits)",
        (unsigned long long)up[0], (unsigned long long)up[1], (unsigned long long)up[2],
        (unsigned long long)up[3], (unsigned long long)up[4], (unsigned long long)up[5], (unsigned long long)up[6]);
    uint64_t routes[2];
    rhi_gles_route_counters(routes);
    void_log("[rhi-route] gles-direct=%llu gles-adapter=%llu (cumulative; adapter includes legacy/UP)",
        (unsigned long long)routes[1], (unsigned long long)routes[0]);
    RhiDrawCounters draws;
    rhi_draw_counters(&draws);
    d3d_rt_stats_t queue;
    d3d_rt_stats(&queue);
    void_log("[rhi-queue] records=%llu bytes=%llu retire-waits=%llu compares=%llu mismatches=%llu (cumulative; waits include legacy ring/buffer retirement)",
        (unsigned long long)draws.records, (unsigned long long)draws.bytes,
        (unsigned long long)queue.ring_waits, (unsigned long long)draws.compares,
        (unsigned long long)draws.mismatches);
    uint64_t states[RHI_STATE_COUNTERS];
    rhi_state_counters(states);
    void_log("[rhi-state] applies=%llu redundant-skipped=%llu COM-fallbacks=%llu registry-lookups=%llu (block/BSS/stream/index binds; cumulative)",
        (unsigned long long)states[0], (unsigned long long)states[1],
        (unsigned long long)states[2], (unsigned long long)states[3]);
    uint64_t queries[RHI_QUERY_COUNTERS];
    rhi_query_counters(queries);
    void_log("[rhi-query] native-create=%llu native-ref=%llu native-issue=%llu ready=%llu pending=%llu wait=%llu fallback=%llu compare=%llu mismatch=%llu (cumulative)",
        (unsigned long long)queries[0], (unsigned long long)queries[1],
        (unsigned long long)queries[2], (unsigned long long)queries[3],
        (unsigned long long)queries[4], (unsigned long long)queries[5],
        (unsigned long long)queries[6], (unsigned long long)queries[7], (unsigned long long)queries[8]);
    RhiConstantCounters constants;
    rhi_constants_counters(&constants);
    void_log("[rhi-constants] set-calls=%llu bytes-set=%llu bytes-changed=%llu bytes-uploaded=%llu uploads-skipped=%llu (cumulative)",
        (unsigned long long)constants.set_calls, (unsigned long long)constants.bytes_set,
        (unsigned long long)constants.bytes_changed, (unsigned long long)constants.bytes_uploaded,
        (unsigned long long)constants.uploads_skipped);
    rhi_buffer_trace();
    rhi_texture_trace();
    rhi_copy_trace();
    rhi_present_trace();
    RhiBootCounters boot; rhi_boot_counters(&boot);
    void_log("[rhi-boot] device-creations=%llu adapter-creations=%llu COM-objects-at-boot=%llu native-only-contexts=0 backend-ready=%llu resets=%llu teardowns=%llu compares=%llu mismatches=%llu expected-legacy-differences=%llu cutover=blocked (cumulative allocations; backend-ready counts successful bootstrap calls)",
        (unsigned long long)boot.devices, (unsigned long long)boot.adapters,
        (unsigned long long)boot.com_boot, (unsigned long long)boot.backend_ready,
        (unsigned long long)boot.resets, (unsigned long long)boot.teardowns,
        (unsigned long long)boot.compares, (unsigned long long)boot.mismatches,
        (unsigned long long)boot.expected_legacy);
    uint64_t fx[RHI_POSTFX_COUNTERS]; rhi_postfx_counters(fx);
    void_log("[postfx] scene=%llu passes=%llu compares=%llu mismatches=%llu expected-legacy-differences=%llu (cumulative)",
        (unsigned long long)fx[0], (unsigned long long)fx[1], (unsigned long long)fx[2],
        (unsigned long long)fx[3], (unsigned long long)fx[4]);
    void_log("[rhi-pass] postfx-scenes=%llu postfx-passes=%llu (cumulative)",
        (unsigned long long)fx[0], (unsigned long long)fx[1]);
    uint64_t ui[RHI_UI_COUNTERS];
    rhi_ui_counters(ui);
    void_log("[rhi-ui] direct-migrated=%llu producer-fallbacks=%llu skipped=%llu eligible-upload-ticks=%llu YUV-uploads=%llu compares=%llu mismatches=%llu expected-legacy-differences=%llu (cumulative)",
        (unsigned long long)ui[0], (unsigned long long)ui[1], (unsigned long long)ui[2],
        (unsigned long long)ui[3], (unsigned long long)ui[4], (unsigned long long)ui[5],
        (unsigned long long)ui[6], (unsigned long long)ui[7]);
    RhiRefCounters refs;
    rhi_refs_counters(&refs);
    rhi_shader_log();
    void_log("[rhi-refs] live=%llu pending=%llu stale=%llu wrong-kind=%llu",
        (unsigned long long)refs.live, (unsigned long long)refs.pending,
        (unsigned long long)refs.stale, (unsigned long long)refs.wrong_kind);
    static const char *const kinds[] = {"rhi", "com", "fallback", "resource", "resource-request", "queue"};
    pthread_mutex_lock(&rhi_trace_lock);
    rhi_trace_row *copy = malloc((size_t)rhi_trace_used * sizeof *copy);
    if (!copy) { pthread_mutex_unlock(&rhi_trace_lock); return; }
    unsigned used = 0;
    for (unsigned i = 0; i < RHI_TRACE_CAP; ++i) if (rhi_trace_rows[i].kind) {
        copy[used++] = rhi_trace_rows[i];
        if (shutdown) copy[used-1].last_count = copy[used-1].last_amount = 0;
        rhi_trace_rows[i].last_count = rhi_trace_rows[i].count;
        rhi_trace_rows[i].last_amount = rhi_trace_rows[i].amount;
    }
    uint64_t dropped = rhi_trace_dropped;
    pthread_mutex_unlock(&rhi_trace_lock);
    qsort(copy, used, sizeof *copy, rhi_trace_sort);
    void_log("[rhi-trace] %s frames=%llu rows=%u dropped=%llu top=%u",
        shutdown ? "shutdown-cumulative" : "window", (unsigned long long)rhi_trace_frames,
        used, (unsigned long long)dropped, RHI_TRACE_TOP);
    for (unsigned k = 0; k < sizeof kinds / sizeof kinds[0]; ++k) {
        uint64_t total = 0, amount = 0; unsigned shown = 0, active = 0;
        for (unsigned i = 0; i < used; ++i) {
            rhi_trace_row *r = &copy[i];
            uint64_t count = r->count - r->last_count;
            if (strcmp(r->kind, kinds[k]) || !count) continue;
            total += count; amount += r->amount - r->last_amount; ++active;
            if (shown++ < RHI_TRACE_TOP)
                void_log("[rhi-trace] %s %s.%s n=%llu amount=%llu tid=%llx rhi=%03X caller=%08X com=%d",
                    r->kind, r->family, r->name, (unsigned long long)count,
                    (unsigned long long)(r->amount-r->last_amount), r->thread,
                    r->slot < 0 ? 0xFFFFu : (unsigned)r->slot * 4u, r->caller, r->com_slot);
        }
        void_log("[rhi-trace] total %s n=%llu amount=%llu active=%u omitted=%u", kinds[k],
            (unsigned long long)total, (unsigned long long)amount, active, active > RHI_TRACE_TOP ? active-RHI_TRACE_TOP : 0);
    }
    for (unsigned i = 0; i < used; ++i) {
        const rhi_trace_row *r = &copy[i];
        if (strcmp(r->kind, "resource") || strcmp(r->name, "create")) continue;
        unsigned j;
        for (j = 0; j < i; ++j)
            if (!strcmp(copy[j].kind, "resource") && !strcmp(copy[j].name, "create") && !strcmp(copy[j].family, r->family)) break;
        if (j != i) continue;
        uint64_t created = 0, destroyed = 0;
        for (j = 0; j < used; ++j) if (!strcmp(copy[j].kind, "resource") && !strcmp(copy[j].family, r->family)) {
            if (!strcmp(copy[j].name, "create")) created += copy[j].count;
            if (!strcmp(copy[j].name, "destroy")) destroyed += copy[j].count;
        }
        void_log("[rhi-trace] live %s created=%llu destroyed=%llu live=%lld", r->family,
            (unsigned long long)created, (unsigned long long)destroyed, (long long)created-(long long)destroyed);
    }
    free(copy);
}
extern int rhi_route_trap __attribute__((weak));
int rhi_frame_route_check;
static uint64_t rhi_route_last_ns;
void rhi_route_on_frame(void)
{
    /* Trap-only sessions never enter rhi_trace_tick. Same 10s gate, no trace dump. */
    if (!rhi_route_trap || rhi_trace_enabled) return;
    uint64_t now = void_monotonic_ns();
    if (now - rhi_route_last_ns < 10000000000ull) return;
    rhi_route_log(0);
    rhi_route_last_ns = now;
}
static void rhi_frame_route_publish(void)
{
    rhi_frame_route_check = rhi_trace_enabled || rhi_route_trap;
}
void rhi_route_log(int teardown)
{
    static int logged_shutdown;
    RhiDrawCounters draws;
    uint64_t routes[2];
    if (!rhi_route_trap) return;
    if (teardown) {
        if (logged_shutdown) return;
        logged_shutdown = 1;
    }
    rhi_draw_counters(&draws);
    rhi_gles_route_counters(routes);
    void_log("[rhi-route] device_calls=%llu resource_calls=%llu d3d_objects=%llu legacy_fallbacks=%llu native_draws=%llu",
        (unsigned long long)rhi_route_device_calls_load(),
        (unsigned long long)rhi_route_resource_calls_load(),
        (unsigned long long)rhi_route_d3d_objects(),
        (unsigned long long)rhi_route_legacy_fallbacks_load(),
        (unsigned long long)(rhi_slice_active() ? rhi_slice_gpu_draws() : draws.records + routes[1]));
}
void rhi_trace_finish(void) { rhi_route_log(1); rhi_trace_dump(1); void_log_flush(); }
static void rhi_trace_shutdown(void) { rhi_trace_finish(); }
static void_fn rhi_trace_exit_original, rhi_trace_terminate_original;
static void rhi_trace_exit(void) { rhi_trace_finish(); rhi_trace_exit_original(); }
static void rhi_trace_terminate(void)
{
    if (ARG(0) == UINT32_MAX) rhi_trace_finish();
    rhi_trace_terminate_original();
}

void rhi_trace_tick(void)
{
    ++rhi_trace_frames;
    uint64_t now = void_monotonic_ns();
    if (now - rhi_trace_last_ns >= 10000000000ull) {
        rhi_route_log(0);
        rhi_trace_dump(0);
        rhi_trace_last_ns = now;
    }
}
static void rhi_trace_rhi_request(const char *name)
{
    const char *op = NULL;
    if (!strncmp(name, "Create", 6)) op = "create-request";
    else if (!strncmp(name, "Lock", 4)) op = "lock-request";
    else if (!strncmp(name, "Unlock", 6)) op = "unlock-request";
    else if (!strncmp(name, "RemoveResourceRef.", 18)) op = "release-request";
    if (op) rhi_trace_event("resource-request", name, op, 0);
}
#define RHI_TRACE_SLOT(i, va, name) \
    static void rhi_trace_entry_##i(void) { \
        int saved = rhi_trace_slot; uint32_t caller = rhi_trace_caller; \
        rhi_trace_slot = i; rhi_trace_caller = rhi_trace_guest_caller(); \
        rhi_trace_event("rhi", "FD3D9DynamicRHI", name, 0); \
        rhi_trace_rhi_request(name); \
        rhi_trace_original[i](); \
        rhi_trace_slot = saved; rhi_trace_caller = caller; \
    }
#define RHI_TRACE_INVENTORY(X) \
    X(0, 0x0158DCE0u, "Deleting destructor") \
    X(1, 0x01591440u, "CreateSamplerState") \
    X(2, 0x015915C0u, "CreateRasterizerState") \
    X(3, 0x015916E0u, "CreateDepthState") \
    X(4, 0x015917D0u, "CreateStencilState") \
    X(5, 0x01591930u, "CreateBlendState") \
    X(6, 0x01592600u, "CreateVertexDeclaration") \
    X(7, 0x015929C0u, "CreatePixelShader") \
    X(8, 0x015928F0u, "CreateVertexShader") \
    X(9, 0x01592A90u, "CreateBoundShaderState") \
    X(10, 0x01592D30u, "CreateIndexBuffer") \
    X(11, 0x01592BE0u, "LockIndexBuffer") \
    X(12, 0x01592C70u, "UnlockIndexBuffer") \
    X(13, 0x01593090u, "CreateVertexBuffer") \
    X(14, 0x01592F30u, "LockVertexBuffer") \
    X(15, 0x01592FD0u, "UnlockVertexBuffer") \
    X(16, 0x015932C0u, "GetTextureMemoryStats") \
    X(17, 0x015938E0u, "CreateTexture2D") \
    X(18, 0x015933F0u, "LockTexture2D") \
    X(19, 0x01593460u, "UnlockTexture2D") \
    X(20, 0x015932D0u, "GetMipTailIdx") \
    X(21, 0x01593A60u, "CopyTexture2D") \
    X(22, 0x01593DF0u, "CopyMipToMipAsync") \
    X(23, 0x01593F10u, "CreateSharedMemory") \
    X(24, 0x01593F30u, "CreateSharedTexture2D") \
    X(25, 0x01594070u, "CreateTextureCube") \
    X(26, 0x015934A0u, "LockTextureCubeFace") \
    X(27, 0x01593500u, "UnlockTextureCubeFace") \
    X(28, 0x01594550u, "CreateTargetableSurface") \
    X(29, 0x01594A10u, "CreateTargetableCubeSurface") \
    X(30, 0x015954C0u, "CopyToResolveTarget") \
    X(31, 0x01594270u, "CopyFromResolveTarget") \
    X(32, 0x01595480u, "CopyFromResolveTargetFast") \
    X(33, 0x01594D40u, "ReadSurfaceData") \
    X(34, 0x01590ED0u, "CreateOcclusionQuery") \
    X(35, 0x01590C10u, "ResetOcclusionQuery") \
    X(36, 0x01590FA0u, "GetOcclusionQueryResult") \
    X(37, 0x015962D0u, "BeginDrawingViewport") \
    X(38, 0x01596460u, "EndDrawingViewport") \
    X(39, 0x01595FD0u, "GetViewportBackBuffer") \
    X(40, 0x015967C0u, "GetGPUFrameCycles") \
    X(41, 0x015972D0u, "GetAvailableTextureMemory") \
    X(42, 0x015961E0u, "CreateViewport") \
    X(43, 0x01595D20u, "ResizeViewport") \
    X(44, 0x01595D80u, "Tick") \
    X(45, 0x01596890u, "SetStreamSource") \
    X(46, 0x01596900u, "SetRasterizerState") \
    X(47, 0x015912C0u, "SetRasterizerStateImmediate") \
    X(48, 0x01596990u, "SetViewport") \
    X(49, 0x01596A00u, "SetScissorRect") \
    X(50, 0x01596A70u, "SetDepthBoundsTest") \
    X(51, 0x01597E70u, "SetBoundShaderState") \
    X(52, 0x01596C80u, "SetSamplerState") \
    X(53, 0x01596D70u, "SetVertexShaderParameter") \
    X(54, 0x01596DA0u, "SetPixelShaderParameter") \
    X(55, 0x015966A0u, "SetRenderTargetBias") \
    X(56, 0x01596DD0u, "SetViewParameters") \
    X(57, 0x01596690u, "SetViewPixelParameters") \
    X(58, 0x015966B0u, "SetShaderRegisterAllocation") \
    X(59, 0x015966C0u, "ReduceTextureCachePenalty") \
    X(60, 0x01596E40u, "SetDepthState") \
    X(61, 0x01596EA0u, "SetStencilState") \
    X(62, 0x01596FD0u, "SetBlendState") \
    X(63, 0x015970E0u, "SetRenderTarget") \
    X(64, 0x01597200u, "SetColorWriteEnable") \
    X(65, 0x01597230u, "SetColorWriteMask") \
    X(66, 0x015966D0u, "BeginHiStencilRecord") \
    X(67, 0x015966E0u, "BeginHiStencilPlayback") \
    X(68, 0x015966F0u, "EndHiStencil") \
    X(69, 0x01596700u, "BeginOcclusionQuery") \
    X(70, 0x01596730u, "EndOcclusionQuery") \
    X(71, 0x01597840u, "DrawPrimitive") \
    X(72, 0x015979B0u, "DrawIndexedPrimitive") \
    X(73, 0x01596760u, "DrawIndexedPrimitive_PreVertexShaderCulling") \
    X(74, 0x01597320u, "BeginDrawPrimitiveUP") \
    X(75, 0x015973B0u, "EndDrawPrimitiveUP") \
    X(76, 0x01597B50u, "DrawPrimitiveUP") \
    X(77, 0x01597440u, "BeginDrawIndexedPrimitiveUP") \
    X(78, 0x01597550u, "EndDrawIndexedPrimitiveUP") \
    X(79, 0x01597CD0u, "DrawIndexedPrimitiveUP") \
    X(80, 0x01597620u, "DrawSpriteParticles") \
    X(81, 0x01597730u, "DrawSubUVParticles") \
    X(82, 0x01597250u, "Clear") \
    X(83, 0x015967B0u, "KickCommandBuffer") \
    X(84, 0x01596790u, "SuspendRendering") \
    X(85, 0x015967A0u, "ResumeRendering") \
    X(86, 0x015967D0u, "MSAAInitPrepass") \
    X(87, 0x015967E0u, "MSAAFixViewport") \
    X(88, 0x015967F0u, "MSAABeginRendering") \
    X(89, 0x01596800u, "MSAAEndRendering") \
    X(90, 0x01596810u, "MSAARestoreDepth") \
    X(91, 0x0158C950u, "GetAvailableResolutions") \
    X(92, 0x0158B6B0u, "GetSupportedResolution") \
    X(93, 0x0158D7D0u, "AddResourceRef.Viewport") \
    X(94, 0x0158D750u, "AddResourceRef.OcclusionQuery") \
    X(95, 0x0158D6D0u, "AddResourceRef.SharedMemoryResource") \
    X(96, 0x0158D650u, "AddResourceRef.SharedTexture2D") \
    X(97, 0x0158D5D0u, "AddResourceRef.TextureCube") \
    X(98, 0x0158D550u, "AddResourceRef.Texture2D") \
    X(99, 0x0158D4D0u, "AddResourceRef.Texture") \
    X(100, 0x0158D450u, "AddResourceRef.Surface") \
    X(101, 0x0158D3D0u, "AddResourceRef.VertexBuffer") \
    X(102, 0x0158D350u, "AddResourceRef.IndexBuffer") \
    X(103, 0x0158D2D0u, "AddResourceRef.BoundShaderState") \
    X(104, 0x0158D250u, "AddResourceRef.PixelShader") \
    X(105, 0x0158D1D0u, "AddResourceRef.VertexShader") \
    X(106, 0x0158D150u, "AddResourceRef.VertexDeclaration") \
    X(107, 0x0158D0D0u, "AddResourceRef.BlendState") \
    X(108, 0x0158D050u, "AddResourceRef.StencilState") \
    X(109, 0x0158CFD0u, "AddResourceRef.DepthState") \
    X(110, 0x0158CF50u, "AddResourceRef.RasterizerState") \
    X(111, 0x0158CED0u, "AddResourceRef.SamplerState") \
    X(112, 0x0158D7F0u, "RemoveResourceRef.Viewport") \
    X(113, 0x0158D770u, "RemoveResourceRef.OcclusionQuery") \
    X(114, 0x0158D6F0u, "RemoveResourceRef.SharedMemoryResource") \
    X(115, 0x0158D670u, "RemoveResourceRef.SharedTexture2D") \
    X(116, 0x0158D5F0u, "RemoveResourceRef.TextureCube") \
    X(117, 0x0158D570u, "RemoveResourceRef.Texture2D") \
    X(118, 0x0158D4F0u, "RemoveResourceRef.Texture") \
    X(119, 0x0158D470u, "RemoveResourceRef.Surface") \
    X(120, 0x0158D3F0u, "RemoveResourceRef.VertexBuffer") \
    X(121, 0x0158D370u, "RemoveResourceRef.IndexBuffer") \
    X(122, 0x0158D2F0u, "RemoveResourceRef.BoundShaderState") \
    X(123, 0x0158D270u, "RemoveResourceRef.PixelShader") \
    X(124, 0x0158D1F0u, "RemoveResourceRef.VertexShader") \
    X(125, 0x0158D170u, "RemoveResourceRef.VertexDeclaration") \
    X(126, 0x0158D0F0u, "RemoveResourceRef.BlendState") \
    X(127, 0x0158D070u, "RemoveResourceRef.StencilState") \
    X(128, 0x0158CFF0u, "RemoveResourceRef.DepthState") \
    X(129, 0x0158CF70u, "RemoveResourceRef.RasterizerState") \
    X(130, 0x0158CEF0u, "RemoveResourceRef.SamplerState") \
    X(131, 0x0158D820u, "GetRefCount.Viewport") \
    X(132, 0x0158D790u, "GetRefCount.OcclusionQuery") \
    X(133, 0x0158D720u, "GetRefCount.SharedMemoryResource") \
    X(134, 0x0158D6A0u, "GetRefCount.SharedTexture2D") \
    X(135, 0x0158D620u, "GetRefCount.TextureCube") \
    X(136, 0x0158D5A0u, "GetRefCount.Texture2D") \
    X(137, 0x0158D520u, "GetRefCount.Texture") \
    X(138, 0x0158D4A0u, "GetRefCount.Surface") \
    X(139, 0x0158D410u, "GetRefCount.VertexBuffer") \
    X(140, 0x0158D390u, "GetRefCount.IndexBuffer") \
    X(141, 0x0158D320u, "GetRefCount.BoundShaderState") \
    X(142, 0x0158D290u, "GetRefCount.PixelShader") \
    X(143, 0x0158D210u, "GetRefCount.VertexShader") \
    X(144, 0x0158D190u, "GetRefCount.VertexDeclaration") \
    X(145, 0x0158D120u, "GetRefCount.BlendState") \
    X(146, 0x0158D0A0u, "GetRefCount.StencilState") \
    X(147, 0x0158D020u, "GetRefCount.DepthState") \
    X(148, 0x0158CFA0u, "GetRefCount.RasterizerState") \
    X(149, 0x0158CF20u, "GetRefCount.SamplerState")
RHI_TRACE_INVENTORY(RHI_TRACE_SLOT)
#undef RHI_TRACE_SLOT
/* These wrappers preserve each lifted target's existing masked ABI: they read
 * only ESP (always published at a call), leave all guest registers/flags alone,
 * and call the saved target with exactly its existing inputs and outputs.
 * Do not add these to host_overrides(): forcing 131 more bodies onto the full
 * protocol would add register traffic even with tracing disabled. The original
 * 19 native overrides retain their existing full-protocol registrations. */
static void rhi_trace_install_entries(void)
{
#define RHI_TRACE_INSTALL(i, va, name) void_dispatch_add(va, rhi_trace_entry_##i);
    RHI_TRACE_INVENTORY(RHI_TRACE_INSTALL)
#undef RHI_TRACE_INSTALL
}
static void rhi_route_arm_exit(void)
{
    if (!rhi_route_trap) return;
    for (uint32_t va = GUEST_THUNK_BASE; ; va += 16) {
        const char *name = void_thunk_name(va);
        if (!name) break;
        if (!strcmp(name, "ExitProcess") && !rhi_trace_exit_original) {
            rhi_trace_exit_original = void_dispatch_find(va);
            void_dispatch_add(va, rhi_trace_exit);
        } else if (!strcmp(name, "TerminateProcess") && !rhi_trace_terminate_original) {
            rhi_trace_terminate_original = void_dispatch_find(va);
            void_dispatch_add(va, rhi_trace_terminate);
        }
    }
    atexit(rhi_trace_shutdown);
}

void rhi_trace_init(void)
{
    char path[1100];
    rhi_route_arm(rhi_route_read_switches());
    snprintf(path, sizeof path, "%s/rhi-trace", void_data_dir());
    FILE *f = fopen(path, "rb");
    int enabled = f && fgetc(f) == '1';
    if (f) fclose(f);
    if (!enabled) { rhi_route_arm_exit(); rhi_frame_route_publish(); return; }
    rhi_trace_rows = calloc(RHI_TRACE_CAP, sizeof *rhi_trace_rows);
    if (!rhi_trace_rows) { void_log("[rhi-trace] allocation failed; disabled"); rhi_route_arm_exit(); rhi_frame_route_publish(); return; }
    rhi_texture_device_trace();
#define RHI_TRACE_SAVE(i, va, name) rhi_trace_original[i] = void_dispatch_find(va);
    RHI_TRACE_INVENTORY(RHI_TRACE_SAVE)
#undef RHI_TRACE_SAVE
    for (unsigned i = 0; i < 150; ++i) if (!rhi_trace_original[i]) void_fatal("RHI trace missing slot %03X", i*4);
    rhi_trace_install_entries();
    /* Imports are bound by void_modules_init before features_init. _exit skips
     * atexit, so retain the original Win32 thunks and wrap shutdown imports. */
    for (uint32_t va = GUEST_THUNK_BASE; ; va += 16) {
        const char *name = void_thunk_name(va);
        if (!name) break;
        if (!strcmp(name, "ExitProcess")) {
            rhi_trace_exit_original = void_dispatch_find(va);
            void_dispatch_add(va, rhi_trace_exit);
        } else if (!strcmp(name, "TerminateProcess")) {
            rhi_trace_terminate_original = void_dispatch_find(va);
            void_dispatch_add(va, rhi_trace_terminate);
        }
    }
    rhi_trace_last_ns = void_monotonic_ns();
    rhi_trace_enabled = 1;
    rhi_frame_route_publish();
    rhi_ui_enable_trace();
    rhi_target_configure(rhi_target_mode());
    atexit(rhi_trace_shutdown);
    void_log("[rhi-trace] enabled slots=150 window=10s tid=pthread route=FFFF:direct amount=queue-bytes-or-wait-ns");
}
#endif
