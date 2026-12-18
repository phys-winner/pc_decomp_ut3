/* Guest threads, the machine lock, handles and Win32 synchronization.
 *
 * One host pthread per guest thread. Only the thread holding the machine runs
 * lifted code or touches the global register file; a host call that blocks
 * releases the machine around the wait (void_blocking_begin/end), and lifted
 * loops hand it over periodically (recomp_yield_hook), as native32 did on
 * Windows. The lock is a FIFO ticket lock so a yield really passes the
 * machine to a waiting thread instead of re-acquiring it immediately. */
#define _GNU_SOURCE
#include "host.h"
#define PORT_CORES_IMPLEMENTATION
#include "../launcher/native/cores.h"
#include <errno.h>
#include <dlfcn.h>
#include <sched.h>
#include <setjmp.h>
#include <time.h>
#include <unistd.h>

#define TLS_SLOTS 1088
#define STATIC_TLS_MODULES 64
#define GUEST_STACK_DEFAULT (1u << 20)
#define HOST_STACK_SIZE (32u << 20)

struct void_thread {
    void_regs regs;
    int depth;
    uint32_t id;
    uint32_t tib, peb;
    uint32_t stack_lo, stack_hi;
    uint32_t last_error;
    uint32_t tls[TLS_SLOTS];
    uint32_t static_tls;
    void_object *object;
    uint32_t start, param;
    uint32_t exit_code;
    uint32_t affinity_mask, virtual_cpu;
    int suspended;
    int guest_owned;                 /* created by CreateThread */
    jmp_buf exit_jb;
    int exit_armed;
    pthread_t pt;
    struct void_thread *next_thread;   /* every guest thread, for TLS slot resets */
};

static struct void_thread *all_threads;
static pthread_mutex_t threads_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t cpu_model_once = PTHREAD_ONCE_INIT;
static uint32_t guest_cpu_count, guest_system_mask, guest_process_mask;

static void cpu_model_init(void)
{
    long count = sysconf(_SC_NPROCESSORS_CONF);
    if (count < 1) count = 1;
    if (count > 32) count = 32;
    guest_cpu_count = (uint32_t)count;
    guest_system_mask = (uint32_t)((1ull << count) - 1);
    guest_process_mask = guest_system_mask;
}

/* Guest virtual CPU eligibility is separate from pin_guest_thread's Android
 * strong-core placement. Virtual CPUs are multiplexed by the machine lock. */
uint32_t void_guest_cpu_count(void) { pthread_once(&cpu_model_once, cpu_model_init); return guest_cpu_count; }
uint32_t void_guest_cpu_system_mask(void) { pthread_once(&cpu_model_once, cpu_model_init); return guest_system_mask; }

static void select_virtual_cpu(void_thread *thread)
{
    if (!(thread->affinity_mask & (1u << thread->virtual_cpu)))
        thread->virtual_cpu = (uint32_t)__builtin_ctz(thread->affinity_mask);
}

static __thread void_thread *t_self;
static pthread_mutex_t mlock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t mcond = PTHREAD_COND_INITIALIZER;
static uint64_t ticket_next, ticket_serving;
static uint32_t next_thread_id = 0x104;
static uint32_t peb_va;
static uint8_t tls_used[TLS_SLOTS];
static pthread_mutex_t tls_lock = PTHREAD_MUTEX_INITIALIZER;

/* PE static TLS uses fs:2C; TlsAlloc uses the independent TEB+E10 slots. */
typedef struct {
    uint32_t base, raw, raw_size, total_size, alignment, callbacks;
    int attached;
} static_tls_module;
static static_tls_module static_tls_modules[STATIC_TLS_MODULES];
static uint32_t static_tls_count;
/* shortcut: mapped modules and thread storage stay resident, matching this host; add reclamation with module unloading. */

static void tls_thread_slot(void_thread *t, uint32_t index)
{
    const static_tls_module *m = &static_tls_modules[index];
    uint32_t allocation = void_galloc(m->total_size + m->alignment - 1);
    if (!allocation) void_fatal("static TLS allocation failed");
    uint32_t block = (allocation + m->alignment - 1) & ~(m->alignment - 1);
    memset(GPTR(block), 0, m->total_size);
    if (m->raw_size) memcpy(GPTR(block), GPTR(m->raw), m->raw_size);
    MEM32(t->static_tls + 4 * index) = block;
}

static void tls_thread_init(void_thread *t)
{
    t->static_tls = void_galloc(4 * STATIC_TLS_MODULES);
    if (!t->static_tls) void_fatal("static TLS vector allocation failed");
    MEM32(t->tib + 0x2C) = t->static_tls;
    for (uint32_t i = 0; i < static_tls_count; ++i) tls_thread_slot(t, i);
}

int void_tls_register(uint32_t base, uint32_t directory)
{
    if (!directory) return 1;
    if (!void_vm_readable(directory, 24)) return 0;
    uint32_t raw = MEM32(directory), end = MEM32(directory + 4);
    uint32_t index = MEM32(directory + 8), callbacks = MEM32(directory + 12);
    uint32_t zero_fill = MEM32(directory + 16), align_code = (MEM32(directory + 20) >> 20) & 15;
    uint64_t total = (uint64_t)end - raw + zero_fill;
    if (end < raw || total > UINT32_MAX - 8191u || align_code > 14 ||
        (end != raw && !void_vm_readable(raw, end - raw)) || !void_vm_writable(index, 4)) return 0;
    if (callbacks) {
        uint32_t n;
        for (n = 0; n < 1024; ++n) {
            uint64_t slot = (uint64_t)callbacks + 4 * n;
            if (slot + 4 > 0x100000000ull || !void_vm_readable((uint32_t)slot, 4)) return 0;
            if (!MEM32((uint32_t)slot)) break;
        }
        if (n == 1024) return 0;
    }
    pthread_mutex_lock(&threads_lock);
    for (uint32_t i = 0; i < static_tls_count; ++i) {
        if (static_tls_modules[i].base == base) { MEM32(index) = i; pthread_mutex_unlock(&threads_lock); return 1; }
    }
    if (static_tls_count == STATIC_TLS_MODULES) { pthread_mutex_unlock(&threads_lock); return 0; }
    uint32_t slot = static_tls_count++;
    static_tls_modules[slot] = (static_tls_module){ base, raw, end - raw,
        total ? (uint32_t)total : 1, align_code ? 1u << (align_code - 1) : 16, callbacks, 0 };
    MEM32(index) = slot;
    for (void_thread *t = all_threads; t; t = t->next_thread) tls_thread_slot(t, slot);
    pthread_mutex_unlock(&threads_lock);
    return 1;
}

void void_tls_callbacks(uint32_t base, uint32_t reason)
{
    for (uint32_t i = 0; i < static_tls_count; ++i) {
        static_tls_module *m = &static_tls_modules[i];
        if (m->base != base) continue;
        if (reason == 1) m->attached = 1;
        else if (reason == 0) m->attached = 0;
        uint32_t args[3] = { base, reason, 0 };
        if (m->callbacks) {
            for (uint32_t n = 0; n < 1024; ++n) {
                uint64_t slot = (uint64_t)m->callbacks + 4 * n;
                if (slot + 4 > 0x100000000ull || !void_vm_readable((uint32_t)slot, 4))
                    void_fatal("invalid static TLS callback list for %08X", base);
                uint32_t callback = MEM32((uint32_t)slot);
                if (!callback) return;
                void_call_guest(callback, 3, args, 1);
            }
            void_fatal("unterminated static TLS callback list for %08X", base);
        }
        return;
    }
}

static void tls_thread_callbacks(uint32_t reason)
{
    for (uint32_t n = 0; n < static_tls_count; ++n) {
        uint32_t i = reason == 3 ? static_tls_count - 1 - n : n;
        if (static_tls_modules[i].attached) void_tls_callbacks(static_tls_modules[i].base, reason);
    }
}

/* ---------------------------------------------------------- machine lock */
/* Time this thread spent waiting for the machine (frame statistics). */
static __thread uint64_t t_lock_wait_ns;
static __thread int t_machine_owned;
uint64_t void_lock_wait_ns(void) { return t_lock_wait_ns; }
int void_machine_is_owned(void) { return t_self && t_self->depth > 0 && t_machine_owned; }

static uint64_t now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

/* Read once, before any machine acquisition; disabled hot paths only branch. */
static pthread_once_t wait_stats_once = PTHREAD_ONCE_INIT;
static int wait_stats_enabled;
typedef struct { void *caller; uint64_t ns, count; } wait_site;
static __thread struct {
    uint64_t lock_ns[2], lock_count[2], yield_ns, yields, blocked_ns, blocks;
    uint64_t block_start, last_log, last_cpu;
    void *block_caller;
    uint32_t last_frame;
    int after_block;
    wait_site sites[32], overflow;
} t_wait;

static void wait_stats_init(void)
{
    char path[4096];
    snprintf(path, sizeof path, "%s/wait-stats", void_data_dir());
    FILE *f = fopen(path, "rb");
    int enabled = f && fgetc(f) == '1';
    if (f) fclose(f);
    if (enabled) void_log("[wait] stats on");
    __atomic_store_n(&wait_stats_enabled, enabled, __ATOMIC_RELEASE);
}

