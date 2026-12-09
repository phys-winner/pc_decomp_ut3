#ifdef UT3_ANDROID_APP
#include "host.h"
#include "native_mode.inc"
#include <aaudio/AAudio.h>
#include <dlfcn.h>
#include <math.h>
#include <stdatomic.h>

/* binkw32!BinkOpenDirectSound and its returned driver's 380-byte BINKSND. */
#define BINK_DS_OPEN 0x1A00B0C0u
enum { BINK_BEST_SIZE = 0x54, BINK_DROPPED = 0x5c, BINK_ON = 0x64,
       BINK_RATE = 0x70, BINK_BITS = 0x74, BINK_CHANNELS = 0x78, BINK_SOUND_BYTES = 0x17c };
enum { TRACK_ON = 1, TRACK_PAUSED = 2, TRACK_CLOSED = 4 };
#define BINK_TRACK_STATES 1
enum { TRACK_FLAGS = 7, IDLE = 0, PRIMING = 8, PLAYING = 16, DRAINING = 24,
       TRACK_MODE = 24, TRACK_GENERATION = 32 };

typedef struct movie_audio movie_audio;
typedef struct movie_track {
    struct movie_track *next;
    movie_audio *movie;
    uint32_t sound, stage, chunk, rate, bits, channels;
    uint64_t ready_at;
    uint32_t phase;
    int have_previous;
    int previous[2], volume, pan;
    int16_t *pcm;
    _Atomic uint64_t written, played, discard;
    _Atomic uint64_t state;
    _Atomic unsigned gain, threshold;
    _Atomic uint64_t anchor_pcm, anchor_clock;
    /* Only the AAudio callback uses these fields. */
    uint64_t mix_at;
    unsigned mix_gain;
    uint32_t mix_begin, mix_count;
} movie_track;

struct movie_audio {
    movie_audio *next;
    uint32_t movie, rate, capacity, threshold, tracks_open, tracks_total;
    _Atomic(movie_track *) tracks;
    _Atomic int disconnected;
    AAudioStream *stream;
    uint64_t pause_epoch, retry_at, retry_delay;
    _Atomic uint64_t played_frames;
    uint64_t missing_frames, first_gap_at;
    uint64_t prime_at, clock_credit, clock_fraction;
    uint64_t startup_credit;
    uint32_t guest_frame, clock_origin_frame;
    int clock_origin_seen;
    int64_t timeline_offset;
    _Atomic uint64_t waiting_frames;
    _Atomic int primed;
    _Atomic uint32_t resume_threshold;
    int stats;
    _Atomic uint64_t last_refill;
    uint64_t refills, refill_gap_max, refill_latency_max, callbacks, callback_at, callback_gap_max;
    uint32_t callback_min, callback_max, fill_min, enables;
    uint64_t episodes, episode_at, episode_ns, episode_max;
    struct { uint64_t mixed, refill_age, duration; uint32_t frames, fill; } gaps[8];
    int32_t burst, buffer_size, xruns;
};

/* Guest callbacks are serialized by the guest machine; AAudio never enters it.
 * tracks: immutable links/storage, release-published, acquire-scanned; freed only
 * after close joins AAudio. written: guest release publishes PCM, callback
 * acquire reads it. played: callback release retires PCM, producer acquire
 * permits reuse; the guest may write it only after stream close/join.
 * discard/anchor_*: guest publishes with release state; callback acquire takes
 * a snapshot and validates the SAME generation before using it. state packs
 * on/pause/close, IDLE/PRIMING/PLAYING/DRAINING, and an enable generation.
 * Callback transitions use CAS: a stale scan cannot acknowledge a new enable.
 * threshold: guest release refreshes duration/format gates, callback acquire.
 * gain is an independent relaxed snapshot. played_frames/waiting_frames and
 * primed publish callback progress to guest service with release/acquire.
 * disconnected is release/acquire across error/callback/guest threads.
 * last_refill is an atomic diagnostic timestamp. Other stats are callback-only
 * or guest-only and are read together only after close/join. All atomics used
 * here are lock-free on the supported arm64 ABI (checked at compile time). */
_Static_assert(ATOMIC_LLONG_LOCK_FREE == 2 && ATOMIC_INT_LOCK_FREE == 2 &&
               ATOMIC_POINTER_LOCK_FREE == 2, "AAudio requires lock-free atomics");
static movie_audio *movies;
static void_fn original_factory;
static uint32_t open_thunk;

static movie_track *track_of(uint32_t sound)
{
    for (movie_audio *m = movies; m; m = m->next)
        for (movie_track *t = atomic_load(&m->tracks); t; t = t->next)
            if (t->sound == sound && !(atomic_load(&t->state) & TRACK_CLOSED)) return t;
    return NULL;
}

static void set_gain(movie_track *t)
{
    float volume = (float)t->volume / 32767.0f;
    float pan = (float)(t->pan - 0x8000) * (5.0f / 32768.0f);
    unsigned left = (unsigned)(32768.0f * volume * (pan > 0 ? powf(10.0f, -pan) : 1.0f));
    unsigned right = (unsigned)(32768.0f * volume * (pan < 0 ? powf(10.0f, pan) : 1.0f));
    atomic_store_explicit(&t->gain, left | right << 16, memory_order_relaxed);
}

