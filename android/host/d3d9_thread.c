/* The render thread of the GLES path of Direct3D 9. The game's thread records
 * what the GL side has to do as calls (a function and a copy of its arguments)
 * in a ring; one host thread that owns the EGL context runs them in order, at
 * most a frame behind. On a draw the game's thread pays for the state that
 * changed since the last one (d3d_rt_sync_state) and a few words; the GL
 * driver and our translation run beside it. Resource data travels by copy,
 * made on the game's thread when D3D hands it over (an Unlock, a draw's UP
 * data); buffers the render thread reads in guest memory are never written
 * under it (d3d9_resource.c). Whatever has to answer the game at once (a
 * read-back) waits for the thread to get there; query results are published
 * by it; repeated pending FLUSH probes park until publication or a timeout.
 *
 * Switch: VOID_RENDER_THREAD=0/1, else <data dir>/render-thread holding 0 or 1;
 * on by default. Off, every record runs at once on the game's thread through
 * the same code, in the same order.
 *
 * Shared by the D3D9 -> GLES bridges of this family: it knows d3d_state and
 * d3d_device of d3d9_internal.h and the host runtime (log, machine, data dir)
 * and nothing of the game. After The Sims 2 (the_sims_2/android/host). */
#define _GNU_SOURCE
#include "d3d9_internal.h"
#include "d3d9_thread.inc"
#include "rhi_trace.inc"
#include "rhi_context.h"
#include "rhi_constants.inc"
#include "rhi_commands.h"
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#ifdef __ANDROID__
#include <sys/system_properties.h>
#endif

int void_machine_is_owned(void) __attribute__((weak));

#define RING_BYTES (32u << 20)
#define BIG_BYTES (RING_BYTES / 8)      /* larger payloads go on the heap */

typedef struct {
    uint32_t size;                      /* the whole record, 16-aligned */
    uint32_t wrap;                      /* skip to the end of the ring */
    d3d_rt_fn fn;
} rec_t;

/* The two threads' positions sit on cache lines of their own: sharing one,
 * every record either side finished moved the line between the cores. The
 * game's thread publishes in batches and before any wait, and reads the
 * render thread's position only when the ring looks full. */
#define LINE __attribute__((aligned(128)))
#define PUBLISH_BYTES (64u << 10)
#define PUBLISH_RECORDS 48u
static uint8_t *ring;
static _Atomic uint64_t head LINE;      /* bytes published (game) */
static _Atomic uint64_t tail LINE;      /* bytes run (render) */
static _Atomic int render_sleeping LINE;
static _Atomic int game_sleeping LINE;
static _Atomic int query_sleeping LINE;
static _Atomic uint64_t game_wait_until;
static _Atomic int game_wait_frames;
static uint64_t written LINE;           /* game: bytes recorded */
static uint64_t tail_seen;              /* game: its last look at tail */
static uint32_t unpublished;            /* game: records since the last publish */
static uint64_t open_at;                /* game: the record d3d_rt_begin handed out */
static uint32_t open_size;
static void *open_big;
static uint32_t open_heap_bytes;
static uint64_t heap_written, heap_seen;
static _Atomic uint64_t heap_retired LINE;
static d3d_rt_fn open_fn;
static int threaded = -1;
/* userdata/rt-state-check: `sent` follows the patches and every sync compares it with the whole device state
 * (a piece a setter failed to mark would leave the mirror stale); read once by d3d_rt_start. */
static int state_check;
static pthread_t render_thread;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t to_render, to_game, to_query;
static pthread_once_t wait_once = PTHREAD_ONCE_INIT;
static _Atomic uint32_t frames_queued LINE;
/* The render thread is known by its thread pointer: a __thread variable of a dlopened library is read
 * through a TLS descriptor call, several per draw on the game's thread. Published once, before the
 * render thread runs a record; other threads compare it with their own, so a stale read cannot match. */
static _Atomic(void *) render_thread_pointer;
#define on_render (__builtin_thread_pointer() == atomic_load_explicit(&render_thread_pointer, memory_order_relaxed))
static __thread int executing;          /* inline mode: inside a record */
static int (*_Atomic idle_poll)(int idle);
/* Inline mode: each open call's arguments, a level per nested call. */
#define INLINE_DEPTH 8
static __thread uint8_t *inline_payload[INLINE_DEPTH];
static __thread size_t inline_cap[INLINE_DEPTH];
static __thread int inline_depth;
static __thread d3d_rt_fn inline_fn[INLINE_DEPTH];
static d3d_rt_stats_t stats;            /* the game's fields */
static _Atomic uint64_t render_busy_ns;

/* Read once before creating the consumer. Each site has one waiting thread;
 * atomic counters allow the game thread to take a race-free diagnostic snapshot. */
enum { WAKE_BYTES, WAKE_FRAME, WAKE_WORK, WAKE_GPU_IDLE, WAKE_QUERY, WAKE_SITES };
static int render_wakeup = 2, render_wakeup_stats;
static const char *const wake_names[] = { "bytes", "frame", "work", "gpu-idle", "query" };
typedef struct {
    _Atomic uint64_t waits, in_spin, parks, wakes, park_ns, max_park_ns, spin_ns, signaled_ns;
    _Atomic uint32_t budget_ns;
    int near_votes, long_votes;           /* only this site's waiter writes */
} __attribute__((aligned(128))) wake_site;
static wake_site wake_sites[WAKE_SITES] = {
    { .budget_ns = 30000 }, { .budget_ns = 30000 }, { .budget_ns = 30000 },
    { .budget_ns = 30000 }, { .budget_ns = 30000 }
};
static _Atomic uint64_t wake_frames, render_batch_start_ns;
static _Atomic int render_gpu_pending, render_blocked, game_blocked;

static inline void cpu_relax(void)
{
#if defined(__aarch64__)
    __asm__ volatile("yield" ::: "memory");
#elif defined(__i386__) || defined(__x86_64__)
    /* Legacy used an empty relax on non-ARM hosts. */
    if (render_wakeup == 2) __asm__ volatile("pause" ::: "memory");
#endif
}

static int wake_setting(const char *name, int fallback, int maximum)
{
    char path[1100];
    snprintf(path, sizeof path, "%s/%s", void_data_dir(), name);
    FILE *f = fopen(path, "r");
    if (!f) return fallback;
    int value;
    int valid = fscanf(f, "%d", &value) == 1 && value >= 0 && value <= maximum;
    fclose(f);
    return valid ? value : fallback;
}

static void wake_log(void)
{
    if (!render_wakeup_stats) return;
    uint64_t frames = atomic_load_explicit(&wake_frames, memory_order_relaxed);
    for (unsigned i = 0; i < WAKE_SITES; ++i) {
        wake_site *s = &wake_sites[i];
        uint64_t wakes = atomic_load(&s->wakes);
        void_log("[rt-wakeup] mode=%d site=%s waits=%llu spin-hit=%llu parks=%llu wakes=%llu "
                 "signal-wake-mean-ns=%llu signal-wake-max-ns=%llu spin-ns/frame=%llu budget-ns=%u frames=%llu",
                 render_wakeup, wake_names[i], (unsigned long long)atomic_load(&s->waits),
                 (unsigned long long)atomic_load(&s->in_spin), (unsigned long long)atomic_load(&s->parks),
                 (unsigned long long)wakes, (unsigned long long)(wakes ? atomic_load(&s->park_ns) / wakes : 0),
                 (unsigned long long)atomic_load(&s->max_park_ns),
                 (unsigned long long)(frames ? atomic_load(&s->spin_ns) / frames : 0),
                 atomic_load(&s->budget_ns), (unsigned long long)frames);
    }
}

/* Four nearby completions grow the budget 25%; four long waits shrink it.
 * Use signal time when available, so scheduler latency does not train a spin
 * budget upwards. Timeouts count as long waits, never as nearby completions. */
