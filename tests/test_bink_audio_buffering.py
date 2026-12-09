"""Run the actual Bink mixer/driver with a deterministic AAudio sink, no device.

Windows uses the installed WSL C compiler; Linux uses cc. All generated files
stay under build/relay-20261202/BA-host. No guest movies are required.
"""
import os
import argparse
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build/relay-20261202/BA-host"

AAUDIO = r"""
#include <stdint.h>
typedef int32_t aaudio_result_t;
typedef int32_t aaudio_data_callback_result_t;
typedef struct { int unused; } AAudioStream;
typedef struct { int unused; } AAudioStreamBuilder;
enum { AAUDIO_OK = 0, AAUDIO_CALLBACK_RESULT_CONTINUE = 0,
       AAUDIO_CALLBACK_RESULT_STOP = 1, AAUDIO_DIRECTION_OUTPUT = 0,
       AAUDIO_FORMAT_PCM_I16 = 1, AAUDIO_SHARING_MODE_SHARED = 1,
       AAUDIO_PERFORMANCE_MODE_NONE = 10, AAUDIO_ERROR_INVALID_FORMAT = -1 };
static AAudioStream stream;
static AAudioStreamBuilder builder;
static int starts, closes, sink_rate;
static int AAudio_createStreamBuilder(AAudioStreamBuilder **p) { *p = &builder; return 0; }
#define HINT(name) static void AAudioStreamBuilder_##name(AAudioStreamBuilder *b, int v) { (void)b; (void)v; }
HINT(setDirection) HINT(setFormat) HINT(setChannelCount)
HINT(setSharingMode) HINT(setPerformanceMode)
static void AAudioStreamBuilder_setSampleRate(AAudioStreamBuilder *b, int v) { (void)b; sink_rate = v; }
static void AAudioStreamBuilder_setDataCallback(AAudioStreamBuilder *b,
    aaudio_data_callback_result_t (*cb)(AAudioStream *, void *, void *, int32_t), void *u)
{ (void)b; (void)cb; (void)u; }
static void AAudioStreamBuilder_setErrorCallback(AAudioStreamBuilder *b,
    void (*cb)(AAudioStream *, void *, aaudio_result_t), void *u)
{ (void)b; (void)cb; (void)u; }
static int AAudioStreamBuilder_openStream(AAudioStreamBuilder *b, AAudioStream **p)
{ (void)b; *p = &stream; return 0; }
static void AAudioStreamBuilder_delete(AAudioStreamBuilder *b) { (void)b; }
static int AAudioStream_getSampleRate(AAudioStream *s) { (void)s; return sink_rate; }
static int AAudioStream_getChannelCount(AAudioStream *s) { (void)s; return 2; }
static int AAudioStream_getFormat(AAudioStream *s) { (void)s; return AAUDIO_FORMAT_PCM_I16; }
static int AAudioStream_getXRunCount(AAudioStream *s) { (void)s; return 0; }
static int AAudioStream_getFramesPerBurst(AAudioStream *s) { (void)s; return 480; }
static int AAudioStream_getBufferSizeInFrames(AAudioStream *s) { (void)s; return 1920; }
static int AAudioStream_requestStart(AAudioStream *s) { (void)s; ++starts; return 0; }
static int AAudioStream_requestStop(AAudioStream *s) { (void)s; return 0; }
static int AAudioStream_close(AAudioStream *s) { (void)s; ++closes; return 0; }
"""