static uint64_t wait_cpu_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void void_wait_stats_tick(uint32_t frame)
{
    if (__atomic_load_n(&wait_stats_enabled, __ATOMIC_RELAXED) != 1) return;
    uint64_t now = now_ns();
    if (!t_wait.last_log) {
        memset(&t_wait, 0, sizeof t_wait);
        t_wait.last_log = now;
        t_wait.last_cpu = wait_cpu_ns();
        t_wait.last_frame = frame;
        return;
    }
    if (now - t_wait.last_log < 5000000000ull) return;
    uint32_t frames = frame - t_wait.last_frame;
    if (!frames) return;
    uint64_t cpu = wait_cpu_ns();
    double ms = 1.0 / (1000000.0 * frames), per = 1.0 / frames;
    char top[2048] = "";
    size_t used = 0;
    /* Select six largest buckets, including overflow, only at log time. */
    for (int rank = 0; rank < 6; ++rank) {
        wait_site *best = &t_wait.overflow;
        for (int i = 0; i < 32; ++i)
            if (t_wait.sites[i].ns > best->ns) best = &t_wait.sites[i];
        if (!best->count) break;
        Dl_info info = {0};
        const char *module = "unknown", *symbol = "";
        uintptr_t offset = (uintptr_t)best->caller;
        if (best == &t_wait.overflow) module = "overflow";
        else if (dladdr(best->caller, &info)) {
            if (info.dli_fname) {
                const char *slash = strrchr(info.dli_fname, '/');
                module = slash ? slash + 1 : info.dli_fname;
            }
            offset -= (uintptr_t)info.dli_fbase;
            if (info.dli_sname) symbol = info.dli_sname;
        }
        int n = snprintf(top + used, sizeof top - used, " %s+0x%llx%s%s %.2f ms (%.1f)",
            module, (unsigned long long)offset, *symbol ? " " : "", symbol,
            best->ns * ms, best->count * per);
        if (n < 0 || (size_t)n >= sizeof top - used) break;
        used += (size_t)n;
        best->ns = best->count = 0;
    }
    void_log("[wait] tid %d frames %u: per frame lock %.2f ms (%.1f waits), yield %.2f ms (%.1f), blocked %.2f ms (%.1f); cpu %.2f ms; top:%s; lock split first %.2f ms (%.1f), after-block %.2f ms (%.1f)",
        (int)gettid(), frames, (t_wait.lock_ns[0] + t_wait.lock_ns[1]) * ms,
        (t_wait.lock_count[0] + t_wait.lock_count[1]) * per,
        t_wait.yield_ns * ms, t_wait.yields * per, t_wait.blocked_ns * ms,
        t_wait.blocks * per, (cpu - t_wait.last_cpu) * ms, top,
        t_wait.lock_ns[0] * ms, t_wait.lock_count[0] * per,
        t_wait.lock_ns[1] * ms, t_wait.lock_count[1] * per);
    memset(&t_wait, 0, sizeof t_wait);
    t_wait.last_log = now;
    t_wait.last_cpu = cpu;
    t_wait.last_frame = frame;
}

static void pin_guest_thread(void);
static void repin_guest_thread(void);

static void machine_acquire(void)
{
    pthread_mutex_lock(&mlock);
    uint64_t ticket = ticket_next++;
    if (ticket != ticket_serving) {
        uint64_t start = now_ns();
        while (ticket != ticket_serving) pthread_cond_wait(&mcond, &mlock);
        uint64_t elapsed = now_ns() - start;
        t_lock_wait_ns += elapsed;
        if (__atomic_load_n(&wait_stats_enabled, __ATOMIC_RELAXED) == 1) {
            t_wait.lock_ns[t_wait.after_block] += elapsed;
            ++t_wait.lock_count[t_wait.after_block];
        }
    }
    pthread_mutex_unlock(&mlock);
    t_machine_owned = 1;
    /* Android may reset affinity when the app changes lifecycle state. */
    repin_guest_thread();
}

static void machine_release(void)
{
    t_machine_owned = 0;
    pthread_mutex_lock(&mlock);
    ++ticket_serving;
    pthread_cond_broadcast(&mcond);
    pthread_mutex_unlock(&mlock);
}

static int machine_contended(void)
{
    /* Racy read is fine: a missed waiter is picked up at the next edge. */
    return __atomic_load_n(&ticket_next, __ATOMIC_RELAXED) - __atomic_load_n(&ticket_serving, __ATOMIC_RELAXED) > 1;
}

static uint32_t make_peb(void)
{
    if (peb_va) return peb_va;
    peb_va = void_galloc(0x1000);
    MEM8(peb_va + 2) = 0;                          /* BeingDebugged */
    MEM32(peb_va + 8) = void_module_exe_base();    /* ImageBaseAddress */
    MEM32(peb_va + 0x18) = void_process_heap();    /* ProcessHeap */
    MEM32(peb_va + 0x64) = void_guest_cpu_count();  /* NumberOfProcessors */
    MEM32(peb_va + 0xA4) = 6;                      /* OSMajorVersion */
    MEM32(peb_va + 0xA8) = 2;                      /* OSMinorVersion */
    MEM16(peb_va + 0xAC) = 9200;                   /* OSBuildNumber */
    MEM32(peb_va + 0xB0) = 2;                      /* OSPlatformId: VER_PLATFORM_WIN32_NT */
    return peb_va;
}

static void_thread *thread_new(uint32_t guest_stack)
{
    pthread_once(&wait_stats_once, wait_stats_init);
    void_thread *t = (void_thread *)calloc(1, sizeof *t);
    if (!t) void_fatal("thread allocation failed");
    if (!guest_stack) guest_stack = GUEST_STACK_DEFAULT;
    guest_stack = (guest_stack + 0xFFFFu) & ~0xFFFFu;
    uint32_t lo = void_vm_alloc(0, guest_stack, 0x3000u, 0x04u);
    uint32_t tib = void_vm_alloc(0, 0x1000, 0x3000u, 0x04u);
    if (!lo || !tib) void_fatal("guest stack/TIB allocation failed");
    pthread_mutex_lock(&mlock);
    t->id = next_thread_id;
    next_thread_id += 4;
    pthread_mutex_unlock(&mlock);
    t->stack_lo = lo;
    t->stack_hi = lo + guest_stack;
    t->tib = tib;
    MEM32(tib + 0x00) = 0xFFFFFFFFu;        /* ExceptionList: end of chain */
    MEM32(tib + 0x04) = t->stack_hi;        /* StackBase */
    MEM32(tib + 0x08) = t->stack_lo;        /* StackLimit */
    MEM32(tib + 0x18) = tib;                /* Self */
    MEM32(tib + 0x20) = 0x100;              /* ClientId.UniqueProcess */
    MEM32(tib + 0x24) = t->id;              /* ClientId.UniqueThread */
    MEM32(tib + 0x30) = make_peb();         /* ProcessEnvironmentBlock */
    /* The bridge-style headroom native32 kept above the first frame. */
    t->regs.esp = t->stack_hi - 0x100;
    t->regs.fs = tib;
    t->regs.fpu_cw = 0x027F;
    t->regs.fpu_tw = 0xffff;
    t->regs.fp_round_mask = t->regs.fp_store_mask = ~0ull;   /* fp_cw_masks(0x027F) */
    t->regs.fpu_cmp = 1;
    t->regs.mxcsr = 0x1F80;
    pthread_mutex_lock(&threads_lock);
    pthread_once(&cpu_model_once, cpu_model_init);
    t->affinity_mask = guest_process_mask;
    select_virtual_cpu(t);
    tls_thread_init(t);
    t->next_thread = all_threads;
    all_threads = t;
    pthread_mutex_unlock(&threads_lock);
    return t;
}

/* TlsAlloc and TlsFree zero the slot in every thread, as Windows does: a
 * module that frees its index and one that allocates it next must not see a
 * stale value (the MSVC CRT keeps a function pointer in its slot). */
static void tls_clear_everywhere(uint32_t index)
{
    pthread_mutex_lock(&threads_lock);
    for (void_thread *t = all_threads; t; t = t->next_thread) {
        t->tls[index] = 0;
        if (index < 64) MEM32(t->tib + 0xE10 + 4 * index) = 0;
    }
    pthread_mutex_unlock(&threads_lock);
}

void_thread *void_thread_self(void)
{
    if (!t_self) {
        /* A host thread entering the guest for the first time (the launcher
         * thread, a timer or audio callback) becomes a guest thread. */
        t_self = thread_new(GUEST_STACK_DEFAULT);
        t_self->object = void_object_new(VOID_OBJ_THREAD, 0);
        t_self->object->data = t_self;
        t_self->pt = pthread_self();
        pin_guest_thread();
    }
    return t_self;
}

void void_machine_enter(void)
{
    void_thread *t = void_thread_self();
    if (t->depth++ == 0) {
        machine_acquire();
        select_virtual_cpu(t);
        void_regs_load(&t->regs);
    }
}

uint32_t void_guest_cpu_id(void)
{
    void_thread *thread = void_thread_self();
    select_virtual_cpu(thread);
    return thread->virtual_cpu;
}

void void_machine_leave(void)
{
    void_thread *t = t_self;
    if (!t || t->depth <= 0) void_fatal("machine leave without a claim");
    if (--t->depth == 0) {
        void_regs_save(&t->regs);
        machine_release();
    }
}

void void_blocking_begin(void)
{
    void_thread *t = t_self;
    if (!t || t->depth <= 0) void_fatal("blocking call outside the guest machine");
    void_regs_save(&t->regs);
    if (__atomic_load_n(&wait_stats_enabled, __ATOMIC_RELAXED) == 1) {
        t_wait.block_caller = __builtin_return_address(0);
        t_wait.block_start = now_ns();
    }
    machine_release();
}

void void_blocking_end(void)
{
    void_thread *t = t_self;
    if (__atomic_load_n(&wait_stats_enabled, __ATOMIC_RELAXED) == 1) {
        uint64_t elapsed = now_ns() - t_wait.block_start;
        wait_site *site = &t_wait.overflow;
        unsigned slot = ((uintptr_t)t_wait.block_caller >> 2) & 31;
        for (unsigned i = 0; i < 32; ++i) {
            wait_site *candidate = &t_wait.sites[(slot + i) & 31];
            if (!candidate->count || candidate->caller == t_wait.block_caller) {
                site = candidate;
                site->caller = t_wait.block_caller;
                break;
            }
        }
        site->ns += elapsed;
        ++site->count;
        t_wait.blocked_ns += elapsed;
        ++t_wait.blocks;
        t_wait.after_block = 1;
        machine_acquire();
        t_wait.after_block = 0;
    } else machine_acquire();
    void_regs_load(&t->regs);
}