static int16_t clip_sample(int32_t sample)
{
    return (int16_t)(sample > INT16_MAX ? INT16_MAX : sample < INT16_MIN ? INT16_MIN : sample);
}

/* The original DS driver has a rounded 600 ms ring and a 50 ms refill
 * quantum (1A00AE5E..1A00AEB1). Keep most of that ring ahead, rather than
 * starting AAudio on the first 40 ms and racing the guest decoder. */
static uint32_t start_frames(const movie_audio *m)
{
    return atomic_load(&m->resume_threshold);
}

/* Guest-thread only. Refresh on every Ready/Unlock, including starvation and
 * frame wrap: a final-frame gate must never survive into the next loop. */
static uint32_t enable_frames(const movie_audio *m)
{
    uint32_t target = m->threshold;
    if (void_vm_readable(m->movie, 0x1c)) {
        uint32_t total = MEM32(m->movie + 8), frame = MEM32(m->movie + 0xc);
        uint32_t fps = MEM32(m->movie + 0x14), div = MEM32(m->movie + 0x18);
        if (total && frame <= total && fps && div) {
            uint64_t ticks = (uint64_t)(total - frame) * div;
            if (ticks <= (UINT64_MAX - fps) / m->rate) {
                uint64_t tail = (ticks * m->rate + (frame ? 0 : fps - 1)) / fps;
                if (tail < target) target = tail ? (uint32_t)tail : 1;
            }
        }
    }
    return target;
}

static unsigned frame_bytes(const movie_track *t) { return t->channels * (t->bits / 8u); }

static uint32_t track_gate(const movie_track *t)
{
    const movie_audio *m = t->movie;
    uint64_t quantum = (uint64_t)(t->chunk / frame_bytes(t)) * m->rate;
    uint64_t rounded = (quantum + t->rate - 1) / t->rate;
    uint64_t level = 0, n = 0;
    /* Match Ready's conservative reservation, including resampler rounding.
     * At most a ring of 50 ms refills; no decoder work is performed here. */
    while (level + rounded <= m->capacity) {
        ++n;
        level = (n * quantum + t->rate - 1) / t->rate;
    }
    uint32_t target = enable_frames(m);
    return level < target ? (uint32_t)level : target;
}

static uint64_t guest_position(const movie_audio *m)
{
    if (void_vm_readable(m->movie, 0x1c)) {
        uint32_t frame = MEM32(m->movie + 0xc), fps = MEM32(m->movie + 0x14);
        uint32_t div = MEM32(m->movie + 0x18);
        uint64_t ticks = (uint64_t)(frame ? frame - 1 : 0) * div;
        if (fps && div && ticks <= UINT64_MAX / m->rate) return ticks * m->rate / fps;
    }
    return 0;
}

static int active_track(uint64_t state)
{
    return ((state & TRACK_FLAGS) == TRACK_ON && (state & TRACK_MODE) != IDLE) ||
           ((state & TRACK_MODE) == DRAINING && !(state & TRACK_PAUSED));
}

static void refresh_gates(movie_audio *m)
{
    uint32_t frame = void_vm_readable(m->movie, 0x1c) ? MEM32(m->movie + 0xc) : 0;
    int new_origin = 0;
    if (void_vm_readable(m->movie, 0x270) && MEM32(m->movie + 0x268)) {
        uint32_t origin = MEM32(m->movie + 0x26c);
        new_origin = m->clock_origin_seen && origin != m->clock_origin_frame;
        m->clock_origin_frame = origin;
        m->clock_origin_seen = 1;
    }
    if (frame < m->guest_frame || new_origin) {
        /* Seek/wrap replaces the timeline: retire only its old clock debt. */
        m->clock_credit = atomic_load_explicit(&m->waiting_frames, memory_order_acquire);
        m->clock_fraction = m->startup_credit = 0;
        m->prime_at = 0;
        m->timeline_offset = (int64_t)atomic_load(&m->played_frames) - (int64_t)guest_position(m);
    }
    m->guest_frame = frame;
    uint32_t gate = 0;
    for (movie_track *t = atomic_load(&m->tracks); t; t = t->next) {
        uint32_t target = track_gate(t);
        atomic_store_explicit(&t->threshold, target, memory_order_release);
        if (active_track(atomic_load(&t->state)) && target > gate) gate = target;
    }
    atomic_store(&m->resume_threshold, gate);
}

/* Return false without consuming fractional/deferred credit while BinkPause
 * owns the origin, or while the origin has not been installed yet. */
static int credit_wait(movie_audio *m, uint64_t ns)
{
    if (!void_vm_writable(m->movie, 0x270) || MEM32(m->movie + 0xdc) ||
        !MEM32(m->movie + 0x268)) return 0;
    ns += m->clock_fraction;
    MEM32(m->movie + 0x268) += (uint32_t)(ns / 1000000u);
    m->clock_fraction = ns % 1000000u;
    return 1;
}

