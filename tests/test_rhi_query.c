/* Real query backend and hooks, mocked ordered queue and GL result publication. */
#define UT3_GLES_ONLY_FIXTURE
#include "rhi_context.h"
#include <assert.h>
#include <errno.h>
#include <GLES3/gl32.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
/* Minimal host ABI declarations; all query policy/ownership code below is production. */
int rhi_boot_native_enabled(void) { return 0; }
typedef void (*void_fn)(void);
typedef struct void_com_class { const char *name; int count; const void_fn *methods; uint32_t vtable; } void_com_class;
typedef struct void_com_object { void_com_class *cls; uint32_t guest; int refs; void (*destroy)(struct void_com_object *); } void_com_object;
typedef struct d3d_device { struct { uint32_t viewport[4]; } st; uint32_t frame; void_com_object com; } d3d_device;
typedef struct { void_com_object com; d3d_device *dev; uint32_t type; GLuint gl; int issued, ended; GLsync fence; } d3d_query;
typedef struct { d3d_query q; uint32_t serial; int game_state; _Atomic uint32_t answer; _Atomic int polling;
    uint32_t rt_serial; _Atomic uint32_t vk_samples; void *vk; } d3d_query_rt;
typedef void (*d3d_rt_fn)(void *);
#define QRY_RT(q) ((d3d_query_rt *)(q))
#define VOID_GUEST_BASE 0x2000000000ull
#define GPTR(a) ((void *)(VOID_GUEST_BASE + (uint32_t)(a)))
#define MEM32(a) (*(uint32_t *)GPTR(a))
#define ARG(a) MEM32(g_esp + 4 + 4 * (a))
#define PUSH32(s, v) ((s) -= 4, MEM32(s) = (v))
#define RECOMP_RETADDR 0xdeadbeefu
#define FK_TEST 1
#define THIS_ ARG(0)
#define D3D_OK 0
#define S_FALSE_D3D 1
#define E_NOINTERFACE_ 0x80004002u
#define FOURCC(a,b,c,d) ((a) | (b) << 8 | (c) << 16 | (d) << 24)
static int d3d_vk_active;
#define COM_METHOD(p,n,args) static uint32_t p##_##n##_impl(void); \
    static void p##_##n(void) { g_eax = p##_##n##_impl(); g_esp += 4 + 4 * (args); } \
    static uint32_t p##_##n##_impl(void)