static void yield_hook(void)
{
    if (!machine_contended()) return;
    void_thread *t = t_self;
    if (!t || t->depth <= 0) void_fatal("yield outside the guest machine");
    void_regs_save(&t->regs);
    pthread_mutex_lock(&mlock);
    /* Reserve our return before another thread can run. Releasing first lets
     * the next owner mistake a preempted yielding thread for no contender. */
    uint64_t ticket = ticket_next++;
    uint64_t start = now_ns();
    t_machine_owned = 0;
    ++ticket_serving;
    pthread_cond_broadcast(&mcond);
    while (ticket != ticket_serving) pthread_cond_wait(&mcond, &mlock);
    t_machine_owned = 1;
    uint64_t elapsed = now_ns() - start;
    t_lock_wait_ns += elapsed;
    if (__atomic_load_n(&wait_stats_enabled, __ATOMIC_RELAXED) == 1) {
        t_wait.yield_ns += elapsed;
        ++t_wait.yields;
    }
    pthread_mutex_unlock(&mlock);
    repin_guest_thread();
    void_regs_load(&t->regs);
}

uint32_t void_thread_id(void) { return void_thread_self()->id; }
uint32_t void_get_last_error(void) { return void_thread_self()->last_error; }
void void_set_last_error(uint32_t e) { void_thread_self()->last_error = e; MEM32(void_thread_self()->tib + 0x34) = e; }

/* ---------------------------------------------------- guest call helpers */
uint32_t void_call_guest(uint32_t va, int nargs, const uint32_t *args, int stdcall_pops)
{
    recomp_func_t fn = void_resolve(va);
    uint32_t entry_esp = g_esp, caller = g_cur_func;
    uint32_t ebx = g_ebx, esi = g_esi, edi = g_edi, ebp = g_ebp;
    for (int i = nargs; i > 0; --i) PUSH32(g_esp, args[i - 1]);
    PUSH32(g_esp, RECOMP_RETADDR);
    fn();
    uint32_t expected = stdcall_pops ? entry_esp : entry_esp - 4u * (uint32_t)nargs;
    /* A thread root has no guest caller; old FMOD workers return with plain RET. */
    int thread_cdecl = stdcall_pops == 2 && nargs == 1 && g_esp == entry_esp - 4u;
    if (g_esp != expected && !thread_cdecl) {
        void_log("[void] guest call %08X: ESP %08X, expected %08X (args %d, %s)", va, g_esp, expected, nargs,
            stdcall_pops ? "stdcall" : "cdecl");
        void_lift_trap(va, "guest callback stack imbalance");
    }
    g_esp = entry_esp;
    g_ebx = ebx; g_esi = esi; g_edi = edi; g_ebp = ebp;
    g_cur_func = caller;
    return g_eax;
}

uint32_t void_call_guest_this(uint32_t va, uint32_t this_ptr, int nargs, const uint32_t *args)
{
    g_ecx = this_ptr;
    return void_call_guest(va, nargs, args, 1);
}

/* --------------------------------------------------------------- handles */
#define MAX_HANDLES 65536
static void_object *handles[MAX_HANDLES];
static uint32_t handle_access[MAX_HANDLES]; /* Named event opens may restrict rights. */
static pthread_mutex_t handle_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t wait_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wait_cond = PTHREAD_COND_INITIALIZER;
static uint32_t handle_hint;

void_object *void_object_new(int kind, size_t extra)
{
    void_object *o = (void_object *)calloc(1, sizeof *o + extra);
    if (!o) void_fatal("object allocation failed");
    o->kind = kind;
    o->refs = 1;
    if (extra) o->data = (void *)(o + 1);
    return o;
}

void void_object_release(void_object *o)
{
    if (!o) return;
    pthread_mutex_lock(&handle_lock);
    int last = --o->refs == 0;
    pthread_mutex_unlock(&handle_lock);
    if (last) {
        if (o->destroy) o->destroy(o);
        free(o);
    }
}

uint32_t void_handle_new(void_object *o)
{
    pthread_mutex_lock(&handle_lock);
    for (uint32_t n = 0; n < MAX_HANDLES; ++n) {
        uint32_t i = (handle_hint + n) % MAX_HANDLES;
        if (!i) continue;
        if (!handles[i]) {
            handles[i] = o;
            handle_access[i] = UINT32_MAX;
            handle_hint = i + 1;
            pthread_mutex_unlock(&handle_lock);
            return 0x1000u + 4u * i;
        }
    }
    pthread_mutex_unlock(&handle_lock);
    void_fatal("handle table full");
}

static uint32_t handle_index(uint32_t h)
{
    if (h < 0x1000u || (h & 3u)) return 0;
    uint32_t i = (h - 0x1000u) / 4u;
    return i < MAX_HANDLES ? i : 0;
}

void_object *void_handle_get(uint32_t h, int kind)
{
    if (h == 0xFFFFFFFEu) {           /* GetCurrentThread pseudo-handle */
        void_object *o = void_thread_self()->object;
        return (kind == VOID_OBJ_NONE || kind == VOID_OBJ_THREAD) ? o : NULL;
    }
    uint32_t i = handle_index(h);
    pthread_mutex_lock(&handle_lock);
    void_object *o = i ? handles[i] : NULL;
    pthread_mutex_unlock(&handle_lock);
    if (o && kind != VOID_OBJ_NONE && o->kind != kind) return NULL;
    return o;
}

int void_handle_close(uint32_t h)
{
    uint32_t i = handle_index(h);
    pthread_mutex_lock(&handle_lock);
    void_object *o = i ? handles[i] : NULL;
    if (o) handles[i] = NULL;
    pthread_mutex_unlock(&handle_lock);
    if (!o) return 0;
    void_object_release(o);
    return 1;
}

uint32_t void_handle_dup(uint32_t h)
{
    void_object *o = void_handle_get(h, VOID_OBJ_NONE);
    if (!o) return 0;
    pthread_mutex_lock(&handle_lock);
    ++o->refs;
    pthread_mutex_unlock(&handle_lock);
    uint32_t duplicate = void_handle_new(o);
    pthread_mutex_lock(&handle_lock);
    handle_access[handle_index(duplicate)] = handle_access[handle_index(h)];
    pthread_mutex_unlock(&handle_lock);
    return duplicate;
}

static int event_handle_allows(uint32_t handle, uint32_t access)
{
    uint32_t index = handle_index(handle);
    pthread_mutex_lock(&handle_lock);
    int allowed = index && handles[index] && (handle_access[index] & access) == access;
    pthread_mutex_unlock(&handle_lock);
    return allowed;
}

/* ---------------------------------------------------------------- waiting */
static int object_ready(void_object *o, uint32_t tid)
{
    switch (o->kind) {
    case VOID_OBJ_EVENT: case VOID_OBJ_THREAD: case VOID_OBJ_PROCESS: case VOID_OBJ_TIMER:
        return o->signaled;
    case VOID_OBJ_SEMAPHORE:
        return o->count > 0;
    case VOID_OBJ_MUTEX:
        return o->owner == 0 || o->owner == tid;
    default:
        return 1;                     /* files and others: always signaled */
    }
}

static void object_consume(void_object *o, uint32_t tid)
{
    switch (o->kind) {
    case VOID_OBJ_EVENT: case VOID_OBJ_TIMER:
        if (!o->manual_reset) o->signaled = 0;
        break;
    case VOID_OBJ_SEMAPHORE:
        --o->count;
        break;
    case VOID_OBJ_MUTEX:
        o->owner = tid;
        ++o->recursion;
        break;
    default:
        break;
    }
}

void void_object_signal(void_object *o)
{
    pthread_mutex_lock(&wait_lock);
    o->signaled = 1;
    pthread_cond_broadcast(&wait_cond);
    pthread_mutex_unlock(&wait_lock);
}

void void_wait_broadcast(void)
{
    pthread_mutex_lock(&wait_lock);
    pthread_cond_broadcast(&wait_cond);
    pthread_mutex_unlock(&wait_lock);
}

/* Optional extra wake condition (MsgWaitForMultipleObjects: queued input). */
typedef int (*void_wait_extra)(void *);

static uint32_t wait_core(int count, void_object **objects, int wait_all, uint32_t timeout,
    void_wait_extra extra, void *extra_arg)
{
    uint32_t tid = void_thread_self()->id;
    struct timespec deadline;
    if (timeout != INFINITE_) {
        clock_gettime(CLOCK_REALTIME, &deadline);
        deadline.tv_sec += timeout / 1000u;
        deadline.tv_nsec += (long)(timeout % 1000u) * 1000000L;
        if (deadline.tv_nsec >= 1000000000L) { deadline.tv_sec++; deadline.tv_nsec -= 1000000000L; }
    }
    int blocking = timeout != 0;
    if (blocking) void_blocking_begin();
    pthread_mutex_lock(&wait_lock);
    uint32_t result = WAIT_TIMEOUT_;
    for (;;) {
        if (wait_all) {
            int all = 1;
            for (int i = 0; i < count; ++i) if (!object_ready(objects[i], tid)) { all = 0; break; }
            if (all) {
                for (int i = 0; i < count; ++i) object_consume(objects[i], tid);
                result = WAIT_OBJECT_0_;
                break;
            }
        } else {
            int hit = -1;
            for (int i = 0; i < count; ++i) if (object_ready(objects[i], tid)) { hit = i; break; }
            if (hit >= 0) {
                object_consume(objects[hit], tid);
                result = WAIT_OBJECT_0_ + (uint32_t)hit;
                break;
            }
        }
        if (extra && extra(extra_arg)) { result = WAIT_OBJECT_0_ + (uint32_t)count; break; }
        if (!timeout) break;
        int rc = timeout == INFINITE_ ? pthread_cond_wait(&wait_cond, &wait_lock)
                                      : pthread_cond_timedwait(&wait_cond, &wait_lock, &deadline);
        if (rc == ETIMEDOUT) {
            result = WAIT_TIMEOUT_;
            /* One last check: a signal may have raced the timeout. */
            timeout = 0;
        }
    }
    pthread_mutex_unlock(&wait_lock);
    if (blocking) void_blocking_end();
    return result;
}