static aaudio_data_callback_result_t mix_movie(AAudioStream *stream, void *user,
                                              void *data, int32_t frames)
{
    (void)stream;
    movie_audio *m = user;
    if (frames <= 0) return AAUDIO_CALLBACK_RESULT_CONTINUE;
    uint64_t now = m->stats ? void_monotonic_ns() : 0;
    if (m->stats) {
        ++m->callbacks;
        if ((uint32_t)frames < m->callback_min) m->callback_min = (uint32_t)frames;
        if ((uint32_t)frames > m->callback_max) m->callback_max = (uint32_t)frames;
        if (m->callback_at && now - m->callback_at > m->callback_gap_max)
            m->callback_gap_max = now - m->callback_at;
        m->callback_at = now;
    }
    /* A disconnected route may still deliver a final callback before Ready
     * services it. Preserve queued PCM for the replacement stream. */
    if (void_audio_pause_state() != m->pause_epoch || atomic_load(&m->disconnected)) {
        memset(data, 0, (size_t)frames * 2 * sizeof(int16_t));
        return AAUDIO_CALLBACK_RESULT_STOP;
    }
    int16_t *out = data;
    movie_track *tracks = atomic_load_explicit(&m->tracks, memory_order_acquire);
    uint32_t count = (uint32_t)frames, mixed = 0, available = m->capacity, missing = 0;
    uint64_t clock = atomic_load_explicit(&m->played_frames, memory_order_relaxed);
    int enabled = 0, running = 0, starved = 0;
    for (movie_track *t = tracks; t; t = t->next) {
        uint64_t state = atomic_load_explicit(&t->state, memory_order_acquire);
        t->mix_count = t->mix_begin = 0;
        uint64_t played = atomic_load_explicit(&t->played, memory_order_relaxed);
        uint64_t discard = atomic_load_explicit(&t->discard, memory_order_acquire);
        if (discard > played) {
            played = discard;
            atomic_store_explicit(&t->played, played, memory_order_release);
        }
        if (!active_track(state)) continue;
        enabled = 1;
        uint64_t written = atomic_load_explicit(&t->written, memory_order_acquire);
        uint64_t anchor = atomic_load_explicit(&t->anchor_pcm, memory_order_relaxed);
        uint64_t position = atomic_load_explicit(&t->anchor_clock, memory_order_relaxed);
        if (played < anchor) continue; /* a new generation is being published */
        position += played - anchor;
        /* Validate BEFORE retiring alignment samples or changing phase. A
         * toggle after this check can finish only the old bounded snapshot;
         * its new PCM cannot be read with the old gate decision. */
        if (atomic_load_explicit(&t->state, memory_order_acquire) != state) continue;
        if (position < clock) {
            uint64_t skip = clock - position;
            if (skip > written - played) skip = written - played;
            played += skip;
            position += skip;
            atomic_store_explicit(&t->played, played, memory_order_release);
        }
        uint64_t level = written - played;
        unsigned mode = state & TRACK_MODE;
        if (mode == PRIMING) {
            if (!level || level < atomic_load_explicit(&t->threshold, memory_order_acquire)) continue;
            uint64_t next = (state & ~(uint64_t)TRACK_MODE) | PLAYING;
            if (!atomic_compare_exchange_strong_explicit(&t->state, &state, next,
                    memory_order_acq_rel, memory_order_acquire)) continue;
            state = next;
            mode = PLAYING;
        }
        if (mode != PLAYING && mode != DRAINING) continue;
        running = 1;
        if (level < available) available = (uint32_t)level;
        uint64_t begin = position > clock ? position - clock : 0;
        t->mix_begin = begin < count ? (uint32_t)begin : count;
        uint32_t room = count - t->mix_begin;
        t->mix_count = level < room ? (uint32_t)level : room;
        t->mix_at = played;
        t->mix_gain = atomic_load_explicit(&t->gain, memory_order_relaxed);
        if (t->mix_count && t->mix_begin + t->mix_count > mixed)
            mixed = t->mix_begin + t->mix_count;
        /* A future joining track follows the advancing movie clock. */
        if (begin && mixed < count) mixed = count;
        if (mode == PLAYING && level < room) {
            if (room - level > missing) missing = room - (uint32_t)level;
            uint64_t next = (state & ~(uint64_t)TRACK_MODE) | PRIMING;
            atomic_compare_exchange_strong_explicit(&t->state, &state, next,
                memory_order_acq_rel, memory_order_acquire);
            starved = 1;
        } else if (mode == DRAINING && level <= room) {
            uint64_t next = (state & ~(uint64_t)TRACK_MODE) | IDLE;
            atomic_compare_exchange_strong_explicit(&t->state, &state, next,
                memory_order_acq_rel, memory_order_acquire);
        }
    }
    atomic_store_explicit(&m->primed, running && !(!mixed && starved), memory_order_release);
    if (running && m->stats && available < m->fill_min) m->fill_min = available;
    if (!running) {
        if (enabled) atomic_fetch_add_explicit(&m->waiting_frames, count, memory_order_release);
        memset(data, 0, (size_t)count * 2 * sizeof(int16_t));
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }
    if (m->stats && m->episode_at) {
        uint64_t duration = now - m->episode_at;
        m->episode_ns += duration;
        if (duration > m->episode_max) m->episode_max = duration;
        if (m->episodes <= sizeof m->gaps / sizeof m->gaps[0])
            m->gaps[m->episodes - 1].duration = duration;
        m->episode_at = 0;
    }
    if (starved) {
        if (m->stats) {
            if (m->episodes < sizeof m->gaps / sizeof m->gaps[0]) {
                uint64_t last = atomic_load(&m->last_refill);
                m->gaps[m->episodes].mixed = clock + count - missing;
                m->gaps[m->episodes].refill_age = last && now >= last ? now - last : 0;
                m->gaps[m->episodes].frames = count;
                m->gaps[m->episodes].fill = available;
            }
            ++m->episodes;
            m->episode_at = now;
        }
        /* Missing counts audible track shortage even if another track keeps
         * playing. Clock credit covers only the movie-wide stalled suffix. */
        if (!m->missing_frames) m->first_gap_at = clock + count - missing;
        m->missing_frames += missing;
        if (mixed < count) {
            atomic_fetch_add(&m->waiting_frames, count - mixed);
            atomic_store_explicit(&m->primed, 0, memory_order_release);
        }
        /* Underruns discard no PCM. BINK_DROPPED would make BinkNextFrame call
         * 1A009A20, toggle every track, and discard the subsequent refill. */
    }
    for (uint32_t base = 0; base < count;) {
        int32_t sum[256 * 2] = {0};
        uint32_t n = count - base < 256 ? count - base : 256;
        for (movie_track *t = tracks; t; t = t->next) {
            uint32_t first = base > t->mix_begin ? base : t->mix_begin;
            uint32_t end = base + n < t->mix_begin + t->mix_count ?
                base + n : t->mix_begin + t->mix_count;
            if (first >= end) continue;
            unsigned at = (unsigned)((t->mix_at + first - t->mix_begin) % m->capacity);
            int left = (int)(t->mix_gain & 0xffffu), right = (int)(t->mix_gain >> 16);
            for (uint32_t i = first; i < end; ++i) {
                sum[2 * (i - base)] += (t->pcm[2 * at] * left) >> 15;
                sum[2 * (i - base) + 1] += (t->pcm[2 * at + 1] * right) >> 15;
                if (++at == m->capacity) at = 0;
            }
        }
        for (uint32_t i = 0; i < 2 * n; ++i) out[2 * base + i] = clip_sample(sum[i]);
        base += n;
    }
    for (movie_track *t = tracks; t; t = t->next)
        if (t->mix_count) atomic_store_explicit(&t->played, t->mix_at + t->mix_count, memory_order_release);
    atomic_fetch_add_explicit(&m->played_frames, mixed, memory_order_release);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

static void stream_error(AAudioStream *stream, void *user, aaudio_result_t error)
{
    (void)stream; (void)error;
    movie_audio *m = user;
    atomic_store(&m->disconnected, 1);
}

static void close_stream(movie_audio *m)
{
    if (m->stream) {
        AAudioStream_requestStop(m->stream);
        if (m->stats) {
            int32_t xruns = AAudioStream_getXRunCount(m->stream);
            if (xruns > 0) m->xruns += xruns;
        }
        AAudioStream_close(m->stream);
        m->stream = NULL;
    }
    for (movie_track *t = atomic_load(&m->tracks); t; t = t->next) {
        uint64_t discard = atomic_load(&t->discard);
        if (atomic_load(&t->played) < discard) atomic_store(&t->played, discard);
    }
}

static void service_stream(movie_audio *m)
{
    refresh_gates(m);
    if (atomic_load_explicit(&m->primed, memory_order_acquire)) {
        uint64_t waiting = atomic_load_explicit(&m->waiting_frames, memory_order_acquire);
        if (credit_wait(m, (waiting - m->clock_credit) * 1000000000ull / m->rate + m->startup_credit)) {
            m->clock_credit = waiting;
            m->startup_credit = 0;
        }
    }
    uint64_t epoch = void_audio_pause_state();
    if (m->stream && m->pause_epoch == epoch && !atomic_load(&m->disconnected)) return;
    close_stream(m);
    if (epoch & 1u) { m->prime_at = 0; return; }
    uint64_t now = void_monotonic_ns();
    int ready = 0, pending = 0;
    for (movie_track *t = atomic_load(&m->tracks); t; t = t->next) {
        uint64_t state = atomic_load(&t->state);
        if (!active_track(state)) continue;
        uint64_t level = atomic_load(&t->written) - atomic_load(&t->played);
        if (level && ((state & TRACK_MODE) != PRIMING || level >= atomic_load(&t->threshold))) ready = 1;
        else pending = 1;
    }
    /* Reopen preserves each track's phase: retained PLAYING PCM can restart
     * immediately, but an interrupted PRIMING reservoir must still be earned. */
    if (!ready || (!atomic_load(&m->played_frames) && pending)) return;
    if (now < m->retry_at) return;
    AAudioStreamBuilder *builder = NULL;
    aaudio_result_t result = AAudio_createStreamBuilder(&builder);
    if (result == AAUDIO_OK) {
        m->pause_epoch = epoch;
        atomic_store(&m->primed, 1);
        atomic_store(&m->disconnected, 0);
        AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
        AAudioStreamBuilder_setChannelCount(builder, 2);
        AAudioStreamBuilder_setSampleRate(builder, (int32_t)m->rate);
        AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
        AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_NONE);
        /* Usage and content type exist from Android 9 (API 28); Android 8 plays the stream without the hints. */
        typedef void (*builder_hint)(AAudioStreamBuilder *, int32_t);
        builder_hint set_usage = (builder_hint)dlsym(RTLD_DEFAULT, "AAudioStreamBuilder_setUsage");
        builder_hint set_content = (builder_hint)dlsym(RTLD_DEFAULT, "AAudioStreamBuilder_setContentType");
        if (set_usage) set_usage(builder, 14 /* AAUDIO_USAGE_GAME */);
        if (set_content) set_content(builder, 3 /* AAUDIO_CONTENT_TYPE_MOVIE */);
        AAudioStreamBuilder_setDataCallback(builder, mix_movie, m);
        AAudioStreamBuilder_setErrorCallback(builder, stream_error, m);
        result = AAudioStreamBuilder_openStream(builder, &m->stream);
        AAudioStreamBuilder_delete(builder);
        if (result == AAUDIO_OK) {
            if (m->stats) {
                m->burst = AAudioStream_getFramesPerBurst(m->stream);
                m->buffer_size = AAudioStream_getBufferSizeInFrames(m->stream);
            }
            if (AAudioStream_getSampleRate(m->stream) != (int32_t)m->rate ||
                AAudioStream_getChannelCount(m->stream) != 2 ||
                AAudioStream_getFormat(m->stream) != AAUDIO_FORMAT_PCM_I16)
                result = AAUDIO_ERROR_INVALID_FORMAT;
            else result = AAudioStream_requestStart(m->stream);
        }
    }
    if (result == AAUDIO_OK) {
        if (m->prime_at) m->startup_credit += now - m->prime_at;
        if (credit_wait(m, m->startup_credit)) m->startup_credit = 0;
        m->prime_at = 0;
        m->retry_at = m->retry_delay = 0;
        void_log("[bink-audio] one AAudio stream for %u track(s), %u Hz", m->tracks_open, m->rate);
        return;
    }
    close_stream(m);
    if (!m->retry_delay) void_log("[bink-audio] AAudio unavailable (%d); retrying", (int)result);
    m->retry_delay = !m->retry_delay ? 20000000ull :
        m->retry_delay < 1000000000ull ? m->retry_delay * 2 : 2000000000ull;
    m->retry_at = now + m->retry_delay;
}