static void wake_adapt(unsigned site, uint64_t duration, int completed)
{
    if (render_wakeup != 2) return;
    wake_site *s = &wake_sites[site];
    uint32_t budget = atomic_load_explicit(&s->budget_ns, memory_order_relaxed);
    if (completed && duration >= budget * 3u / 4u && duration <= budget * 2u) {
        s->long_votes = 0;
        if (++s->near_votes == 4) {
            budget += budget / 4u;
            if (budget > 100000u) budget = 100000u;
            s->near_votes = 0;
        }
    } else if (!completed || duration > budget * 4u || duration < budget / 4u) {
        s->near_votes = 0;
        if (++s->long_votes == 4) {
            budget -= budget / 4u;
            if (budget < 2000u) budget = 2000u;
            s->long_votes = 0;
        }
    } else { s->near_votes = s->long_votes = 0; }
    atomic_store_explicit(&s->budget_ns, budget, memory_order_relaxed);
}

static void wake_spin_done(unsigned site, uint64_t start, int satisfied)
{
    if (!render_wakeup_stats) return;
    atomic_fetch_add_explicit(&wake_sites[site].spin_ns, void_monotonic_ns() - start, memory_order_relaxed);
    if (satisfied) atomic_fetch_add_explicit(&wake_sites[site].in_spin, 1, memory_order_relaxed);
}

/* Known pending GPU queries and explicitly blocking render calls bypass spin.
 * Backends also block inside records without a hook (e.g. frame fences): once
 * that batch has already consumed a whole budget, do not spin behind it.
 * Recheck during spin, since the consumer can enter a wait after we start. */
static int wake_can_spin(unsigned site, uint64_t now, uint32_t budget)
{
    if (site == WAKE_WORK) return !atomic_load_explicit(&game_blocked, memory_order_relaxed);
    if (site == WAKE_GPU_IDLE || atomic_load_explicit(&render_gpu_pending, memory_order_relaxed) ||
        atomic_load_explicit(&render_blocked, memory_order_relaxed)) return 0;
    uint64_t batch = atomic_load_explicit(&render_batch_start_ns, memory_order_relaxed);
    return !batch || now - batch < budget;
}

int d3d_rt_threaded(void) { return threaded > 0; }
int d3d_rt_on_render(void) { return on_render || threaded <= 0; }
/* With the thread on, only the render thread runs records (the game's thread never sets executing). */
int d3d_rt_executing(void) { return threaded > 0 ? on_render : executing != 0; }
void d3d_rt_set_idle(int (*poll)(int idle)) { idle_poll = poll; }

/* Monotonic, bounded waits also recover from an omitted notification. No
 * clock adjustment can turn the fallback into an unbounded park. */
static void init_wait_conditions(void)
{
    pthread_condattr_t attr;
    if (pthread_condattr_init(&attr) || pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) ||
        pthread_cond_init(&to_render, &attr) || pthread_cond_init(&to_game, &attr) ||
        pthread_cond_init(&to_query, &attr)) void_fatal("render wait condition initialization failed");
    pthread_condattr_destroy(&attr);
}

static struct timespec wait_deadline(long ns)
{
    struct timespec deadline;
    clock_gettime(CLOCK_MONOTONIC, &deadline);
    deadline.tv_nsec += ns;
    if (deadline.tv_nsec >= 1000000000L) { ++deadline.tv_sec; deadline.tv_nsec -= 1000000000L; }
    return deadline;
}

/* Called with lock held. The encoded waiter identifies the timestamp slot;
 * only an actual signal contributes to signal-to-wakeup latency. Timeouts and
 * spurious wakes still count as parks but cannot manufacture a latency sample. */
static int wake_park(pthread_cond_t *cond, const struct timespec *deadline, unsigned site)
{
    wake_site *s = &wake_sites[site];
    if (render_wakeup == 2 || render_wakeup_stats) atomic_store(&s->signaled_ns, 0);
    if (render_wakeup_stats) {
        atomic_fetch_add_explicit(&s->parks, 1, memory_order_relaxed);
    }
    int result = deadline ? pthread_cond_timedwait(cond, &lock, deadline) : pthread_cond_wait(cond, &lock);
    if (render_wakeup_stats) {
        uint64_t signal = atomic_load(&s->signaled_ns);
        if (signal) {
            uint64_t latency = void_monotonic_ns() - signal;
            atomic_fetch_add_explicit(&s->wakes, 1, memory_order_relaxed);
            atomic_fetch_add_explicit(&s->park_ns, latency, memory_order_relaxed);
            if (latency > atomic_load(&s->max_park_ns)) atomic_store(&s->max_park_ns, latency);
        }
    }
    return result;
}

static void wake(_Atomic int *sleeping, pthread_cond_t *cond)
{
    if (atomic_load(sleeping)) {
        pthread_mutex_lock(&lock);
        int site = atomic_exchange(sleeping, 0);
        if (site) {
            /* Clock read only for an armed waiter: publish stays one atomic
             * waiter check with diagnostics off and with diagnostics on. */
            if (render_wakeup == 2 || render_wakeup_stats)
                atomic_store(&wake_sites[site - 1].signaled_ns, void_monotonic_ns());
            pthread_cond_broadcast(cond);
        }
        pthread_mutex_unlock(&lock);
    }
}

void d3d_rt_query_notify(void) { wake(&query_sleeping, &to_query); }

void d3d_rt_query_wait(_Atomic uint32_t *answer, uint32_t serial)
{
    unsigned site = WAKE_QUERY;
    uint64_t start = render_wakeup == 2 ? void_monotonic_ns() : 0;
    if (render_wakeup_stats) atomic_fetch_add_explicit(&wake_sites[site].waits, 1, memory_order_relaxed);
    if (render_wakeup == 0) {
        /* Pre-POLL GetData's ninth and later pending FLUSH probes. */
        struct timespec delay = { 0, 50000 };
        if (render_wakeup_stats) atomic_fetch_add_explicit(&wake_sites[site].parks, 1, memory_order_relaxed);
        while (nanosleep(&delay, &delay) && errno == EINTR) {}
        return;
    }
    if (render_wakeup == 2) {
        uint32_t budget = atomic_load_explicit(&wake_sites[site].budget_ns, memory_order_relaxed);
        uint64_t now = start;
        while (now - start < budget && wake_can_spin(site, now, budget)) {
            uint32_t a = atomic_load_explicit(answer, memory_order_acquire);
            if (a >> 2 == (serial & 0x3FFFFFFFu) && (a & 3u)) {
                wake_spin_done(site, start, 1);
                wake_adapt(site, now - start, 1);
                return;
            }
            cpu_relax();
            now = void_monotonic_ns();
        }
        wake_spin_done(site, start, 0);
    }
    pthread_once(&wait_once, init_wait_conditions);
    struct timespec deadline = wait_deadline(2000000L);
    if (render_wakeup == 2) atomic_store_explicit(&game_blocked, 1, memory_order_relaxed);
    pthread_mutex_lock(&lock);
    for (;;) {
        /* Arm before reading the release-published answer. A publication
         * before arming is seen here; a later one takes lock before waking. */
        atomic_store(&query_sleeping, site + 1);
        uint32_t a = atomic_load_explicit(answer, memory_order_acquire);
        if (a >> 2 == (serial & 0x3FFFFFFFu) && (a & 3u)) break;
        if (wake_park(&to_query, &deadline, site) == ETIMEDOUT) break;
    }
    atomic_store(&query_sleeping, 0);
    uint64_t signal = atomic_load(&wake_sites[site].signaled_ns);
    uint32_t a = atomic_load_explicit(answer, memory_order_acquire);
    int completed = a >> 2 == (serial & 0x3FFFFFFFu) && (a & 3u);
    pthread_mutex_unlock(&lock);
    if (render_wakeup == 2) {
        atomic_store_explicit(&game_blocked, 0, memory_order_relaxed);
        wake_adapt(site, (signal >= start ? signal : void_monotonic_ns()) - start, completed);
    }
}