uint32_t void_wait(int count, const uint32_t *hs, int wait_all, uint32_t timeout)
{
    void_object *objects[64];
    if (count <= 0 || count > 64) { void_set_last_error(ERROR_INVALID_PARAMETER_); return WAIT_FAILED_; }
    for (int i = 0; i < count; ++i) {
        objects[i] = void_handle_get(hs[i], VOID_OBJ_NONE);
        if (!objects[i]) {
            void_log("[void] wait on invalid handle %08X (caller %08X)", hs[i], g_cur_func);
            void_set_last_error(ERROR_INVALID_HANDLE_);
            return WAIT_FAILED_;
        }
        if (objects[i]->kind == VOID_OBJ_EVENT && !event_handle_allows(hs[i], 0x100000u)) {
            void_set_last_error(ERROR_ACCESS_DENIED_); return WAIT_FAILED_;
        }
    }
    return wait_core(count, objects, wait_all, timeout, NULL, NULL);
}

uint32_t void_wait_extra_cond(int count, const uint32_t *hs, uint32_t timeout, int (*extra)(void *), void *arg)
{
    void_object *objects[64];
    if (count < 0 || count > 63) { void_set_last_error(ERROR_INVALID_PARAMETER_); return WAIT_FAILED_; }
    for (int i = 0; i < count; ++i) {
        objects[i] = void_handle_get(hs[i], VOID_OBJ_NONE);
        if (!objects[i]) { void_set_last_error(ERROR_INVALID_HANDLE_); return WAIT_FAILED_; }
        if (objects[i]->kind == VOID_OBJ_EVENT && !event_handle_allows(hs[i], 0x100000u)) {
            void_set_last_error(ERROR_ACCESS_DENIED_); return WAIT_FAILED_;
        }
    }
    return wait_core(count, objects, 0, timeout, extra, arg);
}

/* ------------------------------------------------------------- kernel32 */
#define K32 "kernel32.dll"

WINAPI_EXPORT(K32, GetLastError, 0) { return void_get_last_error(); }
WINAPI_EXPORT(K32, SetLastError, 1) { void_set_last_error(ARG(0)); return 0; }
WINAPI_EXPORT(K32, GetCurrentThreadId, 0) { return void_thread_id(); }
WINAPI_EXPORT(K32, GetCurrentThread, 0) { return 0xFFFFFFFEu; }
WINAPI_EXPORT(K32, GetCurrentProcess, 0) { return 0xFFFFFFFFu; }
WINAPI_EXPORT(K32, GetCurrentProcessId, 0) { return 0x100u; }

WINAPI_EXPORT(K32, TlsAlloc, 0)
{
    pthread_mutex_lock(&tls_lock);
    for (uint32_t i = 0; i < TLS_SLOTS; ++i) {
        if (!tls_used[i]) {
            tls_used[i] = 1;
            pthread_mutex_unlock(&tls_lock);
            tls_clear_everywhere(i);
            return i;
        }
    }
    pthread_mutex_unlock(&tls_lock);
    return 0xFFFFFFFFu;              /* TLS_OUT_OF_INDEXES */
}

WINAPI_EXPORT(K32, TlsFree, 1)
{
    uint32_t i = ARG(0);
    if (i >= TLS_SLOTS || !tls_used[i]) { void_set_last_error(ERROR_INVALID_PARAMETER_); return 0; }
    tls_clear_everywhere(i);
    tls_used[i] = 0;
    return 1;
}

WINAPI_EXPORT(K32, TlsGetValue, 1)
{
    uint32_t i = ARG(0);
    if (i >= TLS_SLOTS) { void_set_last_error(ERROR_INVALID_PARAMETER_); return 0; }
    void_set_last_error(0);
    return void_thread_self()->tls[i];
}

WINAPI_EXPORT(K32, TlsSetValue, 2)
{
    uint32_t i = ARG(0);
    if (i >= TLS_SLOTS) { void_set_last_error(ERROR_INVALID_PARAMETER_); return 0; }
    void_thread *t = void_thread_self();
    t->tls[i] = ARG(1);
    if (i < 64) MEM32(t->tib + 0xE10 + 4 * i) = ARG(1);
    return 1;
}

/* Critical sections live in guest memory. Register a private waiter before
 * dropping the machine so a release before pthread_cond_wait is not lost.
 * The oldest waiter receives ownership before being signalled: the releasing
 * guest cannot immediately take the section back and starve a loading worker.
 * cs_waiters lets uncontended releases skip cs_lock altogether. */
static pthread_mutex_t cs_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t cs_waiters;
typedef struct cs_waiter {
    struct cs_waiter *next;
    uint32_t cs, tid;
    pthread_cond_t cond;
    int released;                    /* cs_leave transferred ownership */
} cs_waiter;
static cs_waiter *cs_waiter_list;     /* guarded by cs_lock; newest first */

static uint32_t cs_effective_spin(uint32_t spin)
{
    return sysconf(_SC_NPROCESSORS_CONF) > 1 ? spin : 0;
}

static void cs_init(uint32_t cs, uint32_t spin)
{
    MEM32(cs + 0) = 0xFFFFFFFFu;     /* DebugInfo: none, as Windows 8+ leaves it */
    MEM32(cs + 4) = 0xFFFFFFFFu;     /* LockCount: free */
    MEM32(cs + 8) = 0;               /* RecursionCount */
    MEM32(cs + 12) = 0;              /* OwningThread */
    MEM32(cs + 16) = 0;              /* LockSemaphore */
    MEM32(cs + 20) = cs_effective_spin(spin); /* SpinCount */
}

WINAPI_EXPORT(K32, InitializeCriticalSection, 1) { cs_init(ARG(0), 0); return 0; }
WINAPI_EXPORT(K32, InitializeCriticalSectionAndSpinCount, 2) { cs_init(ARG(0), ARG(1)); return 1; }
WINAPI_EXPORT(K32, SetCriticalSectionSpinCount, 2)
{
    uint32_t cs = ARG(0);
    if (!void_vm_writable(cs, 24)) void_lift_trap(cs, "invalid critical-section storage");
    uint32_t previous = MEM32(cs + 20);
    /* Only one guest runs at a time; cs_enter parks to let the owner progress. */
    MEM32(cs + 20) = cs_effective_spin(ARG(1));
    return previous;
}
WINAPI_EXPORT(K32, DeleteCriticalSection, 1) { MEM32(ARG(0) + 12) = 0; MEM32(ARG(0) + 8) = 0; return 0; }

static void cs_enter(uint32_t cs)
{
    uint32_t tid = void_thread_id();
    for (;;) {
        uint32_t owner = MEM32(cs + 12);
        if (!owner) {
            MEM32(cs + 12) = tid;
            MEM32(cs + 8) = 1;
            MEM32(cs + 4) = 0;
            return;
        }
        if (owner == tid) {
            MEM32(cs + 8) += 1;
            MEM32(cs + 4) += 1;
            return;
        }
        pthread_mutex_lock(&cs_lock);
        cs_waiter self = { cs_waiter_list, cs, tid, PTHREAD_COND_INITIALIZER, 0 };
        cs_waiter_list = &self;
        __atomic_add_fetch(&cs_waiters, 1, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&cs_lock);
        void_blocking_begin();
        pthread_mutex_lock(&cs_lock);
        while (!self.released) pthread_cond_wait(&self.cond, &cs_lock);
        for (cs_waiter **link = &cs_waiter_list; *link; link = &(*link)->next)
            if (*link == &self) { *link = self.next; break; }
        __atomic_sub_fetch(&cs_waiters, 1, __ATOMIC_RELEASE);
        pthread_mutex_unlock(&cs_lock);
        /* No release can still reference this stack waiter after unlinking.
         * Guest ExitThread cannot run while parked; TerminateThread is unsupported. */
        pthread_cond_destroy(&self.cond);
        void_blocking_end();
        return;                     /* ownership and recursion were set by cs_leave */
    }
}

static void cs_leave(uint32_t cs)
{
    uint32_t tid = void_thread_id();
    if (MEM32(cs + 12) != tid) {
        void_log("[void] LeaveCriticalSection(%08X) by non-owner %u (owner %u, caller %08X)",
            cs, tid, MEM32(cs + 12), g_cur_func);
        return;
    }
    if (--MEM32(cs + 8) == 0) {
        MEM32(cs + 12) = 0;
        MEM32(cs + 4) = 0xFFFFFFFFu;
        if (__atomic_load_n(&cs_waiters, __ATOMIC_ACQUIRE)) {
            pthread_mutex_lock(&cs_lock);
            cs_waiter *oldest = NULL;
            for (cs_waiter *waiter = cs_waiter_list; waiter; waiter = waiter->next)
                if (waiter->cs == cs && !waiter->released) oldest = waiter;
            if (oldest) {
                MEM32(cs + 12) = oldest->tid;
                MEM32(cs + 8) = 1;
                MEM32(cs + 4) = 0;
                oldest->released = 1;
                pthread_cond_signal(&oldest->cond);
            }
            pthread_mutex_unlock(&cs_lock);
        }
    } else {
        MEM32(cs + 4) -= 1;
    }
}

WINAPI_EXPORT(K32, EnterCriticalSection, 1) { cs_enter(ARG(0)); return 0; }
WINAPI_EXPORT(K32, LeaveCriticalSection, 1) { cs_leave(ARG(0)); return 0; }
WINAPI_EXPORT(K32, TryEnterCriticalSection, 1)
{
    uint32_t cs = ARG(0), tid = void_thread_id(), owner = MEM32(cs + 12);
    if (owner && owner != tid) return 0;
    cs_enter(cs);
    return 1;
}

/* Interlocked operations run under the machine lock: plain arithmetic is
 * already atomic with respect to every other guest thread. */