FIXTURE = r"""
#define UT3_ANDROID_APP
#define VOID_HOST_H
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <assert.h>
#include <unistd.h>
#include <stdatomic.h>
#include <pthread.h>
#include <sched.h>
/* Inject a guest-thread action just before the callback observes TRACK_ON.
 * This makes the enable-vs-callback interleaving deterministic, no sleeps. */
static const void *interleave_target;
static void (*interleave_action)(void);
static const void *after_load_target;
static void (*after_load_action)(void);
static void after_load(const void *p)
{
    if (p == after_load_target && after_load_action) {
        void (*action)(void) = after_load_action;
        after_load_action = NULL;
        action();
    }
}
static void interleave_load(const void *p)
{
    if (p == interleave_target && interleave_action) {
        void (*action)(void) = interleave_action;
        interleave_action = NULL;
        action();
    }
}
#undef atomic_load_explicit
#define atomic_load_explicit(p, order) __extension__ ({ \
    interleave_load(p); __auto_type snapshot = __atomic_load_n(p, order); \
    after_load(p); snapshot; })
typedef void (*void_fn)(void);
static uint8_t guest[4 * 1024 * 1024];
static uint32_t g_eax, g_esp, alloc_at = 0x10000, allocations;
static uint64_t now = 1000000000, epoch;
static const char *test_data_dir = ".";
static unsigned dispatch_queries;
#define GPTR(va) (guest + (uint32_t)(va))
#define MEM32(va) (*(uint32_t *)GPTR(va))
#define ARG(n) MEM32(g_esp + 4 + 4 * (n))
static uint64_t void_audio_pause_state(void) { return epoch; }
static uint64_t void_monotonic_ns(void) { return now; }
static int void_vm_writable(uint32_t p, uint32_t n) { return p && (uint64_t)p + n <= sizeof guest; }
static int void_vm_readable(uint32_t p, uint32_t n) { return void_vm_writable(p, n); }
static uint32_t void_galloc(uint32_t n)
{ uint32_t p = alloc_at; alloc_at += (n + 15) & ~15u; assert(void_vm_writable(p, n)); ++allocations; return p; }
static void void_gfree(uint32_t p) { assert(p && allocations); --allocations; }
static uint32_t void_thunk(void_fn f, const char *s) { (void)f; (void)s; return 1; }
static void void_log(const char *f, ...) { (void)f; }
static const char *void_data_dir(void) { return test_data_dir; }
static void_fn void_dispatch_find(uint32_t p) { (void)p; ++dispatch_queries; return NULL; }
static void void_dispatch_add(uint32_t p, void_fn f) { (void)p; (void)f; }
#include "android/host/bink_audio.c"

static uint32_t call(void_fn fn, uint32_t sound, uint32_t value)
{
    g_esp = 0x100; MEM32(0x104) = sound; MEM32(0x108) = value;
    fn(); return g_eax;
}

static void fill(movie_track *t, int sample)
{
    assert(can_fill(t));
    if (t->bits == 8) memset(GPTR(t->stage), sample, t->chunk);
    else for (unsigned i = 0; i < t->chunk / 2; ++i) ((int16_t *)GPTR(t->stage))[i] = (int16_t)sample;
    assert(call(snd_unlock, t->sound, t->chunk));
    assert(atomic_load(&t->written) - atomic_load(&t->played) <= t->movie->capacity);
}

static void fill_ring(movie_track *t, int sample)
{
    while (can_fill(t)) fill(t, sample);
}

static void close_movie(void)
{
    while (movies) {
        movie_track *t = atomic_load(&movies->tracks);
        while (atomic_load(&t->state) & TRACK_CLOSED) t = t->next;
        call(snd_close, t->sound, 0);
    }
    assert(!allocations);
}

static void slow_producer(unsigned rate, unsigned bits, unsigned channels)
{
    unsigned owner = 0x1000, sound = 0x2000;
    memset(GPTR(owner), 0, 0x400);
    MEM32(owner + 0x268) = 1000;
    int start = starts;
    assert(open_track(sound, rate, bits, channels, owner));
    movie_audio *m = movies;
    movie_track *t = atomic_load(&m->tracks);
    fill(t, bits == 8 ? 129 : 256);
    assert(!m->stream && starts == start);
    /* A weak CPU takes 180 ms to deliver the initial decoded block. */
    now += 180000000;
    fill_ring(t, bits == 8 ? 129 : 256);
    assert(m->stream && starts == start + 1);
    assert(MEM32(owner + 0x268) == 1180);
    int16_t output[1024 * 2];
    /* Producer wakes every 120 ms: longer than the old 40 ms prime. */
    for (unsigned cycle = 0; cycle < 30; ++cycle) {
        unsigned frames = rate * 12 / 100;
        while (frames) {
            unsigned n = frames > 1024 ? 1024 : frames;
            assert(mix_movie(NULL, m, output, n) == AAUDIO_CALLBACK_RESULT_CONTINUE);
            for (unsigned i = 0; i < n * 2; ++i) assert(output[i] == 256);
            frames -= n;
        }
        now += 120000000;
        fill_ring(t, bits == 8 ? 129 : 256);
    }
    assert(!m->missing_frames && !atomic_load(&m->waiting_frames));
    assert(!m->stats && !m->callbacks && !m->refills);
    /* A real starvation is counted once; waiting cannot repeatedly set
     * BINK_DROPPED and make the guest throw away the next refill. */
    while (atomic_load(&t->written) - atomic_load(&t->played) >= 1024)
        mix_movie(NULL, m, output, 1024);
    mix_movie(NULL, m, output, 1024);
    assert(m->missing_frames && !atomic_load(&m->primed));
    uint64_t played = atomic_load(&t->played), missing = m->missing_frames;
    for (unsigned i = 0; i < 10; ++i) {
        mix_movie(NULL, m, output, 1024);
        for (unsigned n = 0; n < 2048; ++n) assert(!output[n]);
        assert(atomic_load(&t->played) == played && m->missing_frames == missing);
        call(snd_ready, sound, 0);
        assert(!MEM32(sound + BINK_DROPPED));
    }
    uint32_t clock = MEM32(owner + 0x268);
    fill_ring(t, bits == 8 ? 129 : 256);
    assert(atomic_load(&t->played) == played);
    mix_movie(NULL, m, output, 128);
    for (unsigned n = 0; n < 256; ++n) assert(output[n] == 256);
    call(snd_ready, sound, 0);
    assert(MEM32(owner + 0x268) == clock + atomic_load(&m->waiting_frames) * 1000 / rate);
    assert(!MEM32(sound + BINK_DROPPED));
    /* Pause, disconnect and route recreation preserve the PCM cursor. */
    call(snd_pause, sound, 1);
    played = atomic_load(&t->played);
    mix_movie(NULL, m, output, 128);
    assert(atomic_load(&t->played) == played);
    call(snd_pause, sound, 0);
    stream_error(m->stream, m, -1);
    assert(mix_movie(NULL, m, output, 128) == AAUDIO_CALLBACK_RESULT_STOP);
    service_stream(m);
    assert(m->stream && !atomic_load(&m->disconnected));
    assert(atomic_load(&t->played) == played);
    epoch = 1;
    assert(mix_movie(NULL, m, output, 128) == AAUDIO_CALLBACK_RESULT_STOP);
    service_stream(m); assert(!m->stream);
    epoch = 2; service_stream(m); assert(m->stream);
    epoch = m->pause_epoch;
    close_movie();
    printf("PASS %u Hz %u-bit %u-channel: delayed producer, starvation, clock, lifecycle, close\n", rate, bits, channels);
}

static void tracks(void)
{
    assert(open_track(0x2000, 44100, 16, 1, 0x1000));
    movie_audio *m = movies;
    assert(open_track(0x2200, 22050, 16, 1, 0x1000));
    movie_track *speech = atomic_load(&m->tracks), *music = speech->next;
    fill_ring(music, 100);
    assert(!m->stream); /* All enabled tracks must have PCM before start. */
    fill_ring(speech, 200);
    assert(m->stream);
    int16_t output[512 * 2];
    mix_movie(NULL, m, output, 512);
    for (unsigned i = 0; i < 1024; ++i) assert(output[i] == 300);
    call(snd_onoff, speech->sound, 0);
    mix_movie(NULL, m, output, 512);
    for (unsigned i = 0; i < 1024; ++i) assert(output[i] == 100);
    call(snd_onoff, speech->sound, 1);
    /* Turning a language track back on must not replay its old queued PCM. */
    assert(atomic_load(&speech->discard) == atomic_load(&speech->written));
    mix_movie(NULL, m, output, 512); /* callback acknowledges discard before reuse */
    assert(can_fill(speech));
    close_movie();
    puts("PASS multi-track startup, 22050 resampling, language off/on and skip");
}

static void sequence(void)
{
    memset(GPTR(0x1000), 0, 0x400);
    assert(open_track(0x2000, 48000, 16, 2, 0x1000));
    movie_audio *m = movies;
    movie_track *t = atomic_load(&m->tracks);
    uint64_t input = 0, expected = 0;
    int16_t output[1024 * 2];
    for (unsigned cycle = 0; cycle < 100; ++cycle) {
        /* Periodically starve the callback; a queued sequence must retain
         * every frame exactly once, including at the circular-buffer seam. */
        if (cycle % 9 < 5) while (can_fill(t)) {
            for (unsigned i = 0; i < t->chunk / 4; ++i, ++input) {
                ((int16_t *)GPTR(t->stage))[2 * i] = (int16_t)(input % 30000);
                ((int16_t *)GPTR(t->stage))[2 * i + 1] = (int16_t)(-(int)(input % 30000));
            }
            assert(call(snd_unlock, t->sound, t->chunk));
        }
        for (unsigned n = 0; n < 8; ++n) {
            uint64_t before = atomic_load(&t->played);
            mix_movie(NULL, m, output, 1024);
            uint64_t mixed = atomic_load(&t->played) - before;
            for (unsigned i = 0; i < mixed; ++i, ++expected) {
                assert(output[2 * i] == (int16_t)(expected % 30000));
                assert(output[2 * i + 1] == (int16_t)(-(int)(expected % 30000)));
            }
            for (unsigned i = (unsigned)mixed; i < 1024; ++i)
                assert(!output[2 * i] && !output[2 * i + 1]);
        }
    }
    assert(expected > 48000 && expected <= input);
    close_movie();
    puts("PASS ordered stereo PCM across wrap and repeated starvation: no skip/replay");
}

static void short_clip(void)
{
    memset(GPTR(0x1000), 0, 0x400);
    MEM32(0x1008) = 1; MEM32(0x1014) = 30000; MEM32(0x1018) = 1001;
    assert(open_track(0x2000, 44100, 16, 1, 0x1000));
    movie_audio *m = movies;
    movie_track *t = atomic_load(&m->tracks);
    assert(start_frames(m) == 1472);
    memset(GPTR(t->stage), 0, t->chunk);
    assert(call(snd_unlock, t->sound, 1472 * 2));
    assert(m->stream);
    /* A pending language discard before startup must not need a callback
     * from a stream which has not started yet. */
    close_stream(m);
    call(snd_onoff, t->sound, 0);
    call(snd_onoff, t->sound, 1);
    assert(can_fill(t) && atomic_load(&t->played) == atomic_load(&t->written));
    close_movie();
    puts("PASS rational-frame-rate short clip and discard before stream startup");
}

static uint64_t jittered_unmute(int old_gate)
{
    memset(GPTR(0x1000), 0, 0x400);
    MEM32(0x1268) = 1000;
    assert(open_track(0x2000, 48000, 16, 2, 0x1000));
    movie_audio *m = movies;
    movie_track *t = atomic_load(&m->tracks);
    /* AAudio is already running when the guest unmutes/re-enables sound.
     * The old path discarded all PCM but kept primed=1, bypassing 540 ms. */
    fill_ring(t, 256);
    assert(m->stream && atomic_load(&m->primed));
    call(snd_onoff, t->sound, 0);
    int16_t output[480 * 2];
    mix_movie(NULL, m, output, 480); /* acknowledge old PCM's discard */
    call(snd_onoff, t->sound, 1);
    if (old_gate) {
#ifdef BINK_TRACK_STATES
        uint64_t state = atomic_load(&t->state);
        atomic_store(&t->state, (state & ~(uint64_t)TRACK_MODE) | PLAYING);
#else
        atomic_store(&m->rearm, 0); /* exact BA gate behavior */
#endif
    }
    uint64_t old_written = atomic_load(&t->written);
    uint64_t audible_at = 0, waiting_at = 0;
    unsigned quantum = 0, due = 0;
    static const unsigned jitter[] = {0, 120, 10, 90, 0, 70, 120, 20};
    for (unsigned ms = 0; ms < 8000; ms += 10) {
        /* One rounded 50 ms Bink quantum at each nominal deadline, delayed
         * by at most 120 ms. Late work catches up, never fabricates samples. */
        while (ms >= due && can_fill(t)) {
            fill(t, 256);
            ++quantum;
            unsigned next = quantum * 50 + jitter[quantum % 8];
            if (next > due) due = next;
        }
        now += 10000000;
        mix_movie(NULL, m, output, 480);
        if (atomic_load(&m->primed) && !audible_at) {
            audible_at = now;
            waiting_at = atomic_load(&m->waiting_frames);
        }
        if (!old_gate && audible_at) {
            assert(atomic_load(&m->waiting_frames) == waiting_at);
            for (unsigned i = 0; i < 960; ++i) assert(output[i] == 256);
        }
        call(snd_ready, t->sound, 0);
    }
    assert(audible_at && m->refill_gap_max <= 170000000);
    assert(atomic_load(&t->played) > old_written + 6 * 48000);
    uint64_t missing = m->missing_frames;
    if (!old_gate) {
        assert(!missing && !m->episodes && waiting_at);
        /* Existing Bink wall-clock credit accounts for the complete wait,
         * with sub-ms rounding error, well below one video frame. */
        assert(MEM32(0x1268) == 1000 + waiting_at * 1000 / m->rate);
        assert(m->callback_min == 480 && m->callback_max == 480);
        assert(m->enables == 1 && m->refills > 100 && !MEM32(0x205c));
    } else {
        assert(missing && m->episodes && m->episode_ns && m->episode_max);
        assert(m->gaps[0].duration && m->gaps[0].frames == 480 && m->gaps[0].fill < 480);
        assert(m->gaps[0].refill_age >= 50000000);
    }
    close_movie();
    return missing;
}

static void opt_out(void)
{
    char directory[] = "/tmp/ut3-bink-XXXXXX", path[128];
    assert(mkdtemp(directory));
    test_data_dir = directory;
    snprintf(path, sizeof path, "%s/bink-audio-native", directory);
    FILE *f = fopen(path, "wb");
    assert(f && fputc('0', f) == '0' && !fclose(f));
    unsigned queries = dispatch_queries;
    ut3_bink_audio_init();
    assert(dispatch_queries == queries); /* opt-out never hooks the factory */
    assert(!remove(path));
    assert(!setenv("UT3_EXECUTION_MODE", "exact", 1));
    ut3_bink_audio_init();
    assert(dispatch_queries == queries);
    assert(!unsetenv("UT3_EXECUTION_MODE"));
    ut3_bink_audio_init();
    assert(dispatch_queries == queries + 1); /* default attempts native hook */
    test_data_dir = ".";
    assert(!rmdir(directory));
    puts("PASS explicit bink-audio-native=0 and exact-mode fallback");
}

static void late_enable(void)
{
    memset(GPTR(0x1000), 0, 0x400);
    MEM32(0x1008) = 300; MEM32(0x1014) = 30; MEM32(0x1018) = 1;
    assert(open_track(0x2000, 48000, 16, 2, 0x1000));
    movie_audio *m = movies;
    movie_track *t = atomic_load(&m->tracks);
    fill_ring(t, 256);
    int16_t output[480 * 2];
    for (unsigned frame = 299; frame <= 300; ++frame) {
        MEM32(0x100c) = frame;
        call(snd_onoff, t->sound, 0);
        mix_movie(NULL, m, output, 480);
        call(snd_onoff, t->sound, 1);
        mix_movie(NULL, m, output, 480); /* discard acknowledgement */
        assert(!atomic_load(&m->primed));
        assert(start_frames(m) == (frame == 299 ? 1600u : 1u));
        fill(t, 256);
        mix_movie(NULL, m, output, 480);
        assert(atomic_load(&m->primed) && !m->missing_frames);
        for (unsigned i = 0; i < 960; ++i) assert(output[i] == 256);
    }
    close_movie();
    puts("PASS track enable in the last two video frames: reachable tail reservoir");
}

static movie_track *enable_during_scan;
static void enable_and_fill(void)
{
    call(snd_onoff, enable_during_scan->sound, 1);
    fill(enable_during_scan, 256);
}

static void concurrent_enable(void)
{
    memset(GPTR(0x1000), 0, 0x400);
    assert(open_track(0x2000, 48000, 16, 2, 0x1000));
    movie_audio *m = movies;
    movie_track *t = atomic_load(&m->tracks);
    fill_ring(t, 256);
    call(snd_onoff, t->sound, 0);
    int16_t output[480 * 2];
    mix_movie(NULL, m, output, 480);
    uint64_t played = atomic_load(&t->played);
    enable_during_scan = t;
    interleave_target = &t->state;
    interleave_action = enable_and_fill;
    mix_movie(NULL, m, output, 480);
    assert(!interleave_action && !atomic_load(&m->primed));
    assert(atomic_load(&t->played) == played && !m->missing_frames);
    for (unsigned i = 0; i < 960; ++i) assert(!output[i]);
    interleave_target = NULL;
    fill_ring(t, 256);
    mix_movie(NULL, m, output, 480);
    for (unsigned i = 0; i < 960; ++i) assert(output[i] == 256);
    close_movie();
    puts("PASS enable during callback track scan: fresh first quantum retains prime gate");
}


/* V7a probes use public driver operations and old fields so the same fixture
 * can be run against the frozen pre-fix source, one finding at a time. */
static movie_track *one_track(unsigned rate, unsigned bits, unsigned channels)
{
    memset(GPTR(0x1000), 0, 0x400);
    MEM32(0x1268) = 1000;
    assert(open_track(0x2000, rate, bits, channels, 0x1000));
    return atomic_load(&movies->tracks);
}

static void fill_28704(movie_track *t, int sample)
{
    assert(t->rate == 48000 && t->bits == 16 && t->channels == 2);
    for (unsigned refill = 0; refill < 12; ++refill) {
        for (unsigned n = 0; n < t->chunk / 2; ++n) ((int16_t *)GPTR(t->stage))[n] = (int16_t)sample;
        assert(call(snd_unlock, t->sound, 2392 * 4));
    }
    assert(atomic_load(&t->written) == 28704);
}

static void pending_discard_stopped(void)
{
    for (unsigned background = 0; background < 2; ++background) {
        movie_track *t = one_track(48000, 16, 2);
        movie_audio *m = t->movie;
        fill_28704(t, 256);
        call(snd_onoff, t->sound, 0);
        call(snd_onoff, t->sound, 1);
        if (background) ++epoch;
        else stream_error(m->stream, m, -1);
        int16_t output[960];
        assert(mix_movie(NULL, m, output, 480) == AAUDIO_CALLBACK_RESULT_STOP);
        call(snd_ready, t->sound, 0);
        assert(atomic_load(&t->played) >= atomic_load(&t->discard));
        assert(can_fill(t));
        if (background) ++epoch;
        assert(call(snd_ready, t->sound, 0));
        fill_ring(t, 256);
        assert(m->stream);
        mix_movie(NULL, m, output, 480);
        for (unsigned i = 0; i < 960; ++i) assert(output[i] == 256);
        close_movie();
    }
    puts("PASS V7a-1 full 28704-frame pending discard after disconnect/background");
}

static void toggle_after_discard(void)
{
    call(snd_onoff, enable_during_scan->sound, 0);
    call(snd_onoff, enable_during_scan->sound, 1);
}

static void stale_scan(void)
{
    movie_track *t = one_track(48000, 16, 2);
    movie_audio *m = t->movie;
    fill_ring(t, 256);
    enable_during_scan = t;
    after_load_target = &t->discard;
    after_load_action = toggle_after_discard;
    int16_t output[960];
    mix_movie(NULL, m, output, 480);
    assert(!after_load_action);
    for (unsigned i = 0; i < 960; ++i) assert(!output[i]);
    after_load_target = NULL;
    mix_movie(NULL, m, output, 480); /* acknowledge exactly the new discard */
    fill(t, 256);
    mix_movie(NULL, m, output, 480);
    assert(!m->missing_frames && !atomic_load(&m->primed));
    for (unsigned i = 0; i < 960; ++i) assert(!output[i]);
    fill_ring(t, 256);
    mix_movie(NULL, m, output, 480);
    for (unsigned i = 0; i < 960; ++i) assert(output[i] == 256);
    close_movie();
    /* A speech OFF snapshot must not acknowledge an enable published after
     * that snapshot merely because old music has enough queued lead. */
    t = one_track(48000, 16, 2);
    m = t->movie;
    assert(open_track(0x2200, 48000, 16, 2, 0x1000));
    movie_track *speech = atomic_load(&m->tracks);
    fill_ring(t, 100); fill_ring(speech, 200);
    mix_movie(NULL, m, output, 480);
    call(snd_onoff, speech->sound, 0);
    mix_movie(NULL, m, output, 480);
    enable_during_scan = speech;
    after_load_target = &speech->state;
    after_load_action = enable_and_fill;
    mix_movie(NULL, m, output, 480);
    after_load_target = NULL;
    mix_movie(NULL, m, output, 480);
    for (unsigned i = 0; i < 960; ++i) assert(output[i] == 100);
    assert(!m->missing_frames);
    close_movie();
    puts("PASS V7a-2 toggle after old discard/OFF snapshot cannot consume new generation");
}

static void joining_track(void)
{
    for (unsigned late = 0; late < 2; ++late) {
        movie_track *music = one_track(48000, 16, 2);
        movie_audio *m = music->movie;
        MEM32(0x1008) = 1000; MEM32(0x1014) = 100; MEM32(0x1018) = 1;
        assert(open_track(0x2200, 48000, 16, 2, 0x1000));
        movie_track *speech = atomic_load(&m->tracks);
        fill_28704(music, 100); fill_ring(speech, 200);
        int16_t output[960];
        mix_movie(NULL, m, output, 480);
        call(snd_onoff, speech->sound, 0);
        mix_movie(NULL, m, output, 480);
        /* Future speech is decoded at 100 ms while music is at 20 ms.
         * Also test speech at 10 ms: discard overlap to meet the live head. */
        uint64_t start = late ? 480 : 4800;
        MEM32(0x100c) = late ? 2 : 11;
        call(snd_onoff, speech->sound, 1);
        uint64_t clock = atomic_load(&m->played_frames);
        uint64_t wait = atomic_load(&m->waiting_frames);
        mix_movie(NULL, m, output, 480);
        for (unsigned i = 0; i < 960; ++i) assert(output[i] == 100);
        assert(atomic_load(&m->played_frames) == clock + 480);
        uint64_t produced = 0;
        while (can_fill(speech)) {
            for (unsigned i = 0; i < 2392; ++i, ++produced) {
                int16_t sample = (int16_t)(1000 + (start + produced) % 10000);
                ((int16_t *)GPTR(speech->stage))[2 * i] = sample;
                ((int16_t *)GPTR(speech->stage))[2 * i + 1] = sample;
            }
            assert(call(snd_unlock, speech->sound, 2392 * 4));
        }
        for (unsigned cycle = 0; cycle < 20; ++cycle) {
            clock = atomic_load(&m->played_frames);
            mix_movie(NULL, m, output, 480);
            for (unsigned i = 0; i < 480; ++i) {
                int16_t sample = 100;
                if (clock + i >= start) sample += (int16_t)(1000 + (clock + i) % 10000);
                assert(output[2 * i] == sample && output[2 * i + 1] == sample);
            }
            fill_ring(music, 100);
            assert(atomic_load(&m->waiting_frames) == wait);
        }
        assert(!m->missing_frames && MEM32(0x1268) == 1000);
        /* An independently starved speech track is still visible in stats,
         * while music and the movie clock continue without buffering credit. */
        while (atomic_load(&speech->written) > atomic_load(&speech->played)) {
            mix_movie(NULL, m, output, 480);
            fill_ring(music, 100);
        }
        mix_movie(NULL, m, output, 480);
        for (unsigned i = 0; i < 960; ++i) assert(output[i] == 100);
        assert(m->missing_frames && atomic_load(&m->waiting_frames) == wait);
        assert(MEM32(0x1268) == 1000);
        close_movie();
    }
    puts("PASS V7a-3 independent speech priming, continuous music, future/past PCM alignment");
}

static void exhaust(movie_audio *m, movie_track *t)
{
    int16_t output[2048];
    while (atomic_load(&t->written) > atomic_load(&t->played)) mix_movie(NULL, m, output, 1024);
    mix_movie(NULL, m, output, 1024);
}

static void recovery_tail(void)
{
    movie_track *t = one_track(48000, 16, 2);
    movie_audio *m = t->movie;
    MEM32(0x1008) = 300; MEM32(0x1014) = 30; MEM32(0x1018) = 1;
    fill_ring(t, 256); exhaust(m, t);
    MEM32(0x100c) = 299;
    fill(t, 256); /* final 2432 frames must not wait for stale 25920 gate */
    int16_t output[960];
    mix_movie(NULL, m, output, 480);
    for (unsigned i = 0; i < 960; ++i) assert(output[i] == 256);
    MEM32(0x100c) = 300;
    call(snd_onoff, t->sound, 0); mix_movie(NULL, m, output, 480);
    call(snd_onoff, t->sound, 1); fill(t, 256);
    mix_movie(NULL, m, output, 480);
    exhaust(m, t);
    MEM32(0x100c) = 1; /* wrap must restore the normal gate */
    fill(t, 256);
    uint64_t played = atomic_load(&t->played);
    mix_movie(NULL, m, output, 480);
    assert(atomic_load(&t->played) == played && !atomic_load(&m->primed));
    assert(start_frames(m) == 25920);
    close_movie();
    t = one_track(48000, 16, 2); m = t->movie;
    fill_ring(t, 256); exhaust(m, t);
    fill(t, 256);
    played = atomic_load(&t->played);
    mix_movie(NULL, m, output, 480);
    assert(atomic_load(&t->played) == played); /* unknown duration: normal lead */
    assert(call(snd_unlock, t->sound, 0)); /* explicit producer end, no fresh PCM */
    mix_movie(NULL, m, output, 480);
    for (unsigned i = 0; i < 960; ++i) assert(output[i] == 256);
    exhaust(m, t);
    uint64_t wait = atomic_load(&m->waiting_frames);
    for (unsigned i = 0; i < 3; ++i) mix_movie(NULL, m, output, 480);
    assert(atomic_load(&m->waiting_frames) == wait); /* EOF is not starvation */
    close_movie();
    t = one_track(48000, 16, 2); m = t->movie;
    fill(t, 256); assert(!m->stream);
    assert(call(snd_unlock, t->sound, 0));
    assert(m->stream); /* EOF also releases an unknown short startup clip */
    mix_movie(NULL, m, output, 480);
    for (unsigned i = 0; i < 960; ++i) assert(output[i] == 256);
    close_movie();
    /* Closing one producer releases its buffered final PCM while the movie
     * remains alive. The final movie close still cancels/joins for skip. */
    t = one_track(48000, 16, 2); m = t->movie;
    fill_ring(t, 256); exhaust(m, t); fill(t, 256);
    assert(open_track(0x2200, 48000, 16, 2, 0x1000));
    call(snd_close, t->sound, 0);
    mix_movie(NULL, m, output, 480);
    for (unsigned i = 0; i < 960; ++i) assert(output[i] == 256);
    close_movie();
    puts("PASS V7a-4 fresh tail gate after starvation/wrap; unknown EOF drains 2432-frame tail");
}

static void interrupted_prime(void)
{
    movie_track *t = one_track(48000, 16, 2);
    movie_audio *m = t->movie;
    fill_ring(t, 256);
    int16_t output[960];
    mix_movie(NULL, m, output, 480);
    call(snd_onoff, t->sound, 0); mix_movie(NULL, m, output, 480);
    call(snd_onoff, t->sound, 1); fill(t, 256);
    mix_movie(NULL, m, output, 480); /* consumed rearm, only 2432 / 25920 */
    assert(!atomic_load(&m->primed));
    uint64_t played = atomic_load(&t->played);
    stream_error(m->stream, m, -1);
    service_stream(m);
    if (m->stream) mix_movie(NULL, m, output, 480);
    assert(!atomic_load(&m->primed) && atomic_load(&t->played) == played);
    fill_ring(t, 256);
    assert(m->stream);
    mix_movie(NULL, m, output, 480);
    for (unsigned i = 0; i < 960; ++i) assert(output[i] == 256);
    /* A genuinely PLAYING retained tail still restarts immediately. */
    stream_error(m->stream, m, -1);
    service_stream(m); assert(m->stream);
    close_movie();
    puts("PASS V7a-5 reopen preserves interrupted priming and retained playing PCM");
}

static void reachable_gate(void)
{
    static const unsigned formats[][3] = {
        {5900, 8, 1}, {5900, 8, 2}, {5900, 16, 1}, {5900, 16, 2},
        {7999, 8, 1}, {44101, 16, 2}, {48000, 16, 2}};
    for (unsigned i = 0; i < sizeof formats / sizeof formats[0]; ++i) {
        movie_track *t = one_track(formats[i][0], formats[i][1], formats[i][2]);
        movie_audio *m = t->movie;
        fill_ring(t, t->bits == 8 ? 129 : 256);
        if (!i) assert(atomic_load(&t->written) == 3072 && m->capacity == 3540);
        assert(m->stream && start_frames(m) <= atomic_load(&t->written));
        int16_t output[512];
        mix_movie(NULL, m, output, 256);
        for (unsigned n = 0; n < 512; ++n) assert(output[n] == 256);
        close_movie();
    }
    /* Each enabled track gets its OWN format/rate cap, including resampling. */
    movie_track *music = one_track(48000, 16, 2);
    movie_audio *m = music->movie;
    assert(open_track(0x2200, 5900, 8, 1, 0x1000));
    movie_track *speech = atomic_load(&m->tracks);
    fill_ring(music, 100); fill_ring(speech, 129);
    assert(m->stream);
    int16_t output[960];
    mix_movie(NULL, m, output, 480);
    for (unsigned i = 0; i < 960; ++i) assert(output[i] == 356);
    close_movie();
    puts("PASS V7a-6 5900 Hz 8-bit mono gate capped at reachable 3072 / 3540 plus format/rate matrix");
}

static void paused_credit(void)
{
    for (unsigned inactive_origin = 0; inactive_origin < 2; ++inactive_origin) {
        movie_track *t = one_track(48000, 16, 2);
        movie_audio *m = t->movie;
        fill_ring(t, 256);
        call(snd_onoff, t->sound, 0);
        int16_t output[960];
        mix_movie(NULL, m, output, 480);
        call(snd_onoff, t->sound, 1);
        for (unsigned i = 0; i < 22; ++i) mix_movie(NULL, m, output, 480);
        assert(atomic_load(&m->waiting_frames) == 10560);
        fill_ring(t, 256);
        mix_movie(NULL, m, output, 480);
        assert(atomic_load(&m->primed));
        if (inactive_origin) MEM32(0x1268) = 0;
        else { MEM32(0x10dc) = 1; call(snd_pause, t->sound, 1); }
        call(snd_ready, t->sound, 0);
        assert(MEM32(0x1268) == (inactive_origin ? 0u : 1000u));
        if (inactive_origin) MEM32(0x1268) = 1000;
        else { MEM32(0x10dc) = 0; call(snd_pause, t->sound, 0); }
        call(snd_ready, t->sound, 0);
        assert(MEM32(0x1268) == 1220); /* retain the unapplied 220 ms */
        call(snd_ready, t->sound, 0);
        assert(MEM32(0x1268) == 1220); /* applied exactly once */
        close_movie();
    }
    /* Backward seek explicitly retires the old timeline's unapplied debt. */
    movie_track *t = one_track(48000, 16, 2);
    movie_audio *m = t->movie;
    MEM32(0x1008) = 300; MEM32(0x100c) = 100;
    MEM32(0x1014) = 30; MEM32(0x1018) = 1;
    fill_ring(t, 256);
    atomic_store(&m->waiting_frames, 10560);
    MEM32(0x10dc) = 1;
    call(snd_ready, t->sound, 0);
    MEM32(0x100c) = 1; MEM32(0x10dc) = 0;
    call(snd_ready, t->sound, 0);
    assert(MEM32(0x1268) == 1000);
    atomic_store(&m->waiting_frames, 21120);
    MEM32(0x10dc) = 1;
    call(snd_ready, t->sound, 0);
    MEM32(0x100c) = 200; MEM32(0x126c) = 199; MEM32(0x10dc) = 0;
    call(snd_ready, t->sound, 0);
    assert(MEM32(0x1268) == 1000); /* forward seek replaces frame origin too */
    close_movie();
    puts("PASS V7a-7 10560-frame / 220 ms debt survives pause/unset origin; seek retires old debt");
}

/* Real SPSC concurrency supplements deterministic interleavings. Only the
 * producer touches guest memory; teardown joins this sink before storage free. */
static _Atomic int sink_done;
static void *concurrent_sink(void *user)
{
    movie_audio *m = user;
    int16_t output[960];
    while (!atomic_load_explicit(&sink_done, memory_order_acquire)) {
        mix_movie(NULL, m, output, 480);
        sched_yield();
    }
    return NULL;
}

static void threaded_spsc(void)
{
    movie_track *t = one_track(48000, 16, 2);
    movie_audio *m = t->movie;
    fill_ring(t, 256);
    pthread_t sink;
    atomic_store(&sink_done, 0);
    assert(!pthread_create(&sink, NULL, concurrent_sink, m));
    for (unsigned i = 0; i < 5000; ++i) {
        if (i % 37 == 0) {
            call(snd_onoff, t->sound, 0);
            call(snd_onoff, t->sound, 1);
        }
        if (i % 19 == 0) {
            call(snd_pause, t->sound, 1);
            call(snd_pause, t->sound, 0);
        }
        if (call(snd_ready, t->sound, 0)) fill(t, 256);
        sched_yield();
    }
    atomic_store_explicit(&sink_done, 1, memory_order_release);
    assert(!pthread_join(sink, NULL));
    assert(atomic_load(&t->played) <= atomic_load(&t->written));
    assert(!MEM32(t->sound + BINK_DROPPED));
    close_movie();
    puts("PASS concurrent SPSC refill/toggle/pause stress and joined teardown");
}

static void v7a_case(unsigned which)
{
    switch (which) {
    case 1: pending_discard_stopped(); break;
    case 2: stale_scan(); break;
    case 3: joining_track(); break;
    case 4: recovery_tail(); break;
    case 5: interrupted_prime(); break;
    case 6: reachable_gate(); break;
    case 7: paused_credit(); break;
    default: assert(0);
    }
}

int main(int argc, char **argv)
{
    if (argc > 1) { v7a_case((unsigned)atoi(argv[1])); return 0; }
    slow_producer(48000, 16, 2);
    slow_producer(44100, 16, 1);
    slow_producer(4000, 8, 1);
    tracks();
    sequence();
    short_clip();
    assert(!setenv("UT3_BINK_AUDIO_STATS", "1", 1));
    uint64_t before = jittered_unmute(1), after = jittered_unmute(0);
    printf("PASS 50 ms producer quanta / 0..120 ms jitter after unmute: before=%llu after=%llu missing; no waiting after onset\n",
        (unsigned long long)before, (unsigned long long)after);
    late_enable();
    concurrent_enable();
    opt_out();
    for (unsigned i = 1; i <= 7; ++i) v7a_case(i);
    threaded_spsc();
    assert(starts == closes);
    puts("PASS Bink buffering regression suite");
}
"""


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", type=Path, help="Run the same probes against a frozen driver")
    parser.add_argument("--case", type=int, choices=range(1, 8))
    parser.add_argument("--sanitize", choices=("address,undefined", "thread"))
    args = parser.parse_args()
    fixture = FIXTURE
    if args.source:
        fixture = fixture.replace('"android/host/bink_audio.c"', '"' + args.source.resolve().as_posix() + '"')
    (OUT / "include/aaudio").mkdir(parents=True, exist_ok=True)
    (OUT / "include/aaudio/AAudio.h").write_text(AAUDIO, encoding="utf-8")
    (OUT / "fixture.c").write_text(fixture, encoding="utf-8")
    if os.name == "nt":
        root = f"/mnt/{ROOT.drive[0].lower()}{ROOT.as_posix()[2:]}"
        prefix = ["wsl", "-e", "env", f"PWD={root}"]
        out = root + "/build/relay-20261202/BA-host"
    else:
        root, out, prefix = str(ROOT), str(OUT), []
    if os.name == "nt" and args.source:
        driver = args.source.resolve()
        fixture = fixture.replace(driver.as_posix(), f"/mnt/{driver.drive[0].lower()}{driver.as_posix()[2:]}")
        (OUT / "fixture.c").write_text(fixture, encoding="utf-8")
    sanitizer = (["-O1", "-g", "-fno-omit-frame-pointer", "-fsanitize=" + args.sanitize]
                 if args.sanitize else ["-O2"])
    subprocess.run(prefix + ["cc", "-std=gnu11", *sanitizer, "-Wall", "-Wextra", "-Werror",
                   "-Wno-unused-function", "-fno-strict-aliasing", "-fwrapv",
                   "-I" + root, "-I" + root + "/android/host", "-I" + out + "/include", out + "/fixture.c",
                   "-lm", "-ldl", "-pthread", "-o", out + "/test_bink_audio_buffering"], check=True)
    subprocess.run(prefix + [out + "/test_bink_audio_buffering"] + ([str(args.case)] if args.case else []), check=True)


if __name__ == "__main__":
    main()