static int can_fill(movie_track *t)
{
    /* A pending discard is not reusable storage until the callback has
     * acknowledged it: an in-flight callback may still read those samples. */
    uint64_t level = atomic_load(&t->written) - atomic_load(&t->played);
    uint64_t count = (uint64_t)(t->chunk / frame_bytes(t)) * t->movie->rate;
    return level + (count + t->rate - 1) / t->rate <= t->movie->capacity;
}

static void snd_ready(void)
{
    movie_track *t = track_of(ARG(0));
    if (t) service_stream(t->movie);
    g_eax = t && (atomic_load(&t->state) & TRACK_FLAGS) == TRACK_ON && can_fill(t);
    if (g_eax && t->movie->stats && !t->ready_at) t->ready_at = void_monotonic_ns();
    g_esp += 8;
}

static void snd_lock(void)
{
    movie_track *t = track_of(ARG(0));
    uint32_t address = ARG(1), length = ARG(2);
    g_eax = t && can_fill(t) && void_vm_writable(address, 4) && void_vm_writable(length, 4);
    if (g_eax) {
        MEM32(address) = t->stage;
        MEM32(length) = t->chunk;
    }
    g_esp += 16;
}

static void queue_pcm(movie_track *t, uint32_t bytes)
{
    movie_audio *m = t->movie;
    if (bytes && !m->stream && !m->prime_at) m->prime_at = void_monotonic_ns();
    uint64_t at = atomic_load_explicit(&t->written, memory_order_relaxed);
    unsigned offset = (unsigned)(at % m->capacity);
    unsigned size = frame_bytes(t);
    const uint8_t *data = GPTR(t->stage);
    for (unsigned i = 0; i < bytes / size; ++i, data += size) {
        int sample[2];
        if (t->bits == 16) {
            int16_t pcm[2];
            memcpy(pcm, data, size);
            sample[0] = pcm[0];
            sample[1] = t->channels == 2 ? pcm[1] : pcm[0];
        } else {
            sample[0] = (data[0] - 128) * 256;
            sample[1] = t->channels == 2 ? (data[1] - 128) * 256 : sample[0];
        }
        if (t->rate == m->rate) {
            t->pcm[2 * offset] = (int16_t)sample[0];
            t->pcm[2 * offset + 1] = (int16_t)sample[1];
            if (++offset == m->capacity) offset = 0;
            ++at;
            continue;
        }
        if (!t->have_previous) {
            memcpy(t->previous, sample, sizeof sample);
            t->have_previous = 1;
        }
        while (t->phase < m->rate) {
            for (unsigned c = 0; c < 2; ++c) {
                int64_t delta = (int64_t)(sample[c] - t->previous[c]) * t->phase;
                t->pcm[2 * offset + c] = (int16_t)(t->previous[c] + delta / m->rate);
            }
            if (++offset == m->capacity) offset = 0;
            ++at;
            t->phase += t->rate;
        }
        t->phase -= m->rate;
        memcpy(t->previous, sample, sizeof sample);
    }
    atomic_store_explicit(&t->written, at, memory_order_release);
    if (bytes && m->stats) {
        uint64_t now = void_monotonic_ns();
        uint64_t last = atomic_exchange(&m->last_refill, now);
        if (last && now - last > m->refill_gap_max) m->refill_gap_max = now - last;
        if (t->ready_at && now - t->ready_at > m->refill_latency_max)
            m->refill_latency_max = now - t->ready_at;
        t->ready_at = 0;
        ++m->refills;
    }
}