#define RHI_TRACE_EVENT(...) ((void)0)
static const uint8_t IID_IDirect3DQuery9[16], IID_IUnknown[16];
extern uint32_t g_eax, g_ecx, g_edx, g_esp, g_flag_k, g_flag_a, g_flag_b, g_flag_cf;
extern int rhi_trace_enabled;
void d3d_rt_call(d3d_rt_fn, const void *, uint32_t);
int d3d_rt_threaded(void);
void d3d_rt_flush(void);
void d3d_rt_set_idle(int (*)(int));
void d3d_rt_query_notify(void);
void d3d_rt_query_wait(_Atomic uint32_t *, uint32_t);
int d3d_query_watch(int);
d3d_device *d3d_rt_device(void);
uint32_t void_galloc(uint32_t);
void void_gfree(uint32_t);
void *void_com_host(uint32_t);
uint32_t void_com_wrap(void_com_object *, void_com_class *, uint32_t);
uint32_t void_com_addref(void_com_object *);
uint32_t void_com_release(void_com_object *);
int void_guid_equal(uint32_t, const uint8_t[16]);
uint64_t void_monotonic_ns(void);
void void_blocking_begin(void);
void void_blocking_end(void);
void void_log(const char *, ...);
_Noreturn void void_fatal(const char *, ...);
void d3d_vk_query_flush(void);
void d3d_vk_query_free(d3d_query *);
int d3d_vk_query_issue(d3d_query *, uint32_t);
int d3d_vk_query_ready(d3d_query *, uint32_t *);
void_fn void_resolve(uint32_t);
void void_dispatch_add(uint32_t, void_fn);
const char *void_data_dir(void);
int void_native_mode(int);
static unsigned gpu_ready, gpu_visible, gl_flushes, gl_begins, gl_ends;
static unsigned vk_flushes, vk_frees;
static int vk_needs_submit;
void d3d_vk_query_flush(void) { ++vk_flushes; }
void d3d_vk_query_free(d3d_query *q) { (void)q; ++vk_frees; }
int d3d_vk_query_issue(d3d_query *q, uint32_t flags) { (void)q; return flags == 1; }
int d3d_vk_query_ready(d3d_query *q, uint32_t *samples)
{ (void)q; if (!gpu_ready) return 0; *samples = gpu_visible ? 6328 : 0; return 1; }
int d3d_vk_query_needs_submit(d3d_query *q) { (void)q; return vk_needs_submit; }
static void query_value(GLuint id, GLenum name, GLuint *out)
{ assert(id); *out = name == GL_QUERY_RESULT_AVAILABLE ? gpu_ready : gpu_visible; }
static void query_names_mock(GLsizei count, GLuint *out)
{ static GLuint next = 1; while (count--) *out++ = next++; }
static const GLubyte *query_renderer(GLenum name)
{ assert(name == GL_RENDERER); return (const GLubyte *)"Mali-G76"; }
static void query_begin(GLenum name, GLuint id)
{ assert(name == GL_ANY_SAMPLES_PASSED_CONSERVATIVE && id); ++gl_begins; }
static void query_end(GLenum name)
{ assert(name == GL_ANY_SAMPLES_PASSED_CONSERVATIVE); ++gl_ends; }
static void query_flush_mock(void) { ++gl_flushes; }
#define glGetQueryObjectuiv query_value
#define glGenQueries query_names_mock
#define glGetString query_renderer
#define glBeginQuery query_begin
#define glEndQuery query_end
#define glFlush query_flush_mock
int rhi_token_active(void) { return 0; }
void *rhi_token_lookup(uint32_t guest) { (void)guest; return NULL; }
int rhi_token_owns(const void_com_object *object) { (void)object; return 0; }
uint32_t rhi_token_publish(void_com_object *object, void_com_class *cls)
{ (void)object; (void)cls; abort(); return 0; }
uint32_t rhi_token_release(void_com_object *object) { (void)object; abort(); return 0; }
static inline void *rhi_guest_object(uint32_t guest)
{
    void *found = rhi_token_lookup(guest);
    return found ? found : void_com_host(guest);
}
static uint32_t rhi_publish(void_com_object *object, void_com_class *cls)
{ return rhi_token_active() ? rhi_token_publish(object, cls) : void_com_wrap(object, cls, 0); }
static uint32_t rhi_release_object(void_com_object *object)
{ return rhi_token_owns(object) ? rhi_token_release(object) : void_com_release(object); }
/* PRODUCTION_QUERY */
/* PRODUCTION_WAIT */
static int rhi_mode = 1;
static d3d_device device;
static d3d_device *rhi_device(uint32_t rhi) { assert(rhi == 0x300); return &device; }
static void rhi_return(uint32_t sp, uint32_t bytes, uint32_t value)
{ g_eax = value; g_esp = sp + bytes + 4; }
/* PRODUCTION_HOOKS */

