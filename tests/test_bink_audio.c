#define UT3_ANDROID_APP
#include "../android/host/bink_audio.c"
#include <assert.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

uint32_t g_eax, g_esp;
static _Atomic uint64_t epoch;
static uint32_t next_guest = 0x4000, live_allocations;
static void_fn thunks[16];
static unsigned thunk_count;

uint64_t void_audio_pause_state(void) { return atomic_load(&epoch); }
uint64_t void_monotonic_ns(void)
{
    struct timespec time;
    assert(!clock_gettime(CLOCK_MONOTONIC, &time));
    return (uint64_t)time.tv_sec * 1000000000ull + (uint64_t)time.tv_nsec;
}

int void_vm_writable(uint32_t va, uint32_t bytes) { return va >= 0x1000 && (uint64_t)va + bytes <= 0x40000; }
uint32_t void_galloc(uint32_t bytes)
{
    uint32_t va = next_guest;
    assert(void_vm_writable(va, bytes));
    next_guest += (bytes + 15u) & ~15u;
    ++live_allocations;
    return va;
}
void void_gfree(uint32_t va)
{
    assert(va && live_allocations);
    --live_allocations;
}

uint32_t void_thunk(void_fn fn, const char *name)
{
    assert(fn && name && thunk_count + 1 < sizeof thunks / sizeof thunks[0]);
    thunks[++thunk_count] = fn;
    return thunk_count;
}

void void_log(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);
    putchar('\n');
}

static uint32_t call(void_fn fn, unsigned args, const uint32_t *values)
{
    uint32_t stack = 0x1100;
    for (unsigned i = 0; i < args; ++i) MEM32(stack + 4 + 4 * i) = values[i];
    g_esp = stack;
    fn();
    assert(g_esp == stack + 4 + 4 * args);
    return g_eax;
}

static void fill(uint32_t snd, int16_t sample)
{
    const uint32_t lock_args[] = {snd, 0x1300, 0x1304};
    assert(call(thunks[MEM32(snd + 4)], 3, lock_args));
    uint32_t pointer = MEM32(0x1300), size = MEM32(0x1304);
    for (uint32_t i = 0; i < size; i += 2) MEM16(pointer + i) = (uint16_t)sample;
    assert(!call(thunks[MEM32(snd + 8)], 2, (uint32_t[]){snd, size + 1}));
    assert(call(thunks[MEM32(snd + 8)], 2, (uint32_t[]){snd, size}));
}

int main(int argc, char **argv)
{
    (void)argv;
    void *mem = mmap(GPTR(0), 0x40000, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    assert(mem == GPTR(0));
    uint32_t factory = call(open_factory, 1, (uint32_t[]){0});
    assert(factory == 1);
    uint32_t sounds[] = {0x2000, 0x2200, 0x2400, 0x2600, 0x2800, 0x2a00};
    assert(!call(thunks[factory], 6, (uint32_t[]){0x3ff00, 44100, 16, 1, 0, 0x1800}));
    for (unsigned i = 0; i < 6; ++i) {
        uint32_t sound = sounds[i];
        assert(call(thunks[factory], 6, (uint32_t[]){sound, i == 5 ? 22050 : 44100, 16, 1, 0, 0x1800}));
        assert(MEM32(sound + BINK_CHANNELS) == 1 && MEM32(sound + BINK_ON) == 1);
        fill(sound, 100);
    }
    assert(movies && !movies->next && movies->tracks_open == 6 && live_allocations == 6);
    int16_t output[512 * 2];
    movie_audio *movie = movies;
    assert(mix_movie(NULL, movie, output, 512) == AAUDIO_CALLBACK_RESULT_CONTINUE);
    for (unsigned i = 0; i < 512 * 2; ++i) assert(output[i] == 600);
    assert(movie->played_frames == 512 && !movie->missing_frames);
    assert(call(thunks[MEM32(sounds[0] + 16)], 2, (uint32_t[]){sounds[0], 65536}));
    assert(mix_movie(NULL, movie, output, 512) == AAUDIO_CALLBACK_RESULT_CONTINUE);
    for (unsigned i = 0; i < 512; ++i) assert(output[2 * i] == 500 && output[2 * i + 1] == 600);
    assert(!call(thunks[MEM32(sounds[0] + 24)], 2, (uint32_t[]){sounds[0], 0}));
    assert(!MEM32(sounds[0] + BINK_ON));
    assert(mix_movie(NULL, movie, output, 512) == AAUDIO_CALLBACK_RESULT_CONTINUE);
    for (unsigned i = 0; i < 512 * 2; ++i) assert(output[i] == 500);
    atomic_store(&epoch, 3);
    assert(mix_movie(NULL, movie, output, 512) == AAUDIO_CALLBACK_RESULT_STOP);
    assert(movie->played_frames == 1536);
    atomic_store(&epoch, 4);
    assert(call(thunks[MEM32(sounds[0] + 24)], 2, (uint32_t[]){sounds[0], 1}));
    if (argc > 1) {
        for (unsigned i = 0; i < 6; ++i)
            for (unsigned n = 0; n < 8; ++n) fill(sounds[i], 100);
        service_stream(movie);
        assert(movie->stream);
        const struct timespec time = {0, 120000000};
        nanosleep(&time, NULL);
        movie_track *reference = atomic_load(&movie->tracks);
        uint64_t before = atomic_load(&reference->played);
        assert(before > 1536);
        stream_error(movie->stream, movie, AAUDIO_ERROR_DISCONNECTED);
        service_stream(movie);
        assert(movie->stream && !atomic_load(&movie->disconnected));
        nanosleep(&time, NULL);
        assert(atomic_load(&reference->played) > before);
        close_stream(movie);
        assert(movie->played_frames > 1536);
        assert(!movie->missing_frames);
    }
    for (unsigned i = 0; i < 6; ++i)
        assert(!call(thunks[MEM32(sounds[i] + 28)], 1, &sounds[i]));
    assert(!movies && !live_allocations);
    assert(!munmap(mem, 0x40000));
    puts("PASS Bink stdcall, six tracks, resampling, pan, pause, on/off, recovery and teardown");
}