static void snd_unlock(void)
{
    movie_track *t = track_of(ARG(0));
    uint32_t bytes = ARG(1);
    g_eax = t && bytes <= t->chunk && (!bytes || can_fill(t));
    if (g_eax) {
        uint64_t state = atomic_load(&t->state);
        if (bytes && ((state & TRACK_MODE) == IDLE || (state & TRACK_MODE) == DRAINING))
            atomic_store_explicit(&t->state, ((state + TRACK_GENERATION) & ~(uint64_t)TRACK_MODE) |
                PRIMING, memory_order_release);
        queue_pcm(t, bytes);
        if (!bytes) {
            uint64_t state = atomic_load(&t->state);
            atomic_store_explicit(&t->state, (state & ~(uint64_t)TRACK_MODE) | DRAINING, memory_order_release);
        }
        service_stream(t->movie);
    }
    g_esp += 12;
}

static void snd_volume(void)
{
    movie_track *t = track_of(ARG(0));
    int value = (int32_t)ARG(1);
    if (t) {
        t->volume = value < 0 ? 0 : value > 0x7fff ? 0x7fff : value;
        set_gain(t);
    }
    g_eax = t != NULL;
    g_esp += 12;
}

static void snd_pan(void)
{
    movie_track *t = track_of(ARG(0));
    int value = (int32_t)ARG(1);
    if (t) {
        t->pan = value < 0 ? 0 : value > 0x10000 ? 0x10000 : value;
        set_gain(t);
    }
    g_eax = t != NULL;
    g_esp += 12;
}