WINAPI_EXPORT(K32, InterlockedIncrement, 1) { return ++MEM32(ARG(0)); }
WINAPI_EXPORT(K32, InterlockedDecrement, 1) { return --MEM32(ARG(0)); }
WINAPI_EXPORT(K32, InterlockedExchange, 2) { uint32_t old = MEM32(ARG(0)); MEM32(ARG(0)) = ARG(1); return old; }
WINAPI_EXPORT(K32, InterlockedExchangeAdd, 2) { uint32_t old = MEM32(ARG(0)); MEM32(ARG(0)) = old + ARG(1); return old; }
WINAPI_EXPORT(K32, InterlockedCompareExchange, 3)
{
    uint32_t old = MEM32(ARG(0));
    if (old == ARG(2)) MEM32(ARG(0)) = ARG(1);
    return old;
}

/* Events, mutexes, semaphores. Names are accepted and ignored except for
 * the single-instance mutex the launcher creates, which is process-local. */
uint32_t void_event_create(int manual, int initial)
{
    void_object *o = void_object_new(VOID_OBJ_EVENT, 0);
    o->manual_reset = manual;
    o->signaled = initial;
    return void_handle_new(o);
}

typedef struct named_event {
    char *name;
    void_object *object;
    struct named_event *next;
} named_event;
static named_event *named_events;
static pthread_mutex_t event_names_lock = PTHREAD_MUTEX_INITIALIZER;

static void named_event_destroy(void_object *object)
{
    named_event *entry = object->data;
    pthread_mutex_lock(&event_names_lock);
    named_event **link = &named_events;
    while (*link && *link != entry) link = &(*link)->next;
    if (*link) *link = entry->next;
    pthread_mutex_unlock(&event_names_lock);
    free(entry->name); free(entry);
}

static char *event_name(uint32_t address, int wide, uint32_t *error)
{
    *error = 0;
    if (!address) return NULL;
    unsigned width = wide ? 2 : 1;
    for (uint32_t i = 0; i <= 32767; ++i) {
        uint64_t at = (uint64_t)address + (uint64_t)i * width;
        if (at + width > 0x100000000ull || !void_vm_readable((uint32_t)at, width)) { *error = 998; return NULL; }
        if (wide ? !MEM16((uint32_t)at) : !MEM8((uint32_t)at)) {
            char *name = wide ? void_wstr_utf8(address) : void_astr_utf8(address);
            if (!name) { *error = ERROR_NOT_ENOUGH_MEMORY_; return NULL; }
            /* Local\\X and X identify the same virtual session object. */
            if (!strncmp(name, "Local\\", 6)) memmove(name, name + 6, strlen(name + 6) + 1);
            return name;
        }
    }
    *error = 206; return NULL;
}

static uint32_t event_named_api(int wide, int create)
{
    uint32_t previous_error = void_get_last_error();
    uint32_t error, access = create ? 0x1F0003u : ARG(0);
    char *name = event_name(ARG(create ? 3 : 2), wide, &error);
    if (error) { void_set_last_error(error); return 0; }
    if (!name || !*name) {
        int null_name = !name;
        free(name);
        if (!create) { void_set_last_error(null_name ? ERROR_INVALID_PARAMETER_ : ERROR_INVALID_HANDLE_); return 0; }
        uint32_t event = void_event_create(ARG(1) != 0, ARG(2) != 0);
        void_set_last_error(0); return event;
    }
    if (access == 0x02000000u || access == 0x10000000u) access = 0x1F0003u;
    if (access & ~0x1F0003u) { free(name); void_set_last_error(ERROR_ACCESS_DENIED_); return 0; }
    /* shortcut: This namespace contains events owned by this process only.
     * Cross-type collisions and external/global IPC are not modeled; add a
     * shared namespace only when an actual consumer requires those objects. */
    pthread_mutex_lock(&event_names_lock);
    void_object *object = NULL;
    for (named_event *entry = named_events; entry; entry = entry->next) {
        if (strcmp(entry->name, name)) continue;
        pthread_mutex_lock(&handle_lock);
        if (entry->object->refs > 0) { object = entry->object; ++object->refs; }
        pthread_mutex_unlock(&handle_lock);
        if (object) break;
    }
    uint32_t handle;
    if (object) {
        pthread_mutex_unlock(&event_names_lock);
        free(name); handle = void_handle_new(object);
        error = create ? 183u : previous_error; /* ERROR_ALREADY_EXISTS; Open preserves LastError. */
    } else if (!create) {
        pthread_mutex_unlock(&event_names_lock); free(name);
        void_set_last_error(ERROR_FILE_NOT_FOUND_); return 0;
    } else {
        handle = void_event_create(ARG(1) != 0, ARG(2) != 0);
        object = void_handle_get(handle, VOID_OBJ_EVENT);
        named_event *entry = calloc(1, sizeof *entry);
        if (!entry) void_fatal("named event allocation failed");
        entry->name = name; entry->object = object; entry->next = named_events;
        named_events = entry; object->data = entry; object->destroy = named_event_destroy;
        pthread_mutex_unlock(&event_names_lock); error = 0;
    }
    pthread_mutex_lock(&handle_lock);
    handle_access[handle_index(handle)] = access;
    pthread_mutex_unlock(&handle_lock);
    void_set_last_error(error); return handle;
}
WINAPI_EXPORT(K32, CreateEventA, 4) { return event_named_api(0, 1); }
WINAPI_EXPORT(K32, CreateEventW, 4) { return event_named_api(1, 1); }
WINAPI_EXPORT(K32, OpenEventA, 3) { return event_named_api(0, 0); }
WINAPI_EXPORT(K32, OpenEventW, 3) { return event_named_api(1, 0); }

uint32_t void_event_op(uint32_t h, int op)
{
    void_object *o = void_handle_get(h, VOID_OBJ_EVENT);
    if (!o) { void_set_last_error(ERROR_INVALID_HANDLE_); return 0; }
    if (!event_handle_allows(h, 2)) { void_set_last_error(ERROR_ACCESS_DENIED_); return 0; }
    pthread_mutex_lock(&wait_lock);
    if (op == 1) { o->signaled = 1; pthread_cond_broadcast(&wait_cond); }
    else if (op == 0) o->signaled = 0;
    else { o->signaled = 1; pthread_cond_broadcast(&wait_cond); }
    pthread_mutex_unlock(&wait_lock);
    if (op == 2) {
        /* PulseEvent: release current waiters, then reset. */
        void_blocking_begin();
        sched_yield();
        void_blocking_end();
        pthread_mutex_lock(&wait_lock);
        o->signaled = 0;
        pthread_mutex_unlock(&wait_lock);
    }
    return 1;
}

WINAPI_EXPORT(K32, SetEvent, 1) { return void_event_op(ARG(0), 1); }
WINAPI_EXPORT(K32, ResetEvent, 1) { return void_event_op(ARG(0), 0); }
WINAPI_EXPORT(K32, PulseEvent, 1) { return void_event_op(ARG(0), 2); }

static uint32_t create_mutex(int initial_owner)
{
    void_object *o = void_object_new(VOID_OBJ_MUTEX, 0);
    if (initial_owner) { o->owner = void_thread_id(); o->recursion = 1; }
    void_set_last_error(0);
    return void_handle_new(o);
}

WINAPI_EXPORT(K32, CreateMutexA, 3) { return create_mutex(ARG(1) != 0); }
WINAPI_EXPORT(K32, CreateMutexW, 3) { return create_mutex(ARG(1) != 0); }
WINAPI_EXPORT(K32, ReleaseMutex, 1)
{
    void_object *o = void_handle_get(ARG(0), VOID_OBJ_MUTEX);
    if (!o) { void_set_last_error(ERROR_INVALID_HANDLE_); return 0; }
    pthread_mutex_lock(&wait_lock);
    if (o->owner != void_thread_id()) { pthread_mutex_unlock(&wait_lock); void_set_last_error(ERROR_NOT_OWNER_); return 0; }
    if (--o->recursion == 0) { o->owner = 0; pthread_cond_broadcast(&wait_cond); }
    pthread_mutex_unlock(&wait_lock);
    return 1;
}

static uint32_t create_semaphore(int initial, int maximum)
{
    void_object *o = void_object_new(VOID_OBJ_SEMAPHORE, 0);
    o->count = initial;
    o->max_count = maximum;
    return void_handle_new(o);
}

WINAPI_EXPORT(K32, CreateSemaphoreA, 4) { return create_semaphore((int)ARG(1), (int)ARG(2)); }
WINAPI_EXPORT(K32, CreateSemaphoreW, 4) { return create_semaphore((int)ARG(1), (int)ARG(2)); }
WINAPI_EXPORT(K32, ReleaseSemaphore, 3)
{
    void_object *o = void_handle_get(ARG(0), VOID_OBJ_SEMAPHORE);
    if (!o) { void_set_last_error(ERROR_INVALID_HANDLE_); return 0; }
    pthread_mutex_lock(&wait_lock);
    int previous = o->count;
    if ((int)ARG(1) <= 0 || previous + (int)ARG(1) > o->max_count) {
        pthread_mutex_unlock(&wait_lock);
        void_set_last_error(0x12Au);  /* ERROR_TOO_MANY_POSTS */
        return 0;
    }
    o->count += (int)ARG(1);
    pthread_cond_broadcast(&wait_cond);
    pthread_mutex_unlock(&wait_lock);
    if (ARG(2)) MEM32(ARG(2)) = (uint32_t)previous;
    return 1;
}

WINAPI_EXPORT(K32, WaitForSingleObject, 2)
{
    uint32_t h = ARG(0);
    return void_wait(1, &h, 0, ARG(1));
}

WINAPI_EXPORT(K32, WaitForSingleObjectEx, 3)
{
    uint32_t h = ARG(0);
    return void_wait(1, &h, 0, ARG(1));
}