uint32_t g_eax, g_ecx, g_edx, g_esp, g_flag_k, g_flag_a, g_flag_b, g_flag_cf;
int rhi_trace_enabled = 1;
static int threaded = 1, allocated;
static uint32_t query_guest_next = 0x800, query_guest_free[64];
static unsigned query_guest_free_count;
static unsigned char query_guest_live[64];
static unsigned queued, com_calls, original_calls;
static uint64_t now, clock_step = 100000000;
static d3d_query_rt legacy;
static d3d_query *wrapped_query;
static unsigned device_destroyed;
static int complete_after_pending, wait_for_completion;
typedef struct { d3d_rt_fn fn; uint32_t size; _Alignas(16) unsigned char args[64]; } record;
static record queue[100];
static int (*idle_poll)(int);
static void drain(void)
{
    unsigned n = queued; queued = 0;
    for (unsigned i = 0; i < n; ++i) queue[i].fn(queue[i].args);
}
void d3d_rt_call(d3d_rt_fn fn, const void *args, uint32_t size)
{
    assert(size <= sizeof queue[0].args);
    if (!threaded) { fn((void *)args); return; }
    assert(queued < 100); queue[queued].fn = fn; queue[queued].size = size;
    memcpy(queue[queued++].args, args, size);
}
int d3d_rt_threaded(void) { return threaded; }
void d3d_rt_flush(void) {}
void d3d_rt_set_idle(int (*poll)(int)) { idle_poll = poll; }
void d3d_rt_query_notify(void) {}
void d3d_rt_query_wait(_Atomic uint32_t *answer, uint32_t serial)
{ assert(answer && serial); }
d3d_device *d3d_rt_device(void) { return &device; }
uint32_t void_galloc(uint32_t size)
{
    assert(size == 8);
    uint32_t guest = query_guest_free_count ? query_guest_free[--query_guest_free_count] : query_guest_next;
    if (guest == query_guest_next) query_guest_next += 8;
    assert(guest >= 0x800 && guest < 0xA00);
    unsigned slot = (guest - 0x800) / 8;
    assert(!query_guest_live[slot]); query_guest_live[slot] = 1; ++allocated;
    return guest;
}
void void_gfree(uint32_t guest)
{
    assert(guest >= 0x800 && guest < 0xA00 && allocated && query_guest_free_count < 64);
    unsigned slot = (guest - 0x800) / 8;
    assert(query_guest_live[slot]); query_guest_live[slot] = 0; --allocated;
    query_guest_free[query_guest_free_count++] = guest;
}
uint64_t void_monotonic_ns(void) { now += clock_step; return now; }
void void_blocking_begin(void) {}
void void_blocking_end(void) {}
void void_log(const char *format, ...) { (void)format; }
_Noreturn void void_fatal(const char *format, ...) { fprintf(stderr, "%s\n", format); abort(); }
void rhi_trace_com(const char *method, void_fn entry, uint32_t guest)
{ (void)method; (void)entry; (void)guest; }
void rhi_trace_event(const char *kind, const char *family, const char *name, uint64_t bytes)
{ (void)kind; (void)family; (void)name; (void)bytes; }
void *void_com_host(uint32_t guest) { ++com_calls; assert(guest == 0x500); return &legacy; }
uint32_t void_com_addref(void_com_object *o) { return (uint32_t)++o->refs; }
uint32_t void_com_release(void_com_object *o)
{
    assert(o->refs > 0);
    if (--o->refs) return (uint32_t)o->refs;
    if (o == &device.com) {
        /* Model device teardown's synchronous renderer drain. Every query
         * cleanup must precede it, and backend shutdown follows the drain. */
        drain(); assert(!query_live); ++device_destroyed; d3d_vk_active = 0;
    } else if (o->destroy) o->destroy(o);
    return 0;
}
uint32_t void_com_wrap(void_com_object *o, void_com_class *cls, uint32_t guest)
{ (void)guest; wrapped_query = (d3d_query *)o; o->cls = cls; o->guest = 0x900; o->refs = 1; return o->guest; }
int void_guid_equal(uint32_t guest, const uint8_t bytes[16]) { (void)guest; (void)bytes; return 0; }
void_fn void_resolve(uint32_t entry) { (void)entry; abort(); }
void __real_sub_01590CF0(void) { abort(); }
static void original_ref(int delta)
{
    ++original_calls;
    g_eax = delta > 0 ? ++legacy.q.com.refs : delta < 0 ? --legacy.q.com.refs : legacy.q.com.refs;
    g_esp += 8;
}
void sub_0158D750(void) { original_ref(1); }
void sub_0158D770(void) { original_ref(-1); }
void sub_0158D790(void) { original_ref(0); }
void sub_01596700(void) { ++original_calls; g_eax = api_query_issue(&legacy.q, 2); g_esp += 8; }
void sub_01596730(void) { ++original_calls; g_eax = api_query_issue(&legacy.q, 1); g_esp += 8; }
void sub_01590C10(void) { ++original_calls; g_esp += 8; }
void sub_01590ED0(void) { ++original_calls; MEM32(ARG(0)) = 0x504; g_eax = ARG(0); g_esp += 8; }
void sub_01590FA0(void)
{
    ++original_calls;
    uint32_t out = ARG(1);
    g_eax = api_query_get_data(&legacy.q, out, 4, 1) == 0;
    if (!g_eax && wait_for_completion) {
        gpu_ready = 1; drain(); idle_poll(0);
        g_eax = api_query_get_data(&legacy.q, out, 4, 1) == 0;
    }
    if (!g_eax && complete_after_pending) { gpu_ready = 1; drain(); idle_poll(0); }
    g_esp += 16;
}
static void args(uint32_t a, uint32_t b, uint32_t c)
{ g_esp = 0x1000; g_ecx = 0x300; MEM32(g_esp + 4) = a; MEM32(g_esp + 8) = b; MEM32(g_esp + 12) = c; }
static uint32_t create(void)
{ args(0x200, 0, 0); rhi_create_query(); assert(g_esp == 0x1008 && g_eax == 0x200); return MEM32(0x200); }
static void issue(uint32_t ref)
{ args(ref, 0, 0); rhi_begin_query(); assert(g_esp == 0x1008); args(ref, 0, 0); rhi_end_query(); }
static void result(uint32_t ref, uint32_t wait)
{ args(ref, 0x204, wait); rhi_get_query_result(); assert(g_esp == 0x1010); }