static void snd_pause(void)
{
    movie_track *t = track_of(ARG(0));
    int paused = ARG(1) != 0;
    if (t) {
        if (paused) atomic_fetch_or_explicit(&t->state, TRACK_PAUSED, memory_order_release);
        else atomic_fetch_and_explicit(&t->state, ~(uint64_t)TRACK_PAUSED, memory_order_release);
    }
    g_eax = t && paused;
    g_esp += 12;
}

static void snd_onoff(void)
{
    movie_track *t = track_of(ARG(0));
    int on = ARG(1) != 0;
    if (t) {
        uint64_t state = atomic_load(&t->state);
        if (on != !!(state & TRACK_ON)) {
            uint64_t generation = (state & ~(uint64_t)(TRACK_FLAGS | TRACK_MODE)) + TRACK_GENERATION;
            /* Invalidate the old snapshot before changing its anchors. IDLE
             * is also the publication phase; only the final PRIMING store
             * makes the fresh generation eligible for callback approval. */
            atomic_store_explicit(&t->state, generation | (state & TRACK_PAUSED), memory_order_release);
            atomic_store(&t->discard, atomic_load(&t->written));
            if (!t->movie->stream) atomic_store(&t->played, atomic_load(&t->written));
            t->phase = 0;
            t->have_previous = 0;
            t->ready_at = 0;
            if (on) {
                movie_audio *m = t->movie;
                refresh_gates(m);
                uint64_t clock = atomic_load(&m->played_frames);
                int live = 0;
                for (movie_track *other = atomic_load(&m->tracks); other; other = other->next) {
                    uint64_t other_state = atomic_load(&other->state);
                    if (other != t && active_track(other_state) && (other_state & TRACK_MODE) == PLAYING) live = 1;
                }
                uint64_t position = guest_position(m);
                if (!live) m->timeline_offset = (int64_t)clock - (int64_t)position;
                int64_t aligned = (int64_t)position + m->timeline_offset;
                if (!void_vm_readable(m->movie, 0x1c) || !MEM32(m->movie + 0x14) || !MEM32(m->movie + 0x18))
                    aligned = (int64_t)clock;
                atomic_store(&t->anchor_pcm, atomic_load(&t->written));
                atomic_store(&t->anchor_clock, aligned > 0 ? (uint64_t)aligned : 0);
                atomic_store_explicit(&t->threshold, track_gate(t), memory_order_release);
                ++m->enables;
            }
            atomic_store_explicit(&t->state, generation | (state & TRACK_PAUSED) |
                (on ? TRACK_ON | PRIMING : IDLE), memory_order_release);
            refresh_gates(t->movie);
        }
        MEM32(t->sound + BINK_ON) = on;
    }
    g_eax = t && on;
    g_esp += 12;
}