WINAPI_EXPORT(K32, WaitForMultipleObjects, 4)
{
    uint32_t count = ARG(0), list[64];
    if (!count || count > 64) { void_set_last_error(ERROR_INVALID_PARAMETER_); return WAIT_FAILED_; }
    for (uint32_t i = 0; i < count; ++i) list[i] = MEM32(ARG(1) + 4 * i);
    return void_wait((int)count, list, ARG(2) != 0, ARG(3));
}

static void sleep_ms(uint32_t ms)
{
    if (!ms) {
        if (machine_contended()) yield_hook();
        else sched_yield();
        return;
    }
    void_blocking_begin();
    struct timespec ts = { (time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L };
    while (nanosleep(&ts, &ts) && errno == EINTR) {}
    void_blocking_end();
}

WINAPI_EXPORT(K32, Sleep, 1) { sleep_ms(ARG(0)); return 0; }
WINAPI_EXPORT(K32, SleepEx, 2) { sleep_ms(ARG(0)); return 0; }
WINAPI_EXPORT(K32, SwitchToThread, 0) { sleep_ms(0); return 1; }

/* ---------------------------------------------------------------- threads */
static void thread_object_destroy(void_object *o) { (void)o; }

/* Every guest thread waits while another holds the machine, so a holder on a
 * little core stretches everyone's time: on the Helio G90T the Sound.dll
 * stream thread decoded Vorbis on an A55 (cpu_capacity 435 against the A76's
 * 1024) while the main thread waited for the machine. Guest threads run on
 * the biggest cores (cpu_capacity, else the highest maximum frequency).
 * Host threads may inherit their creator's mask; this code does not restore
 * a default mask for the mixer or workers created inside a driver.
 * VOID_BIG_CORES=0 turns this off. */
static cpu_set_t big_cores;
static int big_cores_count;
static pthread_once_t big_cores_once = PTHREAD_ONCE_INIT;
static cpu_set_t native_worker_original_mask;
static int native_worker_original_valid;

static const char *guest_core_policy = "off";
static int guest_pin_every;
/* All mutable process policy is guarded here; acquisitions read a TLS snapshot.
 * Initial/lifecycle pins and intentional offloads are not scheduler fights. */
static pthread_mutex_t core_policy_lock = PTHREAD_MUTEX_INITIALIZER;
static port_core_fight guest_fights;
static port_core_cpu core_hardware[CPU_SETSIZE], core_dynamic[CPU_SETSIZE];
static int core_fight_enabled, core_pool_forced, core_cpu_count;
static uint64_t core_maintenance_at, core_summary_at, core_pool_moved, core_probe_at;
static unsigned core_putbacks, core_acquires, core_pin_failures;
static int core_pin_abandoned;
static __thread unsigned t_pin_failure_streak;
static __thread cpu_set_t t_affinity_observed;
static __thread int t_affinity_observed_valid;
static __thread cpu_set_t t_guest_cores;
static __thread int t_affinity_expected;
static void core_maintenance(uint64_t now, int learn);
static void core_worker_start(void);
static int core_apply_locked(void);

static unsigned affinity_epoch = 1;
static __thread unsigned t_affinity_epoch, t_affinity_acquires;

void void_guest_affinity_refresh(void)
{
    __atomic_add_fetch(&affinity_epoch, 1, __ATOMIC_RELAXED);
}

static void core_pin_guest_thread(void);

static long cpu_value(int cpu, const char *name)
{
    char path[96];
    snprintf(path, sizeof path, "/sys/devices/system/cpu/cpu%d/%s", cpu, name);
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    long value = -1;
    if (fscanf(f, "%ld", &value) != 1) value = -1;
    fclose(f);
    return value;
}

static void big_cores_init(void)
{
    /* Capture Android's allowed mask before the first guest pin. Native
     * audio/driver pthreads otherwise inherit the guest's single prime core. */
    native_worker_original_valid = sched_getaffinity(0, sizeof native_worker_original_mask,
                                                    &native_worker_original_mask) == 0;
    /* Launcher option core_fight (port.json; the shared launcher's defaultWhen makes it auto on HyperOS),
     * with the QA switches of perf-flags.env on top (cores.h). */
    const char *option = getenv("PORT_OPTION_CORE_FIGHT");
    const char *source = getenv("PORT_OPTION_SOURCE_CORE_FIGHT");
    const char *fight = getenv("VOID_GUEST_CORE_FIGHT");
    const char *force = getenv("VOID_GUEST_CORE_POOL");
    core_fight_enabled = port_core_fight_mode(option, fight, force, &core_pool_forced);
    void_log("[cores] core_fight=%s (source: %s) detection=%d forced=%d%s%s%s%s",
             option && *option ? option : "unset", source && *source ? source : "none",
             core_fight_enabled, core_pool_forced,
             fight ? " qa VOID_GUEST_CORE_FIGHT=" : "", fight ? fight : "",
             force ? " qa VOID_GUEST_CORE_POOL=" : "", force ? force : "");
    const char *every = getenv("VOID_GUEST_PIN_EVERY");
    guest_pin_every = every && *every == '1';
    const char *env = getenv("VOID_BIG_CORES");
    if (env && *env == '0') return;
    long value[CPU_SETSIZE];
    int cpus = 0, use_capacity = cpu_value(0, "cpu_capacity") > 0;
    for (; cpus < CPU_SETSIZE; ++cpus) {
        value[cpus] = use_capacity ? cpu_value(cpus, "cpu_capacity") : cpu_value(cpus, "cpufreq/cpuinfo_max_freq");
        if (value[cpus] <= 0) break;
    }
    long best = 0, worst = 0;
    for (int i = 0; i < cpus; ++i) {
        if (value[i] > best) best = value[i];
        if (!worst || value[i] < worst) worst = value[i];
    }
    if (cpus < 2 || best == worst) return;       /* homogeneous or unknown: leave the scheduler alone */
    CPU_ZERO(&big_cores);
    for (int i = 0; i < cpus; ++i) if (value[i] == best) { CPU_SET(i, &big_cores); ++big_cores_count; }
    guest_core_policy = "prime";
    if (core_fight_enabled) {
        core_cpu_count = cpus;
        for (int i = 0; i < cpus; ++i) {
            core_hardware[i].capacity = cpu_value(i, "cpu_capacity");
            core_hardware[i].max_freq = cpu_value(i, "cpufreq/cpuinfo_max_freq");
            core_dynamic[i] = core_hardware[i];
            core_dynamic[i].scaling_max_freq = cpu_value(i, "cpufreq/scaling_max_freq");
            core_dynamic[i].online = cpu_value(i, "online") != 0;
        }
    }
    char list[64] = "";
    for (int i = 0, n = 0; i < cpus && n < 56; ++i)
        if (CPU_ISSET(i, &big_cores)) n += snprintf(list + n, sizeof list - (size_t)n, "%s%d", n ? "," : "", i);
    void_log("[void] guest threads run on cpus %s (%s %ld; others %ld)", list,
        use_capacity ? "capacity" : "max frequency", best, worst);
}

/* Slow path only: sysfs is never read on a healthy acquisition. */
static void core_mask_text(const cpu_set_t *mask, char *out, size_t size)
{
    size_t n = 0;
    out[0] = 0;
    for (int i = 0; i < core_cpu_count && n + 16 < size; ++i)
        if (CPU_ISSET(i, mask)) n += snprintf(out + n, size - n, "%s%d", n ? "," : "", i);
}

/* Called under core_policy_lock, including by the first guest pin. */
static void core_maintenance(uint64_t now, int learn)
{
    if (!core_pin_abandoned && (learn || (core_fight_enabled && guest_fights.sticky && now >= core_maintenance_at))) {
        const port_core_cpu *table = core_dynamic;
        unsigned char selected[CPU_SETSIZE];
        if (learn) core_worker_start();
        cpu_set_t pool;
        CPU_ZERO(&pool);
        int offline = 0;
        size_t count = port_core_pool_select(table, (size_t)core_cpu_count, selected);
        for (int i = 0; i < core_cpu_count; ++i) {
            if (selected[i]) CPU_SET(i, &pool);
            if (CPU_ISSET(i, &big_cores) && !table[i].online) offline = 1;
        }
        if (learn || (count && !CPU_EQUAL(&pool, &big_cores) &&
                      (offline || now - core_pool_moved >= PORT_CORE_POOL_PAUSE_NS))) {
            char old[256], next[256], clocks[1024] = "";
            core_mask_text(&big_cores, old, sizeof old);
            core_mask_text(count ? &pool : &big_cores, next, sizeof next);
            for (int i = 0, n = 0; i < core_cpu_count && n + 48 < (int)sizeof clocks; ++i)
                n += snprintf(clocks + n, sizeof clocks - (size_t)n, "%s%d:%ldMHz%s", i ? "," : "", i,
                    (table[i].scaling_max_freq > 0 ? table[i].scaling_max_freq : table[i].max_freq) / 1000,
                    table[i].online ? "" : "(offline)");
            if (count) {
                big_cores = pool;
                guest_core_policy = "fast-pool";
                core_pool_moved = now;
                __atomic_add_fetch(&affinity_epoch, 1, __ATOMIC_RELAXED);
            }
            void_log("[cores] %s: put-backs=%u window=10s %s -> %s; %s; %s",
                learn ? "fight" : "pool", learn && !core_pool_forced ? PORT_CORE_FIGHT_LIMIT : 0,
                old, next, clocks, core_pool_forced ? "forced" : (count ? "sticky fast-pool" : "empty pool; retaining mask"));
        }
    }
    if (now >= core_summary_at) {
        char list[256];
        core_mask_text(&big_cores, list, sizeof list);
        double interval = core_summary_at ?
            (double)(now - (core_summary_at - UINT64_C(60000000000))) / 1e9 : 0.0;
        void_log("[cores] summary: %s put-backs=%u put-backs/min=%.1f acquisitions=%u interval=%.1fs policy=%s cores=%s learned=%d pin-failures=%u",
            core_fight_enabled ? "enabled" : "disabled", core_putbacks, interval > 0 ? 60.0 * core_putbacks / interval : 0.0, __atomic_exchange_n(&core_acquires, 0, __ATOMIC_RELAXED),
            interval,
            guest_core_policy, list, guest_fights.sticky, core_pin_failures);
        core_pin_failures = 0;
        core_putbacks = 0;
        core_summary_at = now + UINT64_C(60000000000);
    }
    __atomic_store_n(&core_maintenance_at, now +
        (guest_fights.sticky ? UINT64_C(1000000000) : UINT64_C(60000000000)), __ATOMIC_RELAXED);
}

/* Only the monitor does recurring sysfs I/O; no files are read with policy lock held. */
static void core_refresh_once(void)
{
    port_core_cpu table[CPU_SETSIZE];
    for (int i = 0; i < core_cpu_count; ++i) {
        table[i] = core_hardware[i];
        table[i].scaling_max_freq = cpu_value(i, "cpufreq/scaling_max_freq");
        table[i].online = cpu_value(i, "online") != 0;
    }
    pthread_mutex_lock(&core_policy_lock);
    memcpy(core_dynamic, table, sizeof(port_core_cpu) * (size_t)core_cpu_count);
    core_maintenance(now_ns(), 0);
    pthread_mutex_unlock(&core_policy_lock);
}

static void *core_worker(void *unused)
{
    (void)unused;
    if (native_worker_original_valid)
        sched_setaffinity(0, sizeof native_worker_original_mask, &native_worker_original_mask);
    do {
        core_refresh_once();
        struct timespec delay = {1, 0};
        while (nanosleep(&delay, &delay) && errno == EINTR) {}
    } while (!__atomic_load_n(&core_pin_abandoned, __ATOMIC_RELAXED));
    return NULL;
}

/* Called under the policy lock, once after learning; healthy runs create no monitor. */
static void core_worker_start(void)
{
    static int started;
    if (!started) {
        pthread_t thread;
        int error = pthread_create(&thread, NULL, core_worker, NULL);
        started = 1; /* A failed creation must not turn into a hot-path retry loop. */
        if (!error) pthread_detach(thread);
        else void_log("[cores] monitor unavailable: %s; retaining cached pool", strerror(error));
    }
}

static void core_abandon_locked(void)
{
    if (core_pin_abandoned) return;
    __atomic_store_n(&core_pin_abandoned, 1, __ATOMIC_RELAXED);
    guest_core_policy = "android-fallback";
    if (native_worker_original_valid) big_cores = native_worker_original_mask;
    __atomic_add_fetch(&affinity_epoch, 1, __ATOMIC_RELAXED);
    void_log("[cores] fallback: pool pin failed; restoring captured Android mask once, then no periodic pin");
}

/* Remember the kernel's accepted mask, including stable cpuset/offline clipping. */
static int core_apply_locked(void)
{
    int result = core_pin_abandoned && !native_worker_original_valid ? 0 :
        sched_setaffinity(0, sizeof big_cores, &big_cores);
    if (result) {
        ++core_pin_failures;
        if (!t_pin_failure_streak++) void_log("[cores] pin failed: %s; observing failure streak", strerror(errno));
        t_affinity_observed_valid = 0;
    } else {
        t_pin_failure_streak = 0;
        t_affinity_observed_valid = !sched_getaffinity(0, sizeof t_affinity_observed, &t_affinity_observed);
    }
    /* A rejected mask is still an observed policy: continue probing, not silently disarm. */
    t_affinity_expected = 1;
    t_guest_cores = big_cores;
    t_affinity_epoch = __atomic_load_n(&affinity_epoch, __ATOMIC_RELAXED);
    return result;
}

static void core_pin_guest_thread(void)
{
    pthread_once(&big_cores_once, big_cores_init);
    if (!big_cores_count) return;
    unsigned epoch = __atomic_load_n(&affinity_epoch, __ATOMIC_RELAXED);
    int current = t_affinity_epoch == epoch;
    int established = t_affinity_expected && current;
    uint64_t now = now_ns();
    int cpu = -1;
    /* Unlike glibc's rseq path, bionic sched_getcpu calls __getcpu (a syscall).
     * Sample at up to 100 Hz across all guest threads, independent of acquisition
     * rate: up to 1000 observations/10 s, enough for the 30 put-back threshold.
     * The ordinary acquisition only reads the vDSO clock and a relaxed atomic. */
    if (core_fight_enabled && established && !__atomic_load_n(&core_pin_abandoned, __ATOMIC_RELAXED)) {
        uint64_t probe = __atomic_load_n(&core_probe_at, __ATOMIC_RELAXED);
        if (now >= probe && __atomic_compare_exchange_n(&core_probe_at, &probe,
                now + UINT64_C(10000000), 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) cpu = sched_getcpu();
    }
    int outside = cpu >= 0 && cpu < CPU_SETSIZE && !CPU_ISSET(cpu, &t_guest_cores);
    int periodic = guest_pin_every || (t_affinity_epoch == epoch && !(++t_affinity_acquires & 255u));
    __atomic_add_fetch(&core_acquires, 1, __ATOMIC_RELAXED);
    int due = now >= __atomic_load_n(&core_maintenance_at, __ATOMIC_RELAXED);
    if (current && ((!due && __atomic_load_n(&core_pin_abandoned, __ATOMIC_RELAXED)) || (!outside && !periodic && !due))) return;
    pthread_mutex_lock(&core_policy_lock);
    epoch = __atomic_load_n(&affinity_epoch, __ATOMIC_RELAXED);
    current = t_affinity_epoch == epoch;
    established = t_affinity_expected && current;
    if (core_pin_abandoned) {
        if (!current) core_apply_locked();
        if (due) core_maintenance(now, 0);
        pthread_mutex_unlock(&core_policy_lock);
        return;
    }
    int changed = 0;
    /* BioShock's safety-net cadence: inspect the mask before overwriting it.
     * Outside-CPU checks need no affinity syscall on the ordinary fast path. */
    if (core_fight_enabled && established && periodic && !outside) {
        cpu_set_t actual;
        if (!sched_getaffinity(0, sizeof actual, &actual)) {
            changed = t_affinity_observed_valid && !CPU_EQUAL(&actual, &t_affinity_observed);
            t_affinity_observed = actual;
            t_affinity_observed_valid = 1;
        }
    }
    int learn = core_pool_forced && !guest_fights.sticky;
    if (learn) guest_fights.sticky = 1;
    if (learn || now >= core_maintenance_at) core_maintenance(now, learn);
    epoch = __atomic_load_n(&affinity_epoch, __ATOMIC_RELAXED);
    if (!current || outside || periodic || t_affinity_epoch != epoch) {
        int result = core_apply_locked();
        if (core_fight_enabled && (result || (established && (outside || changed)))) {
            if (!result) ++core_putbacks;
            if (!guest_fights.sticky && port_core_fight_note(&guest_fights, now)) {
                core_maintenance(now, 1);
                result = core_apply_locked();
            }
            if (result && guest_fights.sticky) {
                core_abandon_locked();
                core_apply_locked();
            }
        }
    }
    pthread_mutex_unlock(&core_policy_lock);
}

static void pin_guest_thread(void)
{
    pthread_once(&big_cores_once, big_cores_init);
    if (core_fight_enabled) core_pin_guest_thread();
    else if (big_cores_count) sched_setaffinity(0, sizeof big_cores, &big_cores);
}

/* machine_acquire and yield_hook run on every blocking call (Sleep, query
 * waits): a sched_setaffinity each time cost ~1% of the game thread. But
 * Android widens the mask far more often than on lifecycle changes (Pixel 10a:
 * the game thread sat on CPUs 4-6 in 1/3 of samples with a once-a-second
 * re-pin, 20.5 fps instead of 42.5). So re-pin at once whenever the thread is
 * found off the pinned tier (sched_getcpu is cheap), and otherwise at most
 * once a second in case the mask was widened while it stayed on the tier.
 * The optional HyperOS policy uses BioShock's sampled checks and learned pool. */
static void repin_guest_thread(void)
{
    static __thread uint64_t pinned_ns;
    pthread_once(&big_cores_once, big_cores_init);
    if (core_fight_enabled) { core_pin_guest_thread(); return; }
    if (!big_cores_count) return;
    uint64_t now = now_ns();
    int cpu = sched_getcpu();
    if (pinned_ns && cpu >= 0 && cpu < CPU_SETSIZE && CPU_ISSET(cpu, &big_cores)
        && now - pinned_ns < 1000000000ull) return;
    pinned_ns = now;
    sched_setaffinity(0, sizeof big_cores, &big_cores);
}

enum { NATIVE_AFFINITY_SCOPES = 16 };
static __thread cpu_set_t native_affinity_saved[NATIVE_AFFINITY_SCOPES];
static __thread unsigned char native_affinity_valid[NATIVE_AFFINITY_SCOPES];
static __thread unsigned native_affinity_depth;

/* Private creation-only scope. Existing guest threads retain their policy;
 * newly created native workers may use Android's original allowed CPUs. */
void void_native_worker_affinity_begin(void)
{
    int saved_errno = errno;
    pthread_once(&big_cores_once, big_cores_init);
    unsigned slot = native_affinity_depth++;
    if (slot < NATIVE_AFFINITY_SCOPES) {
        native_affinity_valid[slot] = native_worker_original_valid &&
            sched_getaffinity(0, sizeof native_affinity_saved[slot], &native_affinity_saved[slot]) == 0;
        /* Never expand a mask that cannot subsequently be restored. */
        if (native_affinity_valid[slot])
            (void)sched_setaffinity(0, sizeof native_worker_original_mask, &native_worker_original_mask);
    }
    errno = saved_errno;
}

void void_native_worker_affinity_end(void)
{
    int saved_errno = errno;
    if (native_affinity_depth) {
        unsigned slot = --native_affinity_depth;
        if (slot < NATIVE_AFFINITY_SCOPES && native_affinity_valid[slot]) {
            if (sched_setaffinity(0, sizeof native_affinity_saved[slot], &native_affinity_saved[slot]))
                void_log("[void] native creation affinity restore failed: %s", strerror(errno));
            native_affinity_valid[slot] = 0;
        }
    }
    errno = saved_errno;
}

/* Native worker entry only, before its user function. Lazy driver workers
 * may be born after a creation scope has ended; they need a permanent reset
 * on their own thread, with no scope stack and no parent-affinity change. */
int void_native_worker_affinity_apply(void)
{
    int saved_errno = errno, result = 0;
    pthread_once(&big_cores_once, big_cores_init);
    if (t_self && t_self->depth > 0)
        void_log("[void] refused native-worker affinity reset on a guest machine holder");
    else if (!native_worker_original_valid)
        void_log("[void] native-worker original Android affinity is unavailable");
    else if (sched_setaffinity(0, sizeof native_worker_original_mask, &native_worker_original_mask))
        void_log("[void] native-worker affinity reset failed: %s", strerror(errno));
    else {
        cpu_set_t actual;
        static __thread int mismatch_logged;
        int read_error = sched_getaffinity(0, sizeof actual, &actual);
        if (read_error || !CPU_EQUAL(&actual, &native_worker_original_mask)) {
            /* OEM cpusets may silently clip a successful affinity request.
             * Observe once per worker; never fight the scheduler in a loop. */
            if (!mismatch_logged) {
                void_log("[cores] native-worker affinity readback %s",
                         read_error ? "failed" : "mismatch (Android clipped mask)");
                mismatch_logged = 1;
            }
        } else result = 1;
    }
    errno = saved_errno;
    return result;
}

static void *thread_main(void *arg)
{
    void_thread *t = (void_thread *)arg;
    t_self = t;
    pin_guest_thread();
    if (t->suspended) {
        pthread_mutex_lock(&wait_lock);
        while (t->suspended) pthread_cond_wait(&wait_cond, &wait_lock);
        pthread_mutex_unlock(&wait_lock);
    }
    void_machine_enter();
    if (!setjmp(t->exit_jb)) {
        t->exit_armed = 1;
        uint32_t args[1] = { t->param };
        g_esp = t->stack_hi - 0x100;
        g_fs_base = t->tib;
        tls_thread_callbacks(2);            /* DLL_THREAD_ATTACH */
        t->exit_code = void_call_guest(t->start, 1, args, 2);
    }
    t->exit_armed = 0;
    g_esp = t->stack_hi - 0x100;
    g_fs_base = t->tib;
    tls_thread_callbacks(3);                /* DLL_THREAD_DETACH, including ExitThread */
    VLOG("[void] guest thread %u exits with %u", t->id, t->exit_code);
    void_machine_leave();
    pthread_mutex_lock(&wait_lock);
    t->object->signaled = 1;
    t->object->count = (int)t->exit_code;
    pthread_cond_broadcast(&wait_cond);
    pthread_mutex_unlock(&wait_lock);
    void_object_release(t->object);
    return NULL;
}

WINAPI_EXPORT(K32, CreateThread, 6)
{
    uint32_t stack = ARG(1), start = ARG(2), param = ARG(3), flags = ARG(4), tid_out = ARG(5);
    void_thread *t = thread_new((flags & 0x10000u) ? stack : (stack > GUEST_STACK_DEFAULT ? stack : 0));
    t->start = start;
    t->param = param;
    t->guest_owned = 1;
    t->suspended = (flags & 4u) != 0;     /* CREATE_SUSPENDED */
    t->object = void_object_new(VOID_OBJ_THREAD, 0);
    t->object->data = t;
    t->object->destroy = thread_object_destroy;
    t->object->refs = 2;                  /* the handle and the running thread */
    uint32_t handle = void_handle_new(t->object);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, HOST_STACK_SIZE);
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t->pt, &attr, thread_main, t)) {
        pthread_attr_destroy(&attr);
        void_handle_close(handle);
        void_set_last_error(ERROR_NOT_ENOUGH_MEMORY_);
        return 0;
    }
    pthread_attr_destroy(&attr);
    if (tid_out) MEM32(tid_out) = t->id;
    VLOG("[void] CreateThread start=%08X param=%08X id=%u handle=%08X%s", start, param, t->id, handle,
        t->suspended ? " suspended" : "");
    return handle;
}