static int game_waiting_done(uint64_t until, int frames)
{
    return frames >= 0 ? atomic_load(&frames_queued) <= (uint32_t)frames : atomic_load(&tail) >= until;
}

/* What the game's thread recorded becomes the render thread's to run. */
static void publish(void)
{
    unpublished = 0;
    if (atomic_load_explicit(&head, memory_order_relaxed) == written) return;
    /* Order the predicate publication before the waiter check in wake().
     * Release alone allows that check to overtake the buffered store. */
    atomic_store_explicit(&head, written, memory_order_seq_cst);
    wake(&render_sleeping, &to_render);
}

/* The game's thread waits for the render thread to run up to `until` bytes
 * (or, with frames >= 0, until at most that many presents are queued). After
 * releasing the machine it lets other guest threads run: the render
 * thread never needs it, and no other guest thread makes D3D9 calls (the GL
 * context was only ever current on this one). Returns the time waited. */
static uint64_t game_wait(uint64_t until, int frames)
{
    publish();
    if (game_waiting_done(until, frames)) return 0;
    uint64_t start = void_monotonic_ns();
    unsigned site = frames >= 0 ? WAKE_FRAME : WAKE_BYTES;
    if (render_wakeup_stats) atomic_fetch_add_explicit(&wake_sites[site].waits, 1, memory_order_relaxed);
    if (render_wakeup == 0) {
        for (int spin = 0; spin < 2000; ++spin) {
            if (game_waiting_done(until, frames)) {
                wake_spin_done(site, start, 1);
                return void_monotonic_ns() - start;
            }
            cpu_relax();
        }
        wake_spin_done(site, start, 0);
    } else if (render_wakeup == 2) {
        uint32_t budget = atomic_load_explicit(&wake_sites[site].budget_ns, memory_order_relaxed);
        uint64_t now = start;
        while (now - start < budget && wake_can_spin(site, now, budget)) {
            if (game_waiting_done(until, frames)) {
                wake_spin_done(site, start, 1);
                wake_adapt(site, now - start, 1);
                return now - start;
            }
            cpu_relax();
            now = void_monotonic_ns();
        }
        wake_spin_done(site, start, 0);
    }
    pthread_once(&wait_once, init_wait_conditions);
    int release = void_machine_is_owned && void_machine_is_owned();
    if (release) void_blocking_begin();
    if (render_wakeup == 2) atomic_store_explicit(&game_blocked, 1, memory_order_relaxed);
    pthread_mutex_lock(&lock);
    atomic_store(&game_wait_until, until);
    atomic_store(&game_wait_frames, frames);
    for (;;) {
        atomic_store(&game_sleeping, site + 1);
        if (game_waiting_done(until, frames)) break;
        struct timespec deadline;
        if (render_wakeup != 0) deadline = wait_deadline(5000000L);
        wake_park(&to_game, render_wakeup == 0 ? NULL : &deadline, site);
    }
    atomic_store(&game_sleeping, 0);
    uint64_t signal = atomic_load(&wake_sites[site].signaled_ns);
    pthread_mutex_unlock(&lock);
    if (render_wakeup == 2) atomic_store_explicit(&game_blocked, 0, memory_order_relaxed);
    if (release) void_blocking_end();
    uint64_t elapsed = void_monotonic_ns() - start;
    wake_adapt(site, signal >= start ? signal - start : elapsed, 1);
    RHI_TRACE_EVENT("queue", "rt", frames >= 0 ? "frame-wait-ns" : "byte-wait-ns", elapsed);
    return elapsed;
}

/* ---------------------------------------------------------- the thread */
/* Cores for the render thread. Guest threads run on the biggest tier
 * (threads.c: cpu_capacity, else the highest maximum frequency) and the
 * machine runs one of them at a time, so all but one of that tier's cores
 * mostly idle. auto: the tier just below when there are three tiers or more
 * or the biggest tier is one core (Snapdragon 8s Gen 3, 1 + 4 + 3: the four
 * middle cores, measured); else the biggest tier itself (two tiers such as
 * 4 x A73 + 4 x A53 or 2 x A76 + 6 x A55: the tier below is the little
 * cores, and a render thread there holds the frame back). big and next force
 * a tier. any, one tier or no data: no tier; the guest mask the thread
 * inherited from its creator is lifted and the scheduler decides.
 * VOID_RT_CORES=auto|big|next|any, else <data dir>/rt-cores holding one of
 * those words (as The Sims 2). render_core_mask is Heroes V's pure choice
 * (homm5/android/host/d3d9_thread.c), unchanged. */
enum { RT_CORES_AUTO, RT_CORES_BIG, RT_CORES_NEXT, RT_CORES_ANY };

static long render_core_mask(const long *capacity, int cpus, int policy, cpu_set_t *mask)
{
    CPU_ZERO(mask);
    if (!capacity || cpus < 1 || cpus > CPU_SETSIZE || policy == RT_CORES_ANY) return 0;
    long best = 0, next = 0;
    int big_count = 0, third_tier = 0;
    for (int i = 0; i < cpus; ++i) {
        if (capacity[i] <= 0) return 0;
        if (capacity[i] > best) best = capacity[i];
    }
    for (int i = 0; i < cpus; ++i) {
        if (capacity[i] == best) ++big_count;
        else if (capacity[i] > next) next = capacity[i];
    }
    if (!next) return 0;
    for (int i = 0; i < cpus; ++i) if (capacity[i] < next) third_tier = 1;
    /* A two-tier SoC can share several big cores: the machine runs one guest at a time. */
    long chosen = policy == RT_CORES_BIG ? best : policy == RT_CORES_NEXT ? next :
                  (third_tier || big_count == 1) ? next : best;
    for (int i = 0; i < cpus; ++i) if (capacity[i] == chosen) CPU_SET(i, mask);
    return chosen;
}

static const char *const rt_core_policies[] = { "auto", "big", "next", "any" };

static int render_core_policy(void)
{
    char word[16] = "";
    const char *requested = getenv("VOID_RT_CORES");
    if (!requested || !*requested) {
        char path[1100];
        snprintf(path, sizeof path, "%s/rt-cores", void_data_dir());
        FILE *f = fopen(path, "r");
        if (f) {
            if (fscanf(f, "%15s", word) != 1) word[0] = 0;
            fclose(f);
        }
        requested = word;
    }
    if (!*requested) return RT_CORES_AUTO;
    for (int policy = RT_CORES_AUTO; policy <= RT_CORES_ANY; ++policy)
        if (!strcmp(requested, rt_core_policies[policy])) return policy;
    void_log("[rt] unknown render thread core policy '%s'; using auto", requested);
    return RT_CORES_AUTO;
}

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

static void leave_game_cores(void)
{
    int policy = render_core_policy();
    static long value[CPU_SETSIZE];
    long configured = sysconf(_SC_NPROCESSORS_CONF);
    int cpus = configured > 0 && configured <= CPU_SETSIZE ? (int)configured : 0;
    /* The tiers threads.c pins guest threads by. */
    int capacity = cpus && cpu_value(0, "cpu_capacity") > 0;
    for (int i = 0; i < cpus; ++i) value[i] = cpu_value(i, capacity ? "cpu_capacity" : "cpufreq/cpuinfo_max_freq");
    cpu_set_t mine;
    long chosen = render_core_mask(value, cpus, policy, &mine);
    if (chosen) {
        long best = 0;
        for (int i = 0; i < cpus; ++i) if (value[i] > best) best = value[i];
        if (sched_setaffinity(0, sizeof mine, &mine) == 0) {
            void_log("[rt] render thread on %d cores of %s %ld (policy %s; guest threads: %ld)", CPU_COUNT(&mine),
                     capacity ? "capacity" : "max frequency", chosen, rt_core_policies[policy], best);
            return;
        }
        void_log("[rt] render thread: the %d cores of %s %ld refused (%s)", CPU_COUNT(&mine),
                 capacity ? "capacity" : "max frequency", chosen, strerror(errno));
    }
    /* No tier: off the guests' mask all the same, wherever the scheduler puts it. */
    CPU_ZERO(&mine);
    for (int i = 0; i < (cpus ? cpus : CPU_SETSIZE); ++i) CPU_SET(i, &mine);
    int lifted = sched_setaffinity(0, sizeof mine, &mine) == 0;
    void_log("[rt] render thread on any core (policy %s%s)", rt_core_policies[policy],
             lifted ? "" : "; affinity call failed");
}