static void snd_close(void)
{
    movie_track *t = track_of(ARG(0));
    if (t) {
        movie_audio *m = t->movie;
        uint64_t state = atomic_load(&t->state);
        atomic_store_explicit(&t->state, ((state + TRACK_GENERATION) & ~(uint64_t)(TRACK_FLAGS | TRACK_MODE)) |
            TRACK_CLOSED | DRAINING, memory_order_release);
        void_gfree(t->stage);
        if (!--m->tracks_open) {
            close_stream(m);
            void_log("[bink-audio] closed %u track(s), %llu mixed frames, %llu missing",
                     m->tracks_total, (unsigned long long)m->played_frames, (unsigned long long)m->missing_frames);
            if (m->missing_frames)
                void_log("[bink-audio] first PCM gap after %llu mixed frames", (unsigned long long)m->first_gap_at);
            void_log("[bink-audio] rebuffered %llu callback frames",
                     (unsigned long long)atomic_load(&m->waiting_frames));
            if (m->stats) {
                if (m->episode_at) {
                    uint64_t duration = void_monotonic_ns() - m->episode_at;
                    m->episode_ns += duration;
                    if (duration > m->episode_max) m->episode_max = duration;
                    if (m->episodes <= sizeof m->gaps / sizeof m->gaps[0])
                        m->gaps[m->episodes - 1].duration = duration;
                }
                char gaps[1024] = "";
                size_t used = 0;
                for (unsigned i = 0; i < m->episodes && i < sizeof m->gaps / sizeof m->gaps[0]; ++i) {
                    int n = snprintf(gaps + used, sizeof gaps - used, "%s%llu/%u/%u/%llu/%llu",
                        i ? ";" : "", (unsigned long long)m->gaps[i].mixed,
                        m->gaps[i].frames, m->gaps[i].fill,
                        (unsigned long long)(m->gaps[i].refill_age / 1000),
                        (unsigned long long)(m->gaps[i].duration / 1000));
                    if (n < 0 || (size_t)n >= sizeof gaps - used) break;
                    used += (size_t)n;
                }
                void_log("[bink-audio] stats movie=%08x rate=%u lead=%u resume-lead=%u enables=%u callbacks=%llu frames=%u..%u fill-min=%u callback-gap-max-us=%llu burst=%d buffer=%d xruns=%d refills=%llu refill-gap-max-us=%llu ready-to-fill-max-us=%llu starvation=%llu total-us=%llu max-us=%llu gaps(mixed/cb/fill/refill-age-us/duration-us)=[%s]",
                    m->movie, m->rate, m->threshold, start_frames(m), m->enables,
                    (unsigned long long)m->callbacks, m->callbacks ? m->callback_min : 0,
                    m->callback_max, m->fill_min, (unsigned long long)(m->callback_gap_max / 1000),
                    m->burst, m->buffer_size, m->xruns, (unsigned long long)m->refills,
                    (unsigned long long)(m->refill_gap_max / 1000),
                    (unsigned long long)(m->refill_latency_max / 1000), (unsigned long long)m->episodes,
                    (unsigned long long)(m->episode_ns / 1000), (unsigned long long)(m->episode_max / 1000), gaps);
            }
            movie_audio **link = &movies;
            while (*link != m) link = &(*link)->next;
            *link = m->next;
            t = atomic_load(&m->tracks);
            while (t) {
                movie_track *next = t->next;
                free(t->pcm);
                free(t);
                t = next;
            }
            free(m);
        }
    }
    g_eax = 0;
    g_esp += 8;
}

/* The PC game binds Volume and Pan and does not import the Xbox mix-bin exports. */
static void snd_mixbins(void) { g_eax = 0; g_esp += 16; }
static void snd_mixbinvols(void) { g_eax = 0; g_esp += 20; }

