/* Give the original and native guest entry points the same untouched Ogg
 * stream from a local UT3 package, including explicit seeks and EOF reads. */
#include <assert.h>
#include <time.h>
#include "../android/host/vorbis_native.c"

int ut3_game_main(const char *game, const char *data, int selftest);

static void try_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    assert(f && !fseek(f, 0, SEEK_END));
    long bytes = ftell(f);
    assert(bytes > 0 && bytes < (16 << 20) && !fseek(f, 0, SEEK_SET));
    uint32_t payload = void_galloc((uint32_t)bytes);
    uint32_t src = void_galloc(INPUT_POS + 4);
    uint32_t pcm = void_galloc(4100);
    assert(payload && src && pcm && fread(GPTR(payload), 1, (size_t)bytes, f) == (size_t)bytes && !fclose(f));
    memset(GPTR(src), 0, INPUT_POS + 4);
    MEM32(src + INPUT_DATA) = payload;
    MEM32(src + INPUT_SIZE) = (uint32_t)bytes;
    uint32_t vf = src + 8;
    uint32_t open[] = {src, vf, 0, 0, READ_CB, SEEK_CB, CLOSE_CB, TELL_CB, VF_BYTES - 4};
    assert((int32_t)void_call_guest(0x19001FE0, 9, open, 0) == -139);
    open[8] = VF_BYTES;
    uint64_t compared_before = evidence.reads, bad_before = evidence.mismatches;
    struct timespec start, end;
    assert(!clock_gettime(CLOCK_THREAD_CPUTIME_ID, &start));
    assert(void_call_guest(0x19001FE0, 9, open, 0) == 0);
    assert(!!*find_stream(vf) == !!mode);
    uint32_t basic[] = {vf, UINT32_MAX};
    uint32_t vi = void_call_guest(0x19003440, 2, basic, 0);
    uint32_t channels = MEM32(vi + 4), rate = MEM32(vi + 8);
    uint32_t frames = void_call_guest(0x19002470, 2, basic, 0);
    assert(frames > 0 && (channels == 1 || channels == 2) && rate >= 8000);
    void_call_guest(0x190024F0, 2, basic, 0);
    uint32_t read[] = {vf, pcm, 4096, 1, pcm + 4096};
    uint64_t total = 0;
    for (;;) {
        int32_t n = (int32_t)void_call_guest(0x19003700, 5, read, 0);
        if (!n) break;
        assert(n > 0 && total + n <= (uint64_t)frames * channels * 2);
        total += (uint32_t)n;
    }
    assert(total == (uint64_t)frames * channels * 2);
    assert(!void_call_guest(0x19003700, 5, read, 0));
    uint32_t seek[] = {vf, frames / 2, 0};
    assert(!void_call_guest(0x19002870, 3, seek, 0));
    assert((int32_t)void_call_guest(0x19003700, 5, read, 0) > 0);
    seek[1] = 0;
    assert(!void_call_guest(0x19002870, 3, seek, 0));
    assert((int32_t)void_call_guest(0x19003700, 5, read, 0) > 0);
    assert(!void_call_guest(0x19001EE0, 1, &vf, 0));
    assert(!clock_gettime(CLOCK_THREAD_CPUTIME_ID, &end));
    double cpu_ms = (end.tv_sec - start.tv_sec) * 1000.0 + (end.tv_nsec - start.tv_nsec) / 1.0e6;
    printf("%u channel(s), %u Hz, %u frames, %llu reads, contract mismatches %llu, max delta %u LSB, %.3f ms thread CPU\n",
           channels, rate, frames, (unsigned long long)(evidence.reads - compared_before),
           (unsigned long long)(evidence.mismatches - bad_before), evidence.max_sample_delta, cpu_ms);
    assert(!mode || (evidence.reads > compared_before && evidence.mismatches == bad_before && evidence.max_sample_delta <= 1));
    void_gfree(payload);
    void_gfree(src);
    void_gfree(pcm);
}

int main(int argc, char **argv)
{
    assert(argc >= 4);
    assert(!ut3_game_main(argv[1], argv[2], 1));
    printf("Vorbis mode %d\n", mode);
    void_machine_enter();
    for (int i = 3; i < argc; ++i) try_file(argv[i]);
    void_machine_leave();
    puts("PASS UT3 Vorbis guest ABI, PCM lengths, seek and EOF");
    return 0;
}