int main(void)
{
    assert(mmap((void *)VOID_GUEST_BASE, 0x2000000, PROT_READ | PROT_WRITE,
        MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == (void *)VOID_GUEST_BASE);
    device.com.refs = 1;
    device.st.viewport[2] = 100; device.st.viewport[3] = 50;
    uint32_t ref = create(); assert(ref == 0x804 && MEM32(ref - 4) == 0);
    assert(device.com.refs == 2);
    args(ref, 0, 0); rhi_query_refcount(); assert(g_eax == 1 && queued == 1);
    for (unsigned i = 0; i < 100000; ++i) { args(ref, 0, 0); rhi_query_addref(); assert(g_eax == i + 2); }
    args(ref, 0, 0); rhi_query_refcount(); assert(g_eax == 100001 && MEM32(0x1004) == ref);
    for (unsigned i = 0; i < 100000; ++i) { args(ref, 0, 0); rhi_query_removeref(); }
    assert(g_eax == 1 && queued == 1 && !com_calls && !original_calls);
    issue(ref); assert(queued == 3);
    MEM32(0x204) = 0xa5a55a5a; result(ref, 0);
    assert(!g_eax && MEM32(0x204) == 0xa5a55a5a && queued == 4);
    args(ref, 0, 0); rhi_query_removeref();
    assert(!g_eax && queued == 5);
    /* Reuse the guest allocation before any of the old queue records execute. */
    assert(create() == ref);
    args(ref, 0, 0); rhi_query_refcount(); assert(g_eax == 1);
    drain(); assert(query_live == 1 && watch_count == 1);
    assert(idle_poll && !idle_poll(0) && watch_count == 0);
    gpu_ready = 1; gpu_visible = 0; issue(ref); drain(); assert(!idle_poll(0));
    result(ref, 0); assert(g_eax && MEM32(0x204) == 0);
    unsigned work = queued; uint64_t time_before = now;
    result(ref, 1); assert(g_eax && !MEM32(0x204) && queued == work && now == time_before);
    args(ref, 0, 0); g_eax = 0x1234; rhi_reset_query(); assert(g_eax == 0x1234 && g_esp == 0x1008);
    result(ref, 0); assert(g_eax && !MEM32(0x204));
    gpu_visible = 1; issue(ref); drain(); idle_poll(0); result(ref, 0); assert(g_eax && MEM32(0x204) == 5000);
    device.st.viewport[2] = 4;
    result(ref, 0); assert(g_eax && MEM32(0x204) == 5000);
    device.st.viewport[2] = 100;
    /* A watcher can publish after a producer queues FLUSH and before its
     * callback executes. Neither that order nor first-poll readiness flushes. */
    gpu_ready = 0; issue(ref); drain(); result(ref, 0); assert(!g_eax && queued == 1);
    unsigned flush_before = gl_flushes;
    gpu_ready = 1; idle_poll(0); watch_flushed = 0; drain(); assert(gl_flushes == flush_before);
    gpu_ready = 0; issue(ref); drain(); result(ref, 0); assert(!g_eax);
    gpu_ready = 1; drain(); assert(gl_flushes == flush_before);
    /* Small byte counts leave the output alone; wait timeout also preserves it. */
    MEM32(0x204) = 99; gpu_ready = 0; issue(ref); drain(); result(ref, 1); assert(!g_eax && MEM32(0x204) == 99); drain();
    /* Direct-call wait entry must recognize native identity even when its old switch is off. */
    query_wait_mode = 0; args(ref - 4, 0x204, 4); MEM32(0x1010) = 0;
    __wrap_sub_01590CF0(); assert(!g_eax && g_esp == 0x1014);
    drain(); args(ref, 0, 0); rhi_query_removeref(); drain(); idle_poll(0);
    assert(!allocated && query_live == 0 && !watch_count && !com_calls && !original_calls);
    /* Exercise recent-query caching through the guest-facing create/issue/poll/
     * release hooks. Interleave eight live queries, then recycle a guest address. */
    uint32_t recent[8] = {0};
    gpu_ready = gpu_visible = 1;
    for (unsigned i = 0; i < 8; ++i) {
        recent[i] = create();
        issue(recent[i]);
    }
    drain();
    for (unsigned pass = 0; pass < 32; ++pass)
        for (unsigned j = 0; j < 8; ++j) result(recent[(j + pass) & 7], 0);
    uint32_t recycled_ref = recent[3];
    args(recycled_ref, 0, 0); rhi_query_removeref();
    assert(!g_eax);
    uint32_t replacement_ref = create();
    assert(replacement_ref == recycled_ref);
    issue(replacement_ref); drain(); result(replacement_ref, 0);
    for (unsigned i = 0; i < 8; ++i) if (i != 3) {
        args(recent[i], 0, 0); rhi_query_removeref(); assert(!g_eax);
    }
    args(replacement_ref, 0, 0); rhi_query_removeref(); assert(!g_eax);
    drain(); idle_poll(0);
    assert(!allocated && !query_live && !watch_count);
    /* Inline mode and generation recycling. */
    threaded = 0; gpu_ready = gpu_visible = 1; ref = create(); issue(ref); result(ref, 0); assert(g_eax && MEM32(0x204) == 5000);
    args(ref, 0, 0); rhi_query_removeref(); assert(!allocated && !query_live);
    /* The existing Mali pool limit/full policy is shared verbatim. */
    assert(query_pool_size("Mali-G76") == 1024 && query_pool_size("Adreno") == 4096);
    d3d_query_rt pool[1025] = {0}; query_count = query_free_count = 0; query_limit = 1024;
    query_collected_frame = device.frame; gpu_ready = 0;
    for (unsigned i = 0; i < 1024; ++i) { pool[i].q.gl = query_take(&pool[i].q); assert(pool[i].q.gl); }
    assert(!query_take(&pool[1024].q) && query_count == 1024 && query_unbacked == 1);
    ref = create(); issue(ref); result(ref, 0); assert(g_eax && MEM32(0x204) == 5000);
    device.st.viewport[2] = 4; result(ref, 0); assert(g_eax && MEM32(0x204) == 5000);
    device.st.viewport[2] = 100;
    args(ref, 0, 0); rhi_query_removeref(); assert(!allocated && !query_live);
    for (unsigned i = 0; i < 1024; ++i) query_release(&pool[i].q);
    /* Mode 2: original runs once, refs and Issue state are compared without mutation. */
    rhi_mode = 2; query_class.vtable = 0x600; MEM32(0x500) = 0x600;
    legacy.q.com.cls = &query_class; legacy.q.com.refs = 1; legacy.q.type = 9; legacy.q.dev = &device;
    assert(create() == 0x504 && original_calls == 1);
    args(0x504, 0, 0); rhi_query_addref(); assert(g_eax == 2);
    args(0x504, 0, 0); rhi_query_refcount(); assert(g_eax == 2);
    issue(0x504); gpu_ready = gpu_visible = 1; result(0x504, 0); result(0x504, 0);
    args(0x504, 0, 0); rhi_query_removeref(); assert(g_eax == 1);
    args(0x504, 0, 0); rhi_query_removeref(); assert(!g_eax && original_calls == 9);
    uint64_t counts[RHI_QUERY_COUNTERS]; rhi_query_counters(counts);
    assert(counts[RHI_QUERY_COMPARE] >= 8 && !counts[RHI_QUERY_MISMATCH]);
    /* First successful inline poll was pending on entry. Count exactly one
     * comparison and exactly one original execution, including a wait. */
    legacy.q.com.refs = 1;
    issue(0x504); device.st.viewport[2] = 4;
    rhi_query_counters(counts);
    uint64_t compared = counts[RHI_QUERY_COMPARE]; unsigned calls = original_calls;
    result(0x504, 0); rhi_query_counters(counts);
    assert(g_eax && MEM32(0x204) == 5000 && counts[RHI_QUERY_COMPARE] == compared + 1);
    assert(original_calls == calls + 1 && !counts[RHI_QUERY_MISMATCH]);
    device.st.viewport[2] = 100;
    threaded = 1; gpu_ready = 0; issue(0x504); drain();
    MEM32(0x204) = 0xa5a55a5a; complete_after_pending = 1;
    rhi_query_counters(counts);
    compared = counts[RHI_QUERY_COMPARE]; calls = original_calls;
    result(0x504, 0); rhi_query_counters(counts); complete_after_pending = 0;
    assert(!g_eax && MEM32(0x204) == 0xa5a55a5a && counts[RHI_QUERY_COMPARE] == compared + 1);
    assert(original_calls == calls + 1 && !counts[RHI_QUERY_MISMATCH]);
    gpu_ready = 0; issue(0x504); drain(); wait_for_completion = 1;
    rhi_query_counters(counts);
    compared = counts[RHI_QUERY_COMPARE]; calls = original_calls;
    result(0x504, 1); rhi_query_counters(counts); wait_for_completion = 0;
    assert(g_eax && MEM32(0x204) == 5000 && counts[RHI_QUERY_COMPARE] == compared + 1);
    assert(original_calls == calls + 1 && !counts[RHI_QUERY_MISMATCH]);
    /* Final external device Release while a native query survives, on both
     * backends and both queue modes. The query's own refs stay at one. */
    rhi_mode = 1;
    for (int backend = 0; backend < 2; ++backend) for (int async = 0; async < 2; ++async) {
        threaded = async; d3d_vk_active = backend; device.com.refs = 1;
        unsigned destroyed = device_destroyed, freed = vk_frees;
        ref = create();
        args(ref, 0, 0); rhi_query_refcount(); assert(g_eax == 1 && device.com.refs == 2);
        assert(void_com_release(&device.com) == 1 && device_destroyed == destroyed);
        issue(ref); drain(); idle_poll(0); result(ref, 0);
        assert(g_eax && MEM32(0x204) == (backend ? 6328 : 5000));
        if (backend) {
            /* A submitted query cannot justify flushing unrelated new work. */
            gpu_ready = 0; issue(ref); drain(); vk_needs_submit = 0;
            unsigned flushed = vk_flushes; result(ref, 0); drain(); idle_poll(1);
            assert(vk_flushes == flushed);
            vk_needs_submit = 1; result(ref, 0); drain(); assert(vk_flushes == flushed + 1);
            gpu_ready = 1; vk_needs_submit = 0;
        }
        args(ref, 0, 0); rhi_query_removeref();
        assert(!g_eax && device_destroyed == destroyed + 1);
        assert(!query_live && !queued && !device.com.refs && vk_frees == freed + (unsigned)backend);
        /* Legacy queries share the same device hold and ordered cleanup. */
        device.com.refs = 1; d3d_vk_active = backend;
        uint32_t guest = d3d_query_create(&device, 9); assert(guest == 0x900);
        assert(device.com.refs == 2 && wrapped_query->com.refs == 1);
        destroyed = device_destroyed; freed = vk_frees;
        assert(void_com_release(&device.com) == 1 && device_destroyed == destroyed);
        api_query_issue(wrapped_query, 2); api_query_issue(wrapped_query, 1);
        drain(); idle_poll(0);
        assert(api_query_get_data(wrapped_query, 0x204, 4, 1) == 0);
        assert(void_com_release(&wrapped_query->com) == 0 && device_destroyed == destroyed + 1);
        assert(!query_live && !queued && !device.com.refs && vk_frees == freed + (unsigned)backend);
    }
    RhiRefCounters refs; rhi_refs_counters(&refs); assert(!refs.live && !refs.pending);
    assert(gl_begins == gl_ends && gl_flushes > 0 && MEM32(SECONDS_CALLS) > 0);
    /* Wider than the old 8-deep recent list. Create, issue, poll, reset,
     * invalidate (device Reset drops the cache, not the queries), release,
     * then reuse the same guest address. */
    rhi_mode = 1; threaded = 0; d3d_vk_active = 0; gpu_ready = gpu_visible = 1;
    device.st.viewport[2] = 100; device.com.refs = 1;
    enum { NQ = 32 };
    uint32_t liveq[NQ];
    for (unsigned i = 0; i < NQ; ++i) {
        liveq[i] = create();
        issue(liveq[i]);
        result(liveq[i], 0);
        assert(g_eax && MEM32(0x204) == 5000);
    }
    for (unsigned pass = 0; pass < 4; ++pass)
        for (unsigned i = 0; i < NQ; ++i) {
            result(liveq[i], 0);
            assert(g_eax && MEM32(0x204) == 5000 && rhi_query_borrow(liveq[i]));
        }
    for (unsigned i = 0; i < NQ; ++i) {
        int hit = 0;
        for (uint32_t s = 0; s < RHI_QUERY_CACHE_SIZE; ++s)
            if (rhi_query_cache[s].guest == liveq[i] && rhi_query_cache[s].epoch == rhi_query_cache_epoch &&
                rhi_query_cache[s].query && rhi_query_cache[s].query->handle == rhi_query_cache[s].handle)
                hit = 1;
        assert(hit);
    }
    args(liveq[0], 0, 0); g_eax = 0x1234; rhi_reset_query();
    assert(g_eax == 0x1234);
    result(liveq[0], 0); assert(g_eax && MEM32(0x204) == 5000);
    uint32_t epoch = rhi_query_cache_epoch;
    rhi_query_cache_invalidate();
    assert(rhi_query_cache_epoch != epoch && !rhi_query_binding.guest);
    result(liveq[1], 0); assert(g_eax && MEM32(0x204) == 5000 && rhi_query_borrow(liveq[1]));
    uint32_t dropped = liveq[7];
    args(dropped, 0, 0); rhi_query_removeref(); assert(!g_eax && !rhi_query_borrow(dropped));
    uint32_t reused = create();
    assert(reused == dropped);
    issue(reused); result(reused, 0); assert(g_eax && MEM32(0x204) == 5000);
    liveq[7] = reused;
    assert(!rhi_query_borrow(0x11111111u) && !rhi_query_borrow(0x11111111u));
    for (unsigned i = 0; i < NQ; ++i) {
        args(liveq[i], 0, 0); rhi_query_removeref(); assert(!g_eax);
    }
    assert(!allocated && !query_live);
    rhi_refs_counters(&refs); assert(!refs.live && !refs.pending);
    puts("PASS query cache: 32 live, reuse, release, reset, invalidate");
    puts("PASS native queries: 200000 refs, queued release/address reuse, hidden/visible cached results, timeout, inline, pool limit, mode-2 single execution");
    return 0;
}