static _Atomic int render_tid;
int d3d_rt_render_tid(void) { return atomic_load(&render_tid); }

/* The render thread moves to its cores once the GL context exists: the
 * driver's own threads, born during EGL setup, keep the creator's mask. */
static void run_leave_game_cores(void *unused) { (void)unused; leave_game_cores(); }

static void render_wait(uint64_t at)
{
    int (*poll)(int) = idle_poll;
    if (render_wakeup == 0) {
        /* Preserve HEAD's spin counts, 50 us query cadence and indefinite
         * empty-queue condition wait for the port4 comparison. */
        for (int idle = 1; poll && atomic_load_explicit(&head, memory_order_acquire) == at && poll(idle); idle = 2) {
            uint64_t start = render_wakeup_stats ? void_monotonic_ns() : 0;
            if (render_wakeup_stats) atomic_fetch_add(&wake_sites[WAKE_GPU_IDLE].waits, 1);
            for (int spin = 0; spin < 200 && atomic_load_explicit(&head, memory_order_acquire) == at; ++spin)
                cpu_relax();
            int ready = atomic_load_explicit(&head, memory_order_acquire) != at;
            wake_spin_done(WAKE_GPU_IDLE, start, ready);
            if (ready) break;
            struct timespec nap = { 0, 50000 };
            if (render_wakeup_stats) atomic_fetch_add(&wake_sites[WAKE_GPU_IDLE].parks, 1);
            nanosleep(&nap, NULL);
        }
        uint64_t start = render_wakeup_stats ? void_monotonic_ns() : 0;
        if (render_wakeup_stats) atomic_fetch_add(&wake_sites[WAKE_WORK].waits, 1);
        int spin = 0;
        while (atomic_load_explicit(&head, memory_order_acquire) == at && spin < 4000) { cpu_relax(); ++spin; }
        int ready = atomic_load_explicit(&head, memory_order_acquire) != at;
        wake_spin_done(WAKE_WORK, start, ready);
        if (!ready) {
            pthread_mutex_lock(&lock);
            for (;;) {
                atomic_store(&render_sleeping, WAKE_WORK + 1);
                if (atomic_load_explicit(&head, memory_order_seq_cst) != at) break;
                wake_park(&to_render, NULL, WAKE_WORK);
            }
            atomic_store(&render_sleeping, 0);
            pthread_mutex_unlock(&lock);
        }
        return;
    }
    int pending = poll ? poll(1) : 0;
    if (render_wakeup == 2) atomic_store_explicit(&render_gpu_pending, pending, memory_order_relaxed);
    while (atomic_load_explicit(&head, memory_order_acquire) == at) {
        unsigned site = pending ? WAKE_GPU_IDLE : WAKE_WORK;
        uint64_t start = render_wakeup == 2 ? void_monotonic_ns() : 0;
        if (render_wakeup_stats) atomic_fetch_add_explicit(&wake_sites[site].waits, 1, memory_order_relaxed);
        if (render_wakeup == 2) {
            uint32_t budget = atomic_load_explicit(&wake_sites[site].budget_ns, memory_order_relaxed);
            uint64_t now = start;
            while (now - start < budget && wake_can_spin(site, now, budget)) {
                if (atomic_load_explicit(&head, memory_order_acquire) != at) break;
                cpu_relax();
                now = void_monotonic_ns();
            }
            int ready = atomic_load_explicit(&head, memory_order_acquire) != at;
            wake_spin_done(site, start, ready);
            if (ready) { wake_adapt(site, now - start, 1); return; }
        }
        struct timespec deadline = wait_deadline(pending == 2 ? 50000L : pending ? 2000000L : 5000000L);
        pthread_mutex_lock(&lock);
        for (;;) {
            atomic_store(&render_sleeping, site + 1);
            if (atomic_load_explicit(&head, memory_order_seq_cst) != at) break;
            if (wake_park(&to_render, &deadline, site) == ETIMEDOUT) break;
        }
        atomic_store(&render_sleeping, 0);
        uint64_t signal = atomic_load(&wake_sites[site].signaled_ns);
        pthread_mutex_unlock(&lock);
        int ready = atomic_load_explicit(&head, memory_order_acquire) != at;
        if (render_wakeup == 2)
            wake_adapt(site, (signal >= start ? signal : void_monotonic_ns()) - start, ready);
        if (ready) break;
        poll = idle_poll;
        pending = poll ? poll(2) : 0;
        if (render_wakeup == 2) atomic_store_explicit(&render_gpu_pending, pending, memory_order_relaxed);
    }
}

static void *render_main(void *unused)
{
    (void)unused;
    atomic_store_explicit(&render_thread_pointer, __builtin_thread_pointer(), memory_order_relaxed);
    atomic_store(&render_tid, (int)syscall(SYS_gettid));
    pthread_setname_np(pthread_self(), "d3d9-render");
    uint64_t at = 0;
    for (;;) {
        if (atomic_load_explicit(&head, memory_order_acquire) == at) render_wait(at);
        uint64_t published = atomic_load_explicit(&head, memory_order_acquire);
        uint64_t start = void_monotonic_ns();
        if (render_wakeup == 2) {
            /* An outstanding query does not block unrelated CPU records.
             * Suppress spin only while the consumer is actually idle for GPU
             * progress, or an in-flight batch has exceeded the spin budget. */
            atomic_store_explicit(&render_gpu_pending, 0, memory_order_relaxed);
            atomic_store_explicit(&render_batch_start_ns, start, memory_order_relaxed);
        }
        uint32_t retired = 0;
        while (at != published) {
            rec_t *r = (rec_t *)(ring + (at % RING_BYTES));
            if (r->wrap) at += RING_BYTES - (at % RING_BYTES);
            else { r->fn((uint8_t *)r + sizeof *r); RHI_TRACE_EVENT("queue", "rt", "execute-wire-bytes", r->size); at += r->size; }
            /* shortcut: callbacks must not wait on the producer; split the batch before adding one that does. */
            if (++retired == PUBLISH_RECORDS || at == published) {
                retired = 0;
                /* Pair with game_wait's SC arm and predicate recheck: neither
                 * side may miss the other and then park indefinitely. */
                atomic_store_explicit(&tail, at, memory_order_seq_cst);
                /* Byte waits finish at their target; frame waits need a completed present. */
                if (atomic_load(&game_sleeping) && game_waiting_done(atomic_load(&game_wait_until),
                    atomic_load(&game_wait_frames))) wake(&game_sleeping, &to_game);
            }
        }
        /* Between batches too: a busy render thread still answers polls. */
        int (*poll)(int) = idle_poll;
        if (poll) poll(0);
        if (render_wakeup == 2) atomic_store_explicit(&render_batch_start_ns, 0, memory_order_relaxed);
        atomic_fetch_add_explicit(&render_busy_ns, void_monotonic_ns() - start, memory_order_relaxed);
    }
    return NULL;
}

static int switched_on(void)
{
    const char *env = getenv("VOID_RENDER_THREAD");
    if (env && *env) return *env != '0';
    char path[1100];
    snprintf(path, sizeof path, "%s/render-thread", void_data_dir());
    FILE *f = fopen(path, "rb");
    if (!f) return 1;
    int c = fgetc(f);
    fclose(f);
    return c != '0';
}

