/* Production queue with scheduling jitter, lost notifications and GPU simulation. */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#define RHI_TRACE_EVENT(...) ((void)0)
static int rhi_trace_enabled;
int rhi_frame_route_check;
static void rhi_route_on_frame(void) {}
static void rhi_trace_event(const char *a, const char *b, const char *c, uint64_t n)
{ (void)a; (void)b; (void)c; (void)n; }
static void rhi_trace_tick(void) {}
static void void_log(const char *fmt, ...) { (void)fmt; }
static void void_fatal(const char *fmt, ...) { (void)fmt; abort(); }
static const char *void_data_dir(void) { return getenv("WAKE_TEST_DIR"); }
static _Thread_local int owns_machine;
static unsigned releases, reacquires;
int void_machine_is_owned(void) __attribute__((weak));
static void void_blocking_begin(void) { assert(owns_machine); owns_machine = 0; ++releases; }
static void void_blocking_end(void) { assert(!owns_machine); owns_machine = 1; ++reacquires; }
static uint64_t void_monotonic_ns(void)
{ struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + t.tv_nsec; }

/* Count actual parks/signals, and inject lost notifications without changing production code. */
static _Atomic unsigned parks, signals;
static _Thread_local unsigned local_parks;
static _Thread_local unsigned local_naps_50us;
static _Atomic int drop_notifications;
static int counted_wait(pthread_cond_t *cond, pthread_mutex_t *mutex, const struct timespec *deadline)
{ ++local_parks; atomic_fetch_add(&parks, 1); return pthread_cond_timedwait(cond, mutex, deadline); }
static int counted_wait_forever(pthread_cond_t *cond, pthread_mutex_t *mutex)
{ ++local_parks; atomic_fetch_add(&parks, 1); return pthread_cond_wait(cond, mutex); }
static int counted_nanosleep(const struct timespec *request, struct timespec *remaining)
{
    if (!request->tv_sec && request->tv_nsec == 50000) ++local_naps_50us;
    return nanosleep(request, remaining);
}
static int counted_signal(pthread_cond_t *cond)
{
    atomic_fetch_add(&signals, 1);
    return atomic_load(&drop_notifications) ? 0 : pthread_cond_broadcast(cond);
}
#define pthread_cond_timedwait counted_wait
#define pthread_cond_wait counted_wait_forever
#define pthread_cond_broadcast counted_signal
#define nanosleep counted_nanosleep
/* PRODUCTION_API */
/* PRODUCTION_QUEUE */
int void_machine_is_owned(void) { return owns_machine; }

static void jitter(unsigned *rng, unsigned max_us)
{
    *rng = *rng * 1664525u + 1013904223u;
    unsigned us = (*rng >> 8) % max_us;
    if (us) { struct timespec t = { 0, (long)us * 1000 }; nanosleep(&t, NULL); }
}
static void await_flag(_Atomic int *flag)
{
    uint64_t deadline = void_monotonic_ns() + 2000000000ull;
    while (!atomic_load(flag) && void_monotonic_ns() < deadline) sched_yield();
    assert(atomic_load(flag));
}

static uint32_t consumed;
typedef struct { uint32_t id, size; unsigned char data[]; } payload;
static void consume(void *args)
{
    payload *p = args;
    assert(p->id == ++consumed);
    for (uint32_t i = 0; i < p->size; i += 1997) assert(p->data[i] == (unsigned char)(p->id + i));
    if (!(p->id % 137)) { unsigned rng = p->id; jitter(&rng, 1000); }
}
static void submit(uint32_t id, uint32_t size)
{
    payload *p = d3d_rt_begin(consume, sizeof *p + size);
    p->id = id; p->size = size;
    for (uint32_t i = 0; i < size; ++i) p->data[i] = (unsigned char)(id + i);
    d3d_rt_commit();
}
static void readback(void *out) { *(uint32_t *)out = consumed; }
static void frame_complete(void *unused) { (void)unused; d3d_rt_frame_done(); }
static void render_exit(void *unused) { (void)unused; pthread_exit(NULL); }