WINAPI_EXPORT(K32, ResumeThread, 1)
{
    void_object *o = void_handle_get(ARG(0), VOID_OBJ_THREAD);
    if (!o || !o->data) return 0xFFFFFFFFu;
    void_thread *t = (void_thread *)o->data;
    pthread_mutex_lock(&wait_lock);
    uint32_t previous = (uint32_t)t->suspended;
    t->suspended = 0;
    pthread_cond_broadcast(&wait_cond);
    pthread_mutex_unlock(&wait_lock);
    return previous;
}

RAW_EXPORT(K32, ExitThread)
{
    void_thread *t = void_thread_self();
    t->exit_code = ARG(0);
    if (!t->exit_armed) void_fatal("ExitThread on a thread without a guest root frame");
    void_eh_reset_thread();
    longjmp(t->exit_jb, 1);
}

WINAPI_EXPORT(K32, GetExitCodeThread, 2)
{
    void_object *o = void_handle_get(ARG(0), VOID_OBJ_THREAD);
    if (!o) { void_set_last_error(ERROR_INVALID_HANDLE_); return 0; }
    MEM32(ARG(1)) = o->signaled ? (uint32_t)o->count : 259u;   /* STILL_ACTIVE */
    return 1;
}

WINAPI_EXPORT(K32, TerminateThread, 2)
{
    void_log("[void] TerminateThread(%08X, %u) requested by %08X: unsupported, ignored", ARG(0), ARG(1), g_cur_func);
    return 0;
}