/* Decide before the consumer exists: Vulkan shares this thread but must retain
 * adaptive waits. Keep its request test in sync with d3d_vk_try. */
static int wake_powervr_gles(void)
{
    const char *renderer = getenv("UT3_RENDERER");
    if (renderer && !strcmp(renderer, "vulkan")) return 0;
    char path[1100];
    snprintf(path, sizeof path, "%s/vulkan-native", void_data_dir());
    FILE *flag = fopen(path, "rb");
    int vulkan = flag && fgetc(flag) == '1';
    if (flag) fclose(flag);
    if (vulkan) return 0;
#ifdef __ANDROID__
    char egl[PROP_VALUE_MAX];
    return __system_property_get("ro.hardware.egl", egl) > 0 && !strcmp(egl, "powervr");
#else
    return 0;
#endif
}

void d3d_rt_start(void)
{
    if (threaded >= 0) return;
    int powervr_gles = wake_powervr_gles();
    int wake_override = wake_setting("render-wakeup", -1, 2);
    render_wakeup = wake_override >= 0 ? wake_override : powervr_gles ? 0 : 2;
    render_wakeup_stats = wake_setting("render-wakeup-stats", 0, 1);
    void_log("[rt] render-wakeup=%d (%s) %s, stats=%d", render_wakeup,
             render_wakeup == 0 ? "legacy" : render_wakeup == 1 ? "condvar" : "adaptive",
             wake_override >= 0 ? "(file)" : powervr_gles ? "default: PowerVR GLES" : "default",
             render_wakeup_stats);
    if (render_wakeup_stats) atexit(wake_log);
    {
        char path[1100];
        snprintf(path, sizeof path, "%s/rt-state-check", void_data_dir());
        FILE *f = fopen(path, "rb");
        if (f) { fclose(f); state_check = 1; void_log("[rt] state check on: every sync compares the whole device state"); }
    }
    threaded = switched_on();
    if (!threaded) { void_log("[rt] render thread off: GL calls run inline"); return; }
    pthread_once(&wait_once, init_wait_conditions);
    /* posix_memalign: aligned_alloc entered Bionic with Android 9 (API 28). */
    if (posix_memalign((void **)&ring, 64, RING_BYTES)) ring = NULL;
    if (!ring || pthread_create(&render_thread, NULL, render_main, NULL) != 0) {
        void_log("[rt] no render thread: GL calls run inline");
        free(ring);
        ring = NULL;
        threaded = 0;
        return;
    }
    void_log("[rt] render thread started (%u MiB ring)", RING_BYTES >> 20);
}

/* The GL context exists now (d3d_gl_init): the render thread takes its cores. */
void d3d_rt_settle(void);
void d3d_rt_settle(void) { if (threaded > 0) d3d_rt_call(run_leave_game_cores, NULL, 0); }

void d3d_rt_wait_begin(void)
{
    if (!on_render) void_blocking_begin();
    else if (render_wakeup == 2) atomic_store_explicit(&render_blocked, 1, memory_order_relaxed);
}
void d3d_rt_wait_end(void)
{
    if (!on_render) void_blocking_end();
    else if (render_wakeup == 2) atomic_store_explicit(&render_blocked, 0, memory_order_relaxed);
}

/* --------------------------------------------------------------- records */
void *d3d_rt_begin(d3d_rt_fn fn, uint32_t size)
{
    RHI_TRACE_EVENT("queue", "rt", "submit-payload-bytes", size);
    if (threaded <= 0 || on_render) {
        int d = inline_depth++;
        if (d >= INLINE_DEPTH) void_fatal("render calls nested %d deep", d);
        if (size > inline_cap[d]) {
            free(inline_payload[d]);
            inline_cap[d] = size > 4096 ? size : 4096;
            inline_payload[d] = (uint8_t *)malloc(inline_cap[d]);
            if (!inline_payload[d]) void_fatal("render call of %u bytes", size);
        }
        inline_fn[d] = fn;
        return inline_payload[d];
    }
    open_fn = fn;
    open_big = NULL;
    open_heap_bytes = 0;
    uint32_t payload = size > BIG_BYTES ? sizeof(void *) + sizeof(d3d_rt_fn) + sizeof(uint32_t) : size;
    uint32_t need = (uint32_t)((sizeof(rec_t) + payload + 15u) & ~15u);
    uint64_t at = written;
    uint32_t room_to_end = RING_BYTES - (uint32_t)(at % RING_BYTES);
    if (size > BIG_BYTES || heap_written != heap_seen) {
        /* Count the heap payload along with the wire record and wrap padding.
         * One draw can exceed the budget by itself after prior work drains. */
        uint64_t charge = need + (size > BIG_BYTES ? (uint64_t)size : 0) +
            (room_to_end < need ? room_to_end : 0);
        uint64_t pending = written - tail_seen + heap_written - heap_seen;
        if (pending && (charge > RING_BYTES || pending > RING_BYTES - charge)) {
            tail_seen = atomic_load_explicit(&tail, memory_order_acquire);
            heap_seen = atomic_load_explicit(&heap_retired, memory_order_acquire);
            pending = written - tail_seen + heap_written - heap_seen;
            if (pending && (charge > RING_BYTES || pending > RING_BYTES - charge)) {
                ++stats.ring_waits;
                stats.ring_wait_ns += game_wait(written, -1);
                tail_seen = atomic_load_explicit(&tail, memory_order_acquire);
                heap_seen = atomic_load_explicit(&heap_retired, memory_order_acquire);
            }
        }
    }
    if (size > BIG_BYTES) {
        open_heap_bytes = size;
        open_big = malloc(size);
        if (!open_big) void_fatal("render call of %u bytes", size);
    }
    if (room_to_end < need) {
        /* No record straddles the end: mark the rest skipped. */
        if (at + room_to_end - tail_seen > RING_BYTES) {
            tail_seen = atomic_load_explicit(&tail, memory_order_acquire);
            if (at + room_to_end - tail_seen > RING_BYTES) {
                ++stats.ring_waits;
                stats.ring_wait_ns += game_wait(at + room_to_end - RING_BYTES, -1);
                tail_seen = atomic_load_explicit(&tail, memory_order_acquire);
            }
        }
        ((rec_t *)(ring + at % RING_BYTES))->wrap = 1;
        at += room_to_end;
        written = at;
        publish();
    }
    if (at + need - tail_seen > RING_BYTES) {
        tail_seen = atomic_load_explicit(&tail, memory_order_acquire);
        if (at + need - tail_seen > RING_BYTES) {
            ++stats.ring_waits;
            stats.ring_wait_ns += game_wait(at + need - RING_BYTES, -1);
            tail_seen = atomic_load_explicit(&tail, memory_order_acquire);
        }
    }
    rec_t *r = (rec_t *)(ring + at % RING_BYTES);
    r->wrap = 0;
    r->size = need;
    r->fn = fn;
    open_at = at;
    open_size = need;
    return open_big ? open_big : (uint8_t *)r + sizeof *r;
}

static void run_big(void *payload)
{
    void *p;
    d3d_rt_fn fn;
    memcpy(&p, payload, sizeof p);
    memcpy(&fn, (uint8_t *)payload + sizeof p, sizeof fn);
    uint32_t bytes;
    memcpy(&bytes, (uint8_t *)payload + sizeof p + sizeof fn, sizeof bytes);
    fn(p);
    free(p);
    atomic_fetch_add_explicit(&heap_retired, bytes, memory_order_release);
}