typedef struct { _Atomic uint32_t answer; uint32_t serial, rt_serial; } d3d_query;
#define QRY_RT(q) (q)
#define S_FALSE_D3D 1u
static d3d_query query_state;
#define query_answer_word query_state.answer
#define query_serial query_state.rt_serial
/* PRODUCTION_QUERY_PUBLICATION */
static _Atomic uint64_t gpu_ready_at;
static _Atomic int gpu_pending;
static _Atomic unsigned idle_checks;
static int gpu_poll(int idle)
{
    if (idle) atomic_fetch_add(&idle_checks, 1);
    if (!atomic_load(&gpu_pending)) return 0;
    if (void_monotonic_ns() < atomic_load(&gpu_ready_at)) return 1;
    query_publish(&query_state, 3);
    atomic_store(&gpu_pending, 0);
    return 0;
}
typedef struct { uint32_t serial; unsigned delay_us; } query_args;
static void query_issue(void *args)
{
    query_args *q = args;
    query_serial = q->serial;
    atomic_store(&gpu_ready_at, void_monotonic_ns() + (uint64_t)q->delay_us * 1000);
    atomic_store(&gpu_pending, 1);
}

static void *complete_query(void *arg)
{
    unsigned rng = *(unsigned *)arg;
    jitter(&rng, 3000);
    query_serial = *(unsigned *)arg;
    query_publish(&query_state, 3);
    return NULL;
}