static int open_track(uint32_t sound, uint32_t rate, uint32_t bits, uint32_t channels, uint32_t owner)
{
    if (!sound || !owner || !void_vm_writable(sound, BINK_SOUND_BYTES) || track_of(sound) ||
        rate < 4000 || rate > 192000 || (bits != 8 && bits != 16) || (channels != 1 && channels != 2)) return 0;
    movie_audio *m = movies;
    while (m && m->movie != owner) m = m->next;
    if (m && m->tracks_total == 256) return 0;
    int first_track = !m;
    if (first_track) {
        m = calloc(1, sizeof *m);
        if (!m) return 0;
        m->movie = owner;
        m->rate = rate;
        m->capacity = rate * 6u / 10u;
        m->threshold = m->capacity * 9u / 10u;
        m->timeline_offset = -(int64_t)guest_position(m);
        atomic_init(&m->tracks, NULL);
        atomic_init(&m->disconnected, 0);
        atomic_init(&m->waiting_frames, 0);
        atomic_init(&m->primed, 0);
        atomic_init(&m->played_frames, 0);
        atomic_init(&m->resume_threshold, m->threshold);
        atomic_init(&m->last_refill, 0);
        const char *stats = getenv("UT3_BINK_AUDIO_STATS");
        m->stats = stats && !strcmp(stats, "1");
        /* Diagnostic-only opt-in, sampled once per clip. The file is usable
         * by device QA without changing the launcher's environment. */
        char path[1100];
        snprintf(path, sizeof path, "%s/bink-audio-stats", void_data_dir());
        FILE *mode = fopen(path, "rb");
        if (mode) { m->stats |= fgetc(mode) == '1'; fclose(mode); }
        m->callback_min = UINT32_MAX;
        m->fill_min = m->capacity;
    }
    movie_track *t = calloc(1, sizeof *t);
    if (t) {
        t->chunk = (rate * channels * (bits / 8u) / 20u + 255u) & ~255u;
        t->stage = void_galloc(t->chunk);
        t->pcm = malloc(m->capacity * 2u * sizeof *t->pcm);
    }
    if (!t || !t->stage || !t->pcm) {
        if (t) {
            if (t->stage) void_gfree(t->stage);
            free(t->pcm);
            free(t);
        }
        if (first_track) free(m);
        return 0;
    }
    t->sound = sound;
    t->movie = m;
    t->rate = rate;
    t->bits = bits;
    t->channels = channels;
    t->volume = 0x7fff;
    t->pan = 0x8000;
    atomic_init(&t->written, 0);
    atomic_init(&t->played, 0);
    atomic_init(&t->discard, 0);
    atomic_init(&t->state, TRACK_ON | PRIMING);
    atomic_init(&t->threshold, track_gate(t));
    atomic_init(&t->anchor_pcm, 0);
    atomic_init(&t->anchor_clock, atomic_load(&m->played_frames));
    atomic_init(&t->gain, 0x80008000u);
    t->next = atomic_load_explicit(&m->tracks, memory_order_relaxed);
    atomic_store_explicit(&m->tracks, t, memory_order_release);
    ++m->tracks_open;
    ++m->tracks_total;
    refresh_gates(m);
    if (first_track) {
        m->next = movies;
        movies = m;
    }

    static uint32_t thunks[10];
    if (!thunks[0]) {
        thunks[0] = void_thunk(snd_ready, "Bink.Ready");
        thunks[1] = void_thunk(snd_lock, "Bink.Lock");
        thunks[2] = void_thunk(snd_unlock, "Bink.Unlock");
        thunks[3] = void_thunk(snd_volume, "Bink.Volume");
        thunks[4] = void_thunk(snd_pan, "Bink.Pan");
        thunks[5] = void_thunk(snd_pause, "Bink.Pause");
        thunks[6] = void_thunk(snd_onoff, "Bink.SetOnOff");
        thunks[7] = void_thunk(snd_close, "Bink.Close");
        thunks[8] = void_thunk(snd_mixbins, "Bink.MixBins");
        thunks[9] = void_thunk(snd_mixbinvols, "Bink.MixBinVols");
    }
    memset(GPTR(sound), 0, BINK_SOUND_BYTES);
    memcpy(GPTR(sound), thunks, sizeof thunks);
    MEM32(sound + BINK_BEST_SIZE) = bits == 8 ? t->chunk * 2u : t->chunk;
    MEM32(sound + BINK_ON) = 1;
    MEM32(sound + BINK_RATE) = rate;
    MEM32(sound + BINK_BITS) = bits;
    MEM32(sound + BINK_CHANNELS) = channels;
    return 1;
}

static void snd_open(void)
{
    g_eax = open_track(ARG(0), ARG(1), ARG(2), ARG(3), ARG(5));
    g_esp += 28;
}

static void open_factory(void)
{
    if (ARG(0)) { original_factory(); return; }
    if (!open_thunk) open_thunk = void_thunk(snd_open, "Bink.OpenAAudio");
    g_eax = open_thunk;
    g_esp += 8;
}

void ut3_bink_audio_init(void)
{
    char path[1100];
    snprintf(path, sizeof path, "%s/bink-audio-native", void_data_dir());
    FILE *mode = fopen(path, "rb");
    /* Supported default; retain the existing explicit opt-out and exact mode. */
    int selected = !mode || fgetc(mode) != '0';
    if (mode) fclose(mode);
    if (!void_native_mode(selected)) return;
    static const uint8_t preimage[] = {0xa1, 0x54, 0x95, 0x02, 0x1a, 0x83, 0xf8, 0xff, 0x75, 0x26};
    original_factory = void_dispatch_find(BINK_DS_OPEN);
    if (!original_factory || !void_vm_readable(BINK_DS_OPEN, sizeof preimage) ||
        memcmp(GPTR(BINK_DS_OPEN), preimage, sizeof preimage)) {
        void_log("[bink-audio] original driver entry did not match");
        return;
    }
    void_dispatch_add(BINK_DS_OPEN, open_factory);
    void_log("[bink-audio] native driver enabled");
}
#endif