void d3d_rt_commit(void)
{
    if (threaded <= 0 || on_render) {
        int d = inline_depth - 1;
        ++executing;
        inline_fn[d](inline_payload[d]);
        RHI_TRACE_EVENT("queue", "rt", "execute-inline", 0);
        --executing;
        --inline_depth;
        return;
    }
    rec_t *r = (rec_t *)(ring + open_at % RING_BYTES);
    if (open_big) {
        r->fn = run_big;
        uint8_t *p = (uint8_t *)r + sizeof *r;
        memcpy(p, &open_big, sizeof open_big);
        memcpy(p + sizeof open_big, &open_fn, sizeof open_fn);
        memcpy(p + sizeof open_big + sizeof open_fn, &open_heap_bytes, sizeof open_heap_bytes);
        heap_written += open_heap_bytes;
        open_big = NULL;
    }
    written = open_at + open_size;
    ++stats.records;
    stats.bytes += open_size;
    RHI_TRACE_EVENT("queue", "rt", "submit-wire-bytes", open_size);
    if (++unpublished >= PUBLISH_RECORDS || open_heap_bytes || written - atomic_load_explicit(&head, memory_order_relaxed) >= PUBLISH_BYTES)
        publish();
}

void d3d_rt_commit_size(uint32_t used)
{
    if (threaded > 0 && !on_render && !open_big) {
        uint32_t need = (uint32_t)((sizeof(rec_t) + used + 15u) & ~15u);
        if (need < open_size) {
            ((rec_t *)(ring + open_at % RING_BYTES))->size = need;
            open_size = need;
        }
    }
    d3d_rt_commit();
}

void d3d_rt_flush(void)
{
    if (threaded > 0 && !on_render) publish();
}

void d3d_rt_call(d3d_rt_fn fn, const void *args, uint32_t size)
{
    void *p = d3d_rt_begin(fn, size);
    if (size) memcpy(p, args, size);
    d3d_rt_commit();
}

static void run_shadow_retire(void *args) { rhi_refs_reclaim(*(RhiHandle *)args); }
void rhi_shadow_retire(uint32_t guest, RhiRefKind kind)
{
    RhiHandle handle = rhi_refs_retire(guest, kind);
    if (handle) d3d_rt_call(run_shadow_retire, &handle, sizeof handle);
    /* Only CPU identity is reclaimed here. Legacy GL deletion / Vulkan fence
     * retirement still exclusively owns driver-visible backing storage. */
}

uint64_t d3d_rt_position(void) { return threaded > 0 && !on_render ? written : 0; }

int d3d_rt_reached(uint64_t position)
{
    if (threaded <= 0 || on_render || !position) return 1;
    if (tail_seen >= position) return 1;
    tail_seen = atomic_load_explicit(&tail, memory_order_acquire);
    return tail_seen >= position;
}

void d3d_rt_wait_for(uint64_t position)
{
    if (d3d_rt_reached(position)) return;
    ++stats.ring_waits;
    stats.ring_wait_ns += game_wait(position, -1);
    tail_seen = atomic_load_explicit(&tail, memory_order_acquire);
}

void d3d_rt_finish(void)
{
    if (threaded <= 0 || on_render) return;
    game_wait(written, -1);
    tail_seen = atomic_load_explicit(&tail, memory_order_acquire);
}

typedef struct { d3d_rt_fn fn; void *arg; } sync_call;
static void run_sync(void *payload) { sync_call *c = (sync_call *)payload; c->fn(c->arg); }

void d3d_rt_sync(d3d_rt_fn fn, void *arg)
{
    if (threaded <= 0 || on_render) {
        ++executing;
        fn(arg);
        --executing;
        return;
    }
    sync_call c = { fn, arg };
    d3d_rt_call(run_sync, &c, sizeof c);
    ++stats.syncs;
    stats.sync_ns += game_wait(written, -1);
    tail_seen = atomic_load_explicit(&tail, memory_order_acquire);
}

void d3d_rt_frame_queued(void)
{
    if (render_wakeup_stats && (atomic_fetch_add_explicit(&wake_frames, 1, memory_order_relaxed) + 1) % 120 == 0)
        wake_log();
    /* One cached flag. Trace keeps the old tick. Trap alone logs on the same 10s gate. */
    if (__builtin_expect(rhi_frame_route_check, 0)) {
        if (rhi_trace_enabled) {
            rhi_trace_event("queue", "rt", "frame-queued", 0);
            rhi_trace_tick();
        } else rhi_route_on_frame();
    }
    if (threaded > 0) atomic_fetch_add(&frames_queued, 1);
}

void d3d_rt_frame_wait(int ahead)
{
    if (threaded <= 0) return;
    uint64_t waited = game_wait(0, ahead);
    if (waited) { ++stats.frame_waits; stats.frame_wait_ns += waited; }
}

void d3d_rt_frame_done(void)
{
    RHI_TRACE_EVENT("queue", "rt", "frame-done", 0);
    if (threaded > 0) {
        atomic_fetch_sub(&frames_queued, 1);
        if (atomic_load(&game_sleeping) && atomic_load(&game_wait_frames) >= 0 &&
            game_waiting_done(0, atomic_load(&game_wait_frames))) wake(&game_sleeping, &to_game);
    }
}

void d3d_rt_stats(d3d_rt_stats_t *out)
{
    *out = stats;
    out->render_busy_ns = atomic_load_explicit(&render_busy_ns, memory_order_relaxed);
}

#ifdef VOID_RT_CHECK
void d3d_rt_gl_check(const char *name)
{
    static _Atomic int reported;
    if (threaded > 0 && !on_render && atomic_fetch_add(&reported, 1) < 20)
        void_log("[rt] CHECK FAILED: %s called on the game's thread", name);
}
#endif

/* ------------------------------------------------------------- the mirror
 * The render thread draws through a device of its own whose state follows the
 * game's: before each call that reads it the game's thread sends what changed
 * since the last one, as (offset, bytes) patches of whole 64-byte pieces that
 * setters marked (a setter marks only a value that changes). Object pointers travel
 * as they are: the game's state holds a reference on each, and an object's
 * destruction is recorded after the state change that let it go. The render
 * targets travel after the state, at TARGETS_AT. */
uint32_t d3d_rt_dirty_bits[D3D_RT_DIRTY_WORDS];
uint32_t d3d_rt_dirty_summary;
uint16_t rhi_draw_dirty[D3D_RT_STATE_PIECES];
_Static_assert(D3D_RT_DIRTY_WORDS <= 32, "the summary has one bit per dirty word");
static d3d_device mirror;
static d3d_state sent;
typedef struct { d3d_surface *rt[4], *ds, *backbuffer; } targets_t;
static targets_t sent_targets;
#define TARGETS_AT ((uint32_t)((sizeof(d3d_state) + 63u) & ~63u))
_Static_assert(TARGETS_AT + sizeof(targets_t) <= UINT16_MAX * 4u,
    "render-state patch offsets and lengths must fit 16-bit word counts");
_Static_assert(sizeof(d3d_state) % 4u == 0, "state patches move whole words");
#define CONSTANTS_LO ((uint32_t)offsetof(d3d_state, vs_f))
#define CONSTANTS_HI ((uint32_t)offsetof(d3d_state, viewport))
_Static_assert(CONSTANTS_HI - CONSTANTS_LO == sizeof(RhiConstantData), "canonical register layout");

d3d_device *d3d_rt_device(void) { return &mirror; }

typedef struct { uint8_t *at, *last; uint32_t last_end; } patcher;

/* A whole piece: the compiler copies 64 bytes in line, one piece is the usual patch. */
static inline void patch_piece(patcher *w, uint32_t off, const uint8_t *data)
{
    if (w->last && w->last_end == off) {
        uint16_t h[2];
        memcpy(h, w->last, 4);
        h[1] = (uint16_t)(h[1] + 16);
        memcpy(w->last, h, 4);
    } else {
        uint16_t h[2] = { (uint16_t)(off / 4), 16 };
        w->last = w->at;
        memcpy(w->at, h, 4);
        w->at += 4;
    }
    memcpy(w->at, data, 64);
    w->at += 64;
    w->last_end = off + 64;
}