WINAPI_EXPORT(K32, GetThreadPriority, 1) { return 0; }
WINAPI_EXPORT(K32, SetThreadPriority, 2) { return 1; }
static int current_process_handle(uint32_t handle)
{
    return handle == 0xFFFFFFFFu || void_handle_get(handle, VOID_OBJ_PROCESS) != NULL;
}

WINAPI_EXPORT(K32, GetProcessAffinityMask, 3)
{
    if (!current_process_handle(ARG(0))) { void_set_last_error(ERROR_INVALID_HANDLE_); return 0; }
    if (!ARG(1) || !ARG(2) || !void_vm_writable(ARG(1), 4) || !void_vm_writable(ARG(2), 4)) {
        void_set_last_error(998); return 0;
    }
    pthread_once(&cpu_model_once, cpu_model_init);
    MEM32(ARG(1)) = guest_process_mask;
    MEM32(ARG(2)) = guest_system_mask;
    return 1;
}

WINAPI_EXPORT(K32, SetProcessAffinityMask, 2)
{
    uint32_t mask = ARG(1);
    if (!mask) { void_set_last_error(ERROR_INVALID_PARAMETER_); return 0; }
    if (!current_process_handle(ARG(0))) { void_set_last_error(ERROR_INVALID_HANDLE_); return 0; }
    pthread_once(&cpu_model_once, cpu_model_init);
    if (mask & ~guest_system_mask) { void_set_last_error(ERROR_INVALID_PARAMETER_); return 0; }
    pthread_mutex_lock(&threads_lock);
    guest_process_mask = mask;
    /* Native SetProcess resets every existing thread's mask, including when
     * the new process mask equals the previous value. New threads inherit it. */
    for (void_thread *thread = all_threads; thread; thread = thread->next_thread) {
        thread->affinity_mask = mask; select_virtual_cpu(thread);
    }
    pthread_mutex_unlock(&threads_lock);
    return 1;
}

WINAPI_EXPORT(K32, SetThreadAffinityMask, 2)
{
    void_object *object = void_handle_get(ARG(0), VOID_OBJ_THREAD);
    void_thread *thread = object ? object->data : NULL;
    if (!thread) { void_set_last_error(ERROR_INVALID_HANDLE_); return 0; }
    uint32_t mask = ARG(1);
    pthread_once(&cpu_model_once, cpu_model_init);
    if (!mask || (mask & ~guest_process_mask)) { void_set_last_error(ERROR_INVALID_PARAMETER_); return 0; }
    uint32_t previous = thread->affinity_mask;
    thread->affinity_mask = mask; select_virtual_cpu(thread);
    return previous;
}
WINAPI_EXPORT(K32, SetThreadIdealProcessor, 2) { return 0; }

WINAPI_EXPORT(K32, DuplicateHandle, 7)
{
    uint32_t source = ARG(1), target_out = ARG(3), options = ARG(6);
    uint32_t h;
    if (source == 0xFFFFFFFEu) {
        void_object *o = void_thread_self()->object;
        pthread_mutex_lock(&handle_lock);
        ++o->refs;
        pthread_mutex_unlock(&handle_lock);
        h = void_handle_new(o);
    } else if (source == 0xFFFFFFFFu) {
        void_object *o = void_object_new(VOID_OBJ_PROCESS, 0);
        h = void_handle_new(o);
    } else {
        h = void_handle_dup(source);
    }
    if (!h) { void_set_last_error(ERROR_INVALID_HANDLE_); return 0; }
    if (options & 1u) void_handle_close(source);   /* DUPLICATE_CLOSE_SOURCE */
    if (target_out) MEM32(target_out) = h;
    return 1;
}

WINAPI_EXPORT(K32, CloseHandle, 1)
{
    uint32_t h = ARG(0);
    if (h == 0xFFFFFFFEu || h == 0xFFFFFFFFu) return 1;
    if (!void_handle_close(h)) {
        void_set_last_error(ERROR_INVALID_HANDLE_);
        return 0;
    }
    return 1;
}

void void_threads_init(void)
{
    recomp_yield_hook = yield_hook;
}

/* The thread that runs the game's entry point. */
void void_thread_bind_main(void)
{
    void_thread *t = void_thread_self();
    (void)t;
}

void void_thread_exit_current_for_process(void) {}
