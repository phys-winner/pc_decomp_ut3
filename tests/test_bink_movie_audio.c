/* Play the original decoder's campaign audio through the native driver.
 * The film stays in the user's mounted game data and is never repackaged.
 * Android/AAudio integration test, not host-runnable. Build/link recipe:
 * tools/build_host_test.py tests/test_bink_movie_audio.c --objects build/android/obj
 *   --output build/relay-20261202/A1-obj/test_bink_movie_audio
 * Arguments: mounted-game userdata speech-track-1 speech-track-2 (tracks 5..9).
 * For compile-only verification use that script's NDK C flags with -c. */
#include <assert.h>
#include <dirent.h>
#include <time.h>
#include <unistd.h>
#include <jni.h>
#include "../android/host/bink_audio.c"

int ut3_game_main(const char *game, const char *data, int selftest);
JNIEXPORT void JNICALL Java_org_ut3_port_GameActivity_nativePause(JNIEnv *, jclass, jboolean);

static int native_driver_enabled(void)
{
    return void_dispatch_find(BINK_DS_OPEN) == open_factory;
}

static void pause_guest(unsigned ms)
{
    void_blocking_begin();
    usleep(ms * 1000u);
    void_blocking_end();
}

static void play_campaign(uint32_t path, unsigned speech)
{
    uint32_t selections = void_galloc(24);
    assert(selections);
    for (unsigned i = 0; i < 5; ++i) MEM32(selections + 4 * i) = i;
    MEM32(selections + 20) = speech;
    uint32_t tracks[] = {6, selections};
    void_call_guest(0x1A006310, 2, tracks, 1);                 /* BinkSetSoundTrack */
    uint32_t open[] = {path, 0x4000};                          /* BINKSNDTRACK */
    uint32_t h = void_call_guest(0x1A006680, 2, open, 1);      /* BinkOpen */
    assert(h);
    movie_track *track = NULL;
    if (native_driver_enabled()) {
        assert(movies && movies->movie == h && movies->tracks_total == 6 && movies->rate == 44100);
        track = atomic_load(&movies->tracks);
    }
    uint64_t start = void_monotonic_ns();
    for (unsigned i = 0; i < 150; ++i) {
        while (void_call_guest(0x1A008840, 1, &h, 1)) {        /* BinkWait */
            assert(void_monotonic_ns() - start < UINT64_C(15000000000));
            pause_guest(1);
        }
        void_call_guest(0x1A007B60, 1, &h, 1);                 /* BinkDoFrame */
        if (track && (i == 40 || i == 100)) {
            movie_audio *movie = track->movie;
            assert(movie->stream);
            if (i == 40) {
                /* Simulate the AAudio route-loss notification, then recover. */
                stream_error(movie->stream, movie, AAUDIO_ERROR_DISCONNECTED);
            } else {
                Java_org_ut3_port_GameActivity_nativePause(NULL, NULL, JNI_TRUE);
            }
            pause_guest(25); /* allow an in-flight callback to finish */
            uint64_t at = atomic_load(&track->played);
            int16_t output[64 * 2];
            memset(output, 0x7f, sizeof output);
            assert(mix_movie(NULL, movie, output, 64) == AAUDIO_CALLBACK_RESULT_STOP);
            for (unsigned n = 0; n < 128; ++n) assert(output[n] == 0);
            pause_guest(25);
            assert(atomic_load(&track->played) == at);
            if (i == 100) {
                service_stream(movie);
                assert(!movie->stream);
                Java_org_ut3_port_GameActivity_nativePause(NULL, NULL, JNI_FALSE);
            }
            service_stream(movie);
            assert(movie->stream && !atomic_load(&movie->disconnected));
        }
        if (i == 75) {
            uint32_t pause[] = {h, 1};
            void_call_guest(0x1A0089D0, 2, pause, 1);          /* BinkPause */
            pause_guest(25);
            uint64_t at = track ? atomic_load(&track->played) : 0;
            pause_guest(90);
            if (track) assert(atomic_load(&track->played) == at);
            pause[1] = 0;
            void_call_guest(0x1A0089D0, 2, pause, 1);
        }
        void_call_guest(0x1A008190, 1, &h, 1);                 /* BinkNextFrame */
    }
    if (track) {
        uint64_t frames = atomic_load(&track->played);
        assert(movies->stream && frames > 4u * 44100);
        /* Stop/join before reading callback-owned diagnostics. Do not hide
         * rebuffering behind a zero missing counter. The separate host test
         * forces starvation; this fixture requires continuous real decoding. */
        close_stream(movies);
        assert(!movies->missing_frames && !atomic_load(&movies->waiting_frames));
        printf("Campaign track %u: 6 tracks at 44100 Hz, %llu played frames, 0 missing/rebuffered; pause stopped consumption\n",
            speech, (unsigned long long)frames);
    }
    void_call_guest(0x1A0085E0, 1, &h, 1);                     /* BinkClose on skip */
    assert(!movies);
    void_gfree(selections);
}

static uint64_t process_cpu(void)
{
    struct timespec t;
    assert(!clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t));
    return (uint64_t)t.tv_sec * UINT64_C(1000000000) + t.tv_nsec;
}

static uint64_t schedule_slices(void)
{
    DIR *threads = opendir("/proc/self/task");
    assert(threads);
    uint64_t total = 0;
    for (struct dirent *d; (d = readdir(threads));) {
        if (d->d_name[0] == '.') continue;
        char path[300];
        snprintf(path, sizeof path, "/proc/self/task/%s/schedstat", d->d_name);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        unsigned long long running, waiting, slices;
        if (fscanf(f, "%llu %llu %llu", &running, &waiting, &slices) == 3) total += slices;
        fclose(f);
    }
    closedir(threads);
    return total;
}

int main(int argc, char **argv)
{
    assert(argc == 5);
    assert(!ut3_game_main(argv[1], argv[2], 1));
    unsigned first = (unsigned)atoi(argv[3]), second = (unsigned)atoi(argv[4]);
    assert(first >= 5 && first <= 9 && second >= 5 && second <= 9 && first != second);
    void_machine_enter();
    uint32_t params[] = {BINK_DS_OPEN, 0};
    assert(void_call_guest(0x1A005E10, 2, params, 1));          /* BinkSetSoundSystem */
    uint32_t path = void_gstrdup("C:\\Games\\UT3\\UTGame\\Movies\\UTCin-Intro.bik");
    uint64_t active = process_cpu();
    play_campaign(path, first);
    play_campaign(path, second);
    active = process_cpu() - active;
    pause_guest(250);
    uint64_t slices = schedule_slices(), idle = process_cpu();
    pause_guest(2000);
    idle = process_cpu() - idle;
    uint64_t end_slices = schedule_slices();
    printf("%s active_cpu_ms=%.3f after_2s_cpu_ms=%.3f after_2s_schedule_slices=%lld\n",
        native_driver_enabled() ? "AAudio" : "DirectSound", active / 1e6, idle / 1e6, (long long)end_slices - (long long)slices);
    void_gfree(path);
    void_machine_leave();
    puts("PASS original campaign decoder, two speech tracks, six-channel mix, pause, route recovery, background and skip");
    return 0;
}