static void patch(patcher *w, uint32_t off, const void *data, uint32_t len)
{
    if (w->last && w->last_end == off) {          /* extends the previous patch */
        uint16_t h[2];
        memcpy(h, w->last, 4);
        h[1] = (uint16_t)(h[1] + len / 4);
        memcpy(w->last, h, 4);
    } else {
        uint16_t h[2] = { (uint16_t)(off / 4), (uint16_t)(len / 4) };
        w->last = w->at;
        memcpy(w->at, h, 4);
        w->at += 4;
    }
    memcpy(w->at, data, len);
    w->at += len;
    w->last_end = off + len;
}

/* Specialize the QA switch out of the production span loop. */
static inline __attribute__((always_inline)) const uint8_t *decode_draw_state(d3d_device *d, const void *args, int shadow)
{
    const uint8_t *p = (const uint8_t *)args;
    for (;;) {
        uint16_t h[2];
        memcpy(h, p, 4);
        p += 4;
        if (!h[1]) return p;
        uint32_t off = h[0] * 4u, len = h[1] * 4u;
        /* Constant-only spans cannot change raster or resource bindings. */
        if (!shadow && (off < CONSTANTS_LO || off + len > CONSTANTS_HI))
            rhi_gles_state_changed(off, len);
        if (off >= TARGETS_AT) {
            targets_t t;
            memcpy(&t, p, sizeof t);
            memcpy(d->rt, t.rt, sizeof t.rt);
            d->ds = t.ds;
            d->backbuffer = t.backbuffer;
            d->fbo_dirty = 1;
        } else {
            if (shadow) {
                memcpy((uint8_t *)&d->st + off, p, len);
                p += len;
                continue;
            }
            if (off < CONSTANTS_HI && off + len > CONSTANTS_LO) {
                for (unsigned bank = 0; bank < 6; ++bank) {
                    uint32_t begin = CONSTANTS_LO + (uint32_t)rhi_constant_offset(bank);
                    uint32_t width = rhi_constant_width(bank), end = begin + width * rhi_constant_limit(bank);
                    uint32_t lo = off > begin ? off : begin, hi = off + len < end ? off + len : end;
                    if (lo < hi) rhi_constants_write(d->constants, bank, (lo - begin) / width,
                        (hi - lo) / width, p + lo - off, 0);
                }
            }
            if (off + len <= CONSTANTS_LO || off >= CONSTANTS_HI)
                memcpy((uint8_t *)&d->st + off, p, len);
            else {
                if (off < CONSTANTS_LO) memcpy((uint8_t *)&d->st + off, p, CONSTANTS_LO - off);
                if (off + len > CONSTANTS_HI) memcpy((uint8_t *)&d->st + CONSTANTS_HI,
                    p + CONSTANTS_HI - off, off + len - CONSTANTS_HI);
            }
        }
        p += len;
    }
}

const uint8_t *d3d_rt_apply_draw_state(const void *args)
{
    return decode_draw_state(&mirror, args, 0);
}

const uint8_t *d3d_rt_decode_draw_state(d3d_device *d, const void *args)
{
    return decode_draw_state(d, args, 1);
}

static void apply_state(void *args) { (void)d3d_rt_apply_draw_state(args); }

/* The setters leave a value that does not change out of the dirty pieces (d3d9_device.c), so a marked piece
 * goes as it is: the second compare and copy that used to filter pieces here are gone, and the words without
 * a mark are skipped through the summary. An extra patch that repeats a value is harmless. */
void d3d_bound_check(d3d_device *d);     /* d3d9_device.c: the slots against the guest pointers the setters compare */
static __attribute__((noinline, cold)) void state_check_failed(d3d_device *d)
{
    static uint32_t reported;
    const uint8_t *now = (const uint8_t *)&d->st;
    uint8_t *was = (uint8_t *)&sent;
    for (uint32_t off = 0; off < (uint32_t)sizeof(d3d_state); off += 4)
        if (memcmp(now + off, was + off, 4)) {
            if (reported++ < 16)
                void_log("[rt] state check: mirror differs at offset %u of d3d_state: %08X sent %08X",
                         off, *(const uint32_t *)(now + off), *(const uint32_t *)(was + off));
            memcpy(was + off, now + off, 4);
        }
}

static uint32_t encode_state(d3d_device *d, uint8_t *start, int compact,
    const targets_t *t, int targets)
{
    uint32_t summary = d3d_rt_dirty_summary;
    const uint8_t *now = (const uint8_t *)&d->st;
    patcher w = { start, NULL, 0 };
    d3d_rt_dirty_summary = 0;
    const uint32_t last = (D3D_RT_STATE_PIECES - 1u) * 64u;
    while (summary) {
        const uint32_t word = (uint32_t)__builtin_ctz(summary);
        summary &= summary - 1;
        uint32_t b = d3d_rt_dirty_bits[word];
        d3d_rt_dirty_bits[word] = 0;
        while (b) {
            const uint32_t off = (word * 32u + (uint32_t)__builtin_ctz(b)) * 64u;
            b &= b - 1;
            if (off > last) continue;
            uint32_t len = off < last ? 64u : (uint32_t)sizeof(d3d_state) - off;
            uint32_t touched = rhi_draw_dirty[off / 64u];
            rhi_draw_dirty[off / 64u] = 0;
            if (compact) {
                /* A setter marks only changed values. Copy exact DWORD runs,
                 * avoiding a second state snapshot or a compare at draw time. */
                if (!touched) touched = 0xFFFFu; /* reset/legacy coarse invalidation */
                touched &= 0xFFFFu >> (16u - len / 4u);
                if (off < CONSTANTS_HI && off + len > CONSTANTS_LO) {
                    unsigned lo = off < CONSTANTS_LO ? (CONSTANTS_LO - off) / 4u : 0;
                    unsigned hi = off + len > CONSTANTS_HI ? (CONSTANTS_HI - off) / 4u : len / 4u;
                    touched &= ~((0xFFFFu << lo) & (0xFFFFu >> (16u - hi)));
                }
                while (touched) {
                    unsigned bit = __builtin_ctz(touched);
                    unsigned n = __builtin_ctz(~(touched >> bit));
                    patch(&w, off + bit * 4u, now + off + bit * 4u, n * 4u);
                    touched &= ~((UINT32_MAX >> (32u - n)) << bit);
                }
            } else if (off < CONSTANTS_HI && off + len > CONSTANTS_LO) {
                if (off < CONSTANTS_LO) patch(&w, off, now + off, CONSTANTS_LO - off);
                if (off + len > CONSTANTS_HI) patch(&w, CONSTANTS_HI, now + CONSTANTS_HI, off + len - CONSTANTS_HI);
            } else if (off < last) patch_piece(&w, off, now + off);
            else if (off == last) patch(&w, off, now + off, len);
        }
    }
    /* Constants are exact register spans, independent of the 64-byte state
     * pieces. Clear only after copying into the ordered ring snapshot. */
    if (rhi_constants_pending(d->constants)) {
      for (unsigned bank = 0; bank < 6; ++bank) {
        unsigned stage = bank / 3, slot = rhi_constant_slot(bank), width = rhi_constant_width(bank);
        unsigned limit = rhi_constant_limit(bank);
        for (unsigned word = slot / 32; word < (slot + limit + 31) / 32; ++word) {
            uint32_t bits = d->constants->pending[stage][word];
            if (slot % 32 && word == slot / 32) bits &= UINT32_MAX << (slot % 32);
            if ((slot + limit) % 32 && word == (slot + limit) / 32) bits &= UINT32_MAX >> (32 - (slot + limit) % 32);
            while (bits) {
                unsigned bit = __builtin_ctz(bits);
                uint32_t run = bits >> bit;
                unsigned n = run == UINT32_MAX ? 32u : (unsigned)__builtin_ctz(~run);
                uint32_t off = CONSTANTS_LO + (uint32_t)rhi_constant_offset(bank) + (word * 32 + bit - slot) * width;
                patch(&w, off, now + off, n * width);
                bits &= ~((UINT32_MAX >> (32 - n)) << bit);
            }
        }
    }
      memset(d->constants->pending, 0, sizeof d->constants->pending);
      d->constants->pending_summary = 0;
    }
    if (targets) {
        sent_targets = *t;
        w.last = NULL;
        patch(&w, TARGETS_AT, t, sizeof *t);
    }
    uint16_t end[2] = { 0, 0 };
    memcpy(w.at, end, 4);
    w.at += 4;
    if (__builtin_expect(state_check, 0)) {
        for (const uint8_t *p = start;;) {
            uint16_t h[2];
            memcpy(h, p, 4);
            p += 4;
            if (!h[1]) break;
            if (h[0] * 4u < TARGETS_AT) memcpy((uint8_t *)&sent + h[0] * 4u, p, h[1] * 4u);
            p += h[1] * 4u;
        }
        if (memcmp(&sent, &d->st, sizeof sent)) state_check_failed(d);
        d3d_bound_check(d);
    }
    return (uint32_t)(w.at - start);
}