int main(int argc, char **argv)
{
    assert(argc >= 2);
    setbuf(stdout, NULL);
    owns_machine = 1;
    setenv("VOID_RENDER_THREAD", "1", 1);
    d3d_rt_start(); assert(d3d_rt_threaded());
    assert(render_wakeup == atoi(argv[1]));
    if (argc > 2) {
        assert(!render_wakeup_stats);
        uint32_t out = 0;
        d3d_rt_sync(readback, &out);
        assert(!out && !atomic_load(&wake_sites[WAKE_BYTES].waits));
        d3d_rt_call(render_exit, NULL, 0); d3d_rt_flush();
        assert(!pthread_join(render_thread, NULL));
        free(ring);
        puts("PASS missing/invalid switch defaults to hybrid; counters opt-in");
        return 0;
    }
    assert(render_wakeup_stats);
    printf("MODE %d\n", render_wakeup);
    /* A subsequent file edit must not change the mode already read at startup. */
    char path[1100]; snprintf(path, sizeof path, "%s/render-wakeup", void_data_dir());
    FILE *f = fopen(path, "w"); assert(f); fputs("1", f); fclose(f);
    d3d_rt_start(); assert(render_wakeup == atoi(argv[1]));
    unsigned rng = 12451;
    for (uint32_t i = 1; i <= 16000; ++i) {
        submit(i, i % 29 == 0 ? 65536 : 24);
        if (!(i % 31)) { d3d_rt_flush(); jitter(&rng, 400); }
        if (!(i % 113)) { uint32_t out = 0; d3d_rt_sync(readback, &out); assert(out == i); }
        if (!(i % 307)) { d3d_rt_frame_queued(); d3d_rt_call(frame_complete, NULL, 0); d3d_rt_frame_wait(0); }
    }
    d3d_rt_finish(); assert(consumed == 16000 && written > RING_BYTES);
    puts("PASS 16000 ordered records, ring wrap, random delays, readbacks and frame waits");

    /* A stopped GPU cannot make this loop run at the former 50 us cadence. */
    d3d_rt_set_idle(gpu_poll);
    query_args q = { 1, 150000 };
    d3d_rt_call(query_issue, &q, sizeof q); d3d_rt_finish();
    unsigned before = atomic_load(&idle_checks);
    uint64_t start = void_monotonic_ns();
    while (atomic_load(&gpu_pending)) d3d_rt_query_wait(&query_answer_word, q.serial);
    double seconds = (double)(void_monotonic_ns() - start) / 1e9;
    unsigned checks = atomic_load(&idle_checks) - before;
    if (render_wakeup != 0) assert(checks < 120);
    printf("PASS idle GPU fallback: %u checks / %.3f s = %.0f/s (50 us request ceiling: 20000/s)\n", checks, seconds, checks / seconds);

    for (unsigned serial = 2; serial <= 1000; ++serial) {
        q = (query_args){ serial, serial * 977u % 4000 };
        d3d_rt_call(query_issue, &q, sizeof q); d3d_rt_flush();
        uint64_t deadline = void_monotonic_ns() + 2000000000ull;
        while (atomic_load_explicit(&query_answer_word, memory_order_acquire) != (serial << 2 | 3)) {
            d3d_rt_query_wait(&query_answer_word, serial);
            assert(void_monotonic_ns() < deadline);
        }
    }
    d3d_rt_finish();
    puts("PASS 999 queued query/fence-style completions, no lost answers");

    /* Completion before, during and after arming; unrelated wakes are harmless. */
    for (unsigned serial = 1001; serial <= 1600; ++serial) {
        pthread_t producer;
        assert(!pthread_create(&producer, NULL, complete_query, &serial));
        if (serial % 3 == 0) jitter(&rng, 3500);
        d3d_rt_query_notify();
        while (atomic_load(&query_answer_word) != (serial << 2 | 3)) d3d_rt_query_wait(&query_answer_word, serial);
        assert(!pthread_join(producer, NULL));
        unsigned waited = local_parks;
        d3d_rt_query_wait(&query_answer_word, serial);
        assert(local_parks == waited); /* already-ready never condition-parks */
    }
    puts("PASS 600 query publication/park races and ready fast paths");

    query_state.serial = 1601;
    unsigned waited = local_parks, naps = local_naps_50us, prior_releases = releases;
    for (unsigned i = 0; i < 8; ++i) assert(query_pending_result(&query_state, 1) == S_FALSE_D3D);
    assert(local_parks == waited && releases == prior_releases);
    assert(query_pending_result(&query_state, 1) == S_FALSE_D3D);
    if (render_wakeup == 0) {
        assert(local_parks == waited && local_naps_50us == naps + 1);
        /* Legacy pending probes sleep 50 us even if publication overtook the call. */
        atomic_store(&query_answer_word, query_state.serial << 2 | 3);
        naps = local_naps_50us;
        d3d_rt_query_wait(&query_answer_word, query_state.serial);
        assert(local_naps_50us == naps + 1);
        assert(atomic_load(&wake_sites[WAKE_GPU_IDLE].parks));
        puts("PASS legacy 200/4000/2000 relax path, 50 us GPU and pending-FLUSH sleeps");
    } else assert(local_parks > waited);
    assert(releases >= prior_releases + 1 && owns_machine);
    waited = local_parks;
    assert(query_pending_result(&query_state, 0) == S_FALSE_D3D && !query_pending_spins && local_parks == waited);
    assert(!poll_calls[0] && !poll_pending[0] && !poll_pending_flush[0] && !poll_recorded && poll_sleep_ns);
    puts("PASS production pending-FLUSH helper: eight fast probes, publication wait, non-FLUSH reset");

    /* Nothing invokes a signal syscall when no consumer is armed. */
    await_flag(&render_sleeping);
    pthread_mutex_lock(&lock);
    unsigned sent = atomic_load(&signals);
    for (unsigned i = 0; i < 100000; ++i) d3d_rt_query_notify();
    assert(atomic_load(&signals) == sent);
    pthread_mutex_unlock(&lock);

    if (render_wakeup != 0) atomic_store(&drop_notifications, 1);
    await_flag(&render_sleeping);
    submit(16001, 24);
    d3d_rt_finish(); assert(consumed == 16001);
    atomic_store(&query_answer_word, 0);
    unsigned serial = 1700; pthread_t producer;
    assert(!pthread_create(&producer, NULL, complete_query, &serial));
    while (atomic_load(&query_answer_word) != (serial << 2 | 3)) d3d_rt_query_wait(&query_answer_word, serial);
    assert(!pthread_join(producer, NULL));
    /* Wrong serial and pending state must time out instead of being accepted. */
    start = void_monotonic_ns(); d3d_rt_query_wait(&query_answer_word, serial + 1);
    assert(void_monotonic_ns() - start >= (render_wakeup == 0 ? 50000ull : 1000000ull));
    atomic_store(&query_answer_word, serial << 2);
    start = void_monotonic_ns(); d3d_rt_query_wait(&query_answer_word, serial);
    assert(void_monotonic_ns() - start >= (render_wakeup == 0 ? 50000ull : 1000000ull));
    atomic_store(&drop_notifications, 0);
    puts("PASS stale/pending answers; modes 1/2 recover dropped work/progress/query notifications");

    await_flag(&render_sleeping);
    d3d_rt_call(render_exit, NULL, 0); d3d_rt_flush();
    assert(!pthread_join(render_thread, NULL));
    assert(!atomic_load(&render_sleeping) && !atomic_load(&game_sleeping) && !atomic_load(&query_sleeping));
    assert(releases && releases == reacquires && owns_machine);
    /* No waiter: publications must work while lock is held, with no signal,
     * mutex or clock syscall per command. The consumer has exited. */
    pthread_mutex_lock(&lock);
    sent = atomic_load(&signals);
    for (unsigned i = 0; i < 100000; ++i) { written += 16; publish(); }
    assert(atomic_load(&signals) == sent);
    pthread_mutex_unlock(&lock);
    puts("PASS 100000 work publications and 100000 query notifications with no waiter: zero signals");
    uint64_t total_parks = 0, total_wakes = 0, total_spin = 0;
    for (unsigned site = 0; site < WAKE_SITES; ++site) {
        wake_site *s = &wake_sites[site];
        total_parks += atomic_load(&s->parks);
        total_wakes += atomic_load(&s->wakes);
        total_spin += atomic_load(&s->spin_ns);
        assert(atomic_load(&s->wakes) <= atomic_load(&s->parks));
        assert(atomic_load(&s->max_park_ns) <= atomic_load(&s->park_ns));
    }
    assert(total_parks && total_wakes);
    assert(render_wakeup == 1 ? !total_spin : total_spin > 0);
    if (render_wakeup == 2) {
        /* Real wait durations above must have changed at least one budget. */
        assert(atomic_load(&wake_sites[WAKE_QUERY].budget_ns) != 30000);
        wake_site *s = &wake_sites[WAKE_QUERY];
        atomic_store(&s->budget_ns, 30000); s->near_votes = s->long_votes = 0;
        for (unsigned i = 0; i < 4; ++i) wake_adapt(WAKE_QUERY, 35000, 1);
        assert(atomic_load(&s->budget_ns) == 37500);
        for (unsigned i = 0; i < 4; ++i) wake_adapt(WAKE_QUERY, 1000000, 1);
        assert(atomic_load(&s->budget_ns) == 28125);
        for (unsigned i = 0; i < 400; ++i) wake_adapt(WAKE_QUERY, 0, 0);
        assert(atomic_load(&s->budget_ns) == 2000);
        for (unsigned i = 0; i < 400; ++i) wake_adapt(WAKE_QUERY, atomic_load(&s->budget_ns), 1);
        assert(atomic_load(&s->budget_ns) == 100000);
        /* Known pending GPU/blocked producer and aged in-flight records skip spin. */
        atomic_store(&render_gpu_pending, 1);
        assert(!wake_can_spin(WAKE_QUERY, void_monotonic_ns(), 30000));
        assert(!wake_can_spin(WAKE_BYTES, void_monotonic_ns(), 30000));
        assert(!wake_can_spin(WAKE_FRAME, void_monotonic_ns(), 30000));
        assert(!wake_can_spin(WAKE_GPU_IDLE, void_monotonic_ns(), 30000));
        atomic_store(&render_gpu_pending, 0);
        atomic_store(&render_blocked, 1);
        assert(!wake_can_spin(WAKE_BYTES, void_monotonic_ns(), 30000));
        atomic_store(&render_blocked, 0);
        atomic_store(&render_batch_start_ns, void_monotonic_ns() - 1000000);
        assert(!wake_can_spin(WAKE_FRAME, void_monotonic_ns(), 30000));
        atomic_store(&game_blocked, 1);
        assert(!wake_can_spin(WAKE_WORK, void_monotonic_ns(), 30000));
        puts("PASS measured adaptation, growth/shrink/clamps and GPU/producer spin bypass");
    }
    free(ring);
    puts("PASS drain and shutdown from parked consumer; guest ownership balanced");
    return 0;
}