/* Each 64-byte piece needs at most 68 bytes: a full run (64+4), or
 * alternating DWORDs (8*(4+4)). Retain the original reservation/back-pressure
 * bound; exact constants have their own conservative span-header allowance. */
#define STATE_RESERVE ((uint32_t)sizeof(d3d_state) + 4u * (D3D_RT_STATE_PIECES + 576u) + 8u + (uint32_t)sizeof(targets_t))
void d3d_rt_sync_state(d3d_device *d)
{
    targets_t t;
    memcpy(t.rt, d->rt, sizeof t.rt); t.ds = d->ds; t.backbuffer = d->backbuffer;
    int targets = memcmp(&t, &sent_targets, sizeof t) != 0;
    if (!d3d_rt_dirty_summary && !targets && !rhi_constants_pending(d->constants)) return;
    uint8_t *start = d3d_rt_begin(apply_state, STATE_RESERVE);
    uint32_t bytes = encode_state(d, start, 0, &t, targets);
    d3d_rt_commit_size(bytes);
}


/* The mirror starts as the device does (CreateDevice, Reset): its present
 * parameters and frame count; its state follows with the next sync, all of it. */
typedef struct { uint32_t pp[14]; uint32_t frame; } mirror_init_args;
static void mirror_init(void *args)
{
    const mirror_init_args *a = (const mirror_init_args *)args;
    if (!mirror.constants) mirror.constants = rhi_context_constants(&mirror, &mirror.st.constants);
    memcpy(mirror.pp, a->pp, sizeof mirror.pp);
    mirror.frame = a->frame;
    mirror.fbo_dirty = 1;
}

void d3d_rt_device_reset(d3d_device *d)
{
    if (!d->constants) d->constants = rhi_context_constants(d, &d->st.constants);
    rhi_constants_invalidate(d->constants);
    mirror_init_args a;
    memcpy(a.pp, d->pp, sizeof a.pp);
    a.frame = d->frame;
    /* Everything again: what was sent belongs to the state before. */
    memset(d3d_rt_dirty_bits, 0xFF, sizeof d3d_rt_dirty_bits);
    memset(rhi_draw_dirty, 0xFF, sizeof rhi_draw_dirty);
    d3d_rt_dirty_summary = UINT32_MAX >> (32u - D3D_RT_DIRTY_WORDS);
    memset(&sent, 0xA5, sizeof sent);
    memset(&sent_targets, 0, sizeof sent_targets);
    sent_targets.backbuffer = (d3d_surface *)(uintptr_t)1;    /* never a real one: targets are sent too */
    d3d_rt_call(mirror_init, &a, sizeof a);
}

/* The frame number the render thread's records belong to (present). */
void d3d_rt_mirror_frame(uint32_t frame);
void d3d_rt_mirror_frame(uint32_t frame) { mirror.frame = frame; }

/* Normal native draws share the ring, publication/back-pressure and CPU/GPU
 * retirement rules with every upload, clear, UP draw and ordered destruction. */
void d3d_rt_draw_record(d3d_device *d, const void *header, uint32_t bytes, d3d_rt_fn consume)
{
    targets_t t;
    memcpy(t.rt, d->rt, sizeof t.rt); t.ds = d->ds; t.backbuffer = d->backbuffer;
    int targets = memcmp(&t, &sent_targets, sizeof t) != 0;
    int changed = d3d_rt_dirty_summary || targets || rhi_constants_pending(d->constants);
    uint8_t *record = d3d_rt_begin(consume, bytes + (changed ? STATE_RESERVE : 4u));
    memcpy(record, header, bytes);
    uint32_t state_bytes = 4;
    if (changed) state_bytes = encode_state(d, record + bytes, 1, &t, targets);
    else memset(record + bytes, 0, 4);
    /* Header and spans retire together in the existing ordered ring. */
    memcpy(record + offsetof(RhiDrawRecord, state_bytes), &state_bytes, sizeof state_bytes);
    uint32_t used = bytes + state_bytes;
    if (__builtin_expect(rhi_trace_enabled, 0))
        rhi_draw_count((used + (uint32_t)sizeof(rec_t) + 15u) & ~15u, 0, 0);
    d3d_rt_commit_size(used);
    uint64_t at = d3d_rt_position();
    if (at) {
        for (unsigned i = 0; i < 16; ++i)
            if (d->st.streams[i]) BUF_RT((d3d_buffer *)d->st.streams[i])->read_at = at;
        if ((((const RhiDrawRecord *)header)->flags & RHI_DRAW_INDEXED_BIT) && d->st.indices)
            BUF_RT((d3d_buffer *)d->st.indices)->read_at = at;
    }
}

void d3d_rt_compare_record(d3d_device *d, const void *header, uint32_t bytes, d3d_rt_fn consume, void *indices)
{
    /* Restore every producer bookkeeping field: the one original draw must
     * still send its independent coarse snapshot after the candidate. */
    uint32_t bits[D3D_RT_DIRTY_WORDS], summary = d3d_rt_dirty_summary;
    uint16_t touched[D3D_RT_STATE_PIECES];
    uint32_t pending[2][9];
    memcpy(bits, d3d_rt_dirty_bits, sizeof bits);
    memcpy(touched, rhi_draw_dirty, sizeof touched);
    memcpy(pending, d->constants->pending, sizeof pending);
    uint32_t pending_summary = d->constants->pending_summary;
    targets_t previous_targets = sent_targets, t;
    void *previous_indices = d->st.indices;
    d->st.indices = indices;
    if (previous_indices != indices) D3D_RT_DIRTY(d, d->st.indices);
    memcpy(t.rt, d->rt, sizeof t.rt); t.ds = d->ds; t.backbuffer = d->backbuffer;
    int targets = memcmp(&t, &sent_targets, sizeof t) != 0;
    int changed = d3d_rt_dirty_summary || targets || rhi_constants_pending(d->constants);
    uint8_t *record = d3d_rt_begin(consume, bytes + (changed ? STATE_RESERVE : 4u));
    memcpy(record, header, bytes);
    int check = state_check; state_check = 0;
    uint32_t state_bytes = 4;
    if (changed) state_bytes = encode_state(d, record + bytes, 1, &t, targets);
    else memset(record + bytes, 0, 4);
    state_check = check;
    memcpy(record + offsetof(RhiDrawRecord, state_bytes), &state_bytes, sizeof state_bytes);
    d3d_rt_commit_size(bytes + state_bytes);
    d->st.indices = previous_indices;
    sent_targets = previous_targets;
    memcpy(d3d_rt_dirty_bits, bits, sizeof bits);
    memcpy(rhi_draw_dirty, touched, sizeof touched);
    d3d_rt_dirty_summary = summary;
    memcpy(d->constants->pending, pending, sizeof pending);
    d->constants->pending_summary = pending_summary;
}
