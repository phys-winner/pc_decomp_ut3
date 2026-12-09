/* UT3's seven vorbisfile imports. Restrict the native decoder to the game's
 * resident-memory callbacks; every other datasource stays with its lifted DLL. */
#include "host.h"
#include "native_mode.inc"
#include <limits.h>
#include <math.h>
#include <vorbis/vorbisfile.h>

enum {
    VF_BYTES = 0x2D8, VF_INFO = 0x48, VF_PCM = 0x50, VF_READY = 0x58, VF_LINK = 0x60,
    INPUT_DATA = 0x2E0, INPUT_SIZE = 0x2E4, INPUT_POS = 0x2E8,
    READ_CB = 0x00C058E0, SEEK_CB = 0x00C057C0, CLOSE_CB = 0x00C05830, TELL_CB = 0x00C05850,
};
enum { CLEAR, OPEN, PCM_TOTAL, TIME_TOTAL, SEEK, INFO, READ, API_COUNT };
static void_fn lifted[API_COUNT];
static int mode;

typedef struct native_vorbis {
    struct native_vorbis *next;
    OggVorbis_File file;
    uint32_t guest, datasource, info;
    const uint8_t *data;
    uint32_t size, pos;
} native_vorbis;

/* Access runs under the guest machine lock. In compare mode each decoder has
 * its own cursor over the same immutable bulk data. */
static native_vorbis *streams;
static struct {
    uint64_t opens, clears, fallback, reads, bytes, seeks, eofs, mismatches, samples_unequal;
    unsigned max_sample_delta;
} evidence;

static native_vorbis **find_stream(uint32_t guest)
{
    native_vorbis **at = &streams;
    while (*at && (*at)->guest != guest) at = &(*at)->next;
    return at;
}

static size_t read_mem(void *out, size_t size, size_t count, void *opaque)
{
    native_vorbis *s = opaque;
    if (!size) return 0;
    size_t available = (s->size - s->pos) / size;
    if (count > available) count = available;
    size_t bytes = size * count;
    memcpy(out, s->data + s->pos, bytes);
    s->pos += (uint32_t)bytes;
    return count;
}

static int seek_mem(void *opaque, ogg_int64_t offset, int origin)
{
    native_vorbis *s = opaque;
    int64_t base = origin == SEEK_SET ? 0 : origin == SEEK_CUR ? s->pos : s->size;
    if (offset < -base || offset > (int64_t)s->size - base) return -1;
    s->pos = (uint32_t)(base + offset);
    return 0;
}

static long tell_mem(void *opaque) { return ((native_vorbis *)opaque)->pos; }
static const ov_callbacks memory_callbacks = { read_mem, seek_mem, NULL, tell_mem };

static void result_i64(int64_t value)
{
    g_eax = (uint32_t)value;
    g_edx = (uint32_t)((uint64_t)value >> 32);
    g_esp += 4;
}

static void result_int(int value) { g_eax = (uint32_t)value; g_esp += 4; }

static void sync_vf(native_vorbis *s)
{
    uint64_t pcm = (uint64_t)ov_pcm_tell(&s->file);
    MEM32(s->guest + VF_PCM) = (uint32_t)pcm;
    MEM32(s->guest + VF_PCM + 4) = (uint32_t)(pcm >> 32);
    MEM32(s->guest + VF_READY) = (uint32_t)s->file.ready_state;
    MEM32(s->guest + VF_LINK) = (uint32_t)s->file.current_link;
    MEM32(s->datasource + INPUT_POS) = s->pos;
}

static int writable(uint32_t addr, uint32_t bytes)
{
    return addr && void_vm_writable(addr, bytes);
}

static native_vorbis *try_open(uint32_t source, uint32_t guest)
{
    if (!source || guest != (uint64_t)source + 8 || ARG(2) || ARG(3) ||
        ARG(4) != READ_CB || ARG(5) != SEEK_CB || ARG(6) != CLOSE_CB || ARG(7) != TELL_CB ||
        !void_vm_readable(source, INPUT_POS + 4) || !writable(guest, VF_BYTES) ||
        !writable(source + INPUT_POS, 4)) return NULL;
    uint32_t data = MEM32(source + INPUT_DATA), size = MEM32(source + INPUT_SIZE);
    uint32_t pos = MEM32(source + INPUT_POS);
    if (!data || !size || size > INT32_MAX || pos || !void_vm_readable(data, size)) return NULL;

    native_vorbis *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->guest = guest;
    s->datasource = source;
    s->data = GPTR(data);
    s->size = size;
    if (ov_open_callbacks(s, &s->file, NULL, 0, memory_callbacks)) { free(s); return NULL; }
    const vorbis_info *vi = ov_info(&s->file, 0);
    if (ov_streams(&s->file) != 1 || !vi || vi->channels < 1 || vi->channels > 2 ||
        vi->rate <= 0 || vi->rate > INT32_MAX) {
        ov_clear(&s->file);
        free(s);
        return NULL;
    }
    return s;
}

static void log_evidence(void)
{
    void_log("[vorbis] mode=%d streams=%llu fallback=%llu reads=%llu pcm_bytes=%llu seeks=%llu eof=%llu contract_mismatch=%llu pcm_unequal=%llu max_sample_delta=%u",
        mode, (unsigned long long)evidence.opens, (unsigned long long)evidence.fallback,
        (unsigned long long)evidence.reads, (unsigned long long)evidence.bytes,
        (unsigned long long)evidence.seeks, (unsigned long long)evidence.eofs,
        (unsigned long long)evidence.mismatches, (unsigned long long)evidence.samples_unequal,
        evidence.max_sample_delta);
}

static void native_open(void)
{
    uint32_t source = ARG(0), guest = ARG(1);
    if (ARG(8) != VF_BYTES || *find_stream(guest)) { lifted[OPEN](); return; }
    native_vorbis *s = try_open(source, guest);
    if (!s) { ++evidence.fallback; lifted[OPEN](); return; }

    if (mode == 2) {
        lifted[OPEN]();
        if (g_eax) { ++evidence.mismatches; ov_clear(&s->file); free(s); return; }
    } else {
        s->info = void_galloc(32);
        if (!s->info) { ++evidence.fallback; ov_clear(&s->file); free(s); lifted[OPEN](); return; }
        const vorbis_info *vi = ov_info(&s->file, 0);
        uint32_t info[] = {(uint32_t)vi->version, (uint32_t)vi->channels, (uint32_t)vi->rate,
            (uint32_t)vi->bitrate_upper, (uint32_t)vi->bitrate_nominal, (uint32_t)vi->bitrate_lower,
            (uint32_t)vi->bitrate_window, 0};
        memcpy(GPTR(s->info), info, sizeof info);
        memset(GPTR(guest), 0, VF_BYTES);
        MEM32(guest) = source;
        MEM32(guest + 4) = 1;
        MEM32(guest + VF_INFO) = s->info;
        MEM32(guest + 0x2C8) = READ_CB;
        MEM32(guest + 0x2CC) = SEEK_CB;
        MEM32(guest + 0x2D0) = CLOSE_CB;
        MEM32(guest + 0x2D4) = TELL_CB;
        sync_vf(s);
        result_int(0);
    }
    s->next = streams;
    streams = s;
    if ((++evidence.opens & 63u) == 1) log_evidence();
}

static void native_clear(void)
{
    native_vorbis **at = find_stream(ARG(0));
    native_vorbis *s = *at;
    if (!s) { lifted[CLEAR](); return; }
    *at = s->next;
    int status = ov_clear(&s->file);
    if (mode == 2) {
        lifted[CLEAR]();
        evidence.mismatches += (int32_t)g_eax != status;
    } else {
        void_gfree(s->info);
        memset(GPTR(s->guest), 0, VF_BYTES);
        result_int(status);
    }
    free(s);
    if ((++evidence.clears & 63u) == 1) log_evidence();
}

static void native_info(void)
{
    native_vorbis *s = *find_stream(ARG(0));
    if (!s) { lifted[INFO](); return; }
    const vorbis_info *vi = ov_info(&s->file, (int32_t)ARG(1));
    if (mode == 2) {
        lifted[INFO]();
        evidence.mismatches += (!vi != !g_eax) ||
            (vi && g_eax && ((uint32_t)vi->channels != MEM32(g_eax + 4) || (uint32_t)vi->rate != MEM32(g_eax + 8)));
    } else {
        result_int(vi ? (int)s->info : 0);
    }
}

static void native_pcm_total(void)
{
    native_vorbis *s = *find_stream(ARG(0));
    if (!s) { lifted[PCM_TOTAL](); return; }
    int64_t value = ov_pcm_total(&s->file, (int32_t)ARG(1));
    if (mode == 2) {
        lifted[PCM_TOTAL]();
        evidence.mismatches += (uint64_t)value != ((uint64_t)g_edx << 32 | g_eax);
    } else {
        result_i64(value);
    }
}

static void native_time_total(void)
{
    native_vorbis *s = *find_stream(ARG(0));
    if (!s) { lifted[TIME_TOTAL](); return; }
    double value = ov_time_total(&s->file, (int32_t)ARG(1));
    if (mode == 2) {
        lifted[TIME_TOTAL]();
        evidence.mismatches += fabs(value - g_st[0]) > 1e-9;
    } else {
        fp_push(value);
        g_esp += 4;
    }
}

static void native_seek(void)
{
    native_vorbis *s = *find_stream(ARG(0));
    if (!s) { lifted[SEEK](); return; }
    int64_t pcm = (int64_t)((uint64_t)ARG(2) << 32 | ARG(1));
    int status = ov_pcm_seek_page(&s->file, pcm);
    ++evidence.seeks;
    if (mode == 2) {
        lifted[SEEK]();
        uint64_t guest_pcm = (uint64_t)MEM32(s->guest + VF_PCM + 4) << 32 | MEM32(s->guest + VF_PCM);
        evidence.mismatches += (int32_t)g_eax != status ||
            (!status && guest_pcm != (uint64_t)ov_pcm_tell(&s->file));
    } else {
        sync_vf(s);
        result_int(status);
    }
}

static void compare_pcm(const char *native, const char *original, int bytes, int sign)
{
    if (!memcmp(native, original, (size_t)bytes)) return;
    for (int i = 0; i < bytes; i += 2) {
        uint16_t a, b;
        memcpy(&a, native + i, 2);
        memcpy(&b, original + i, 2);
        if (a != b) {
            ++evidence.samples_unequal;
            unsigned delta = (unsigned)abs(sign ? (int16_t)a - (int16_t)b : (int)a - (int)b);
            if (delta > evidence.max_sample_delta) evidence.max_sample_delta = delta;
        }
    }
}

static void native_read(void)
{
    native_vorbis *s = *find_stream(ARG(0));
    if (!s) { lifted[READ](); return; }
    /* Both callers push five dwords. This DLL always writes little-endian
     * 16-bit samples and takes signedness in the fourth word. */
    uint32_t dst = ARG(1), bitstream = ARG(4);
    int length = (int32_t)ARG(2), sign = ARG(3) != 0;
    enum { MAX_PACKET_PCM = 4096 * 2 * 2 };
    if (length > MAX_PACKET_PCM) length = MAX_PACKET_PCM;
    if (length <= 0 || !writable(dst, (uint32_t)length) ||
        (bitstream && !writable(bitstream, 4))) {
        if (mode == 2) lifted[READ](); else result_int(OV_EINVAL);
        return;
    }
    int link = -1, count;
    if (mode == 2) {
        /* One packet has at most 4096 stereo samples at 16 bits. */
        char pcm[MAX_PACKET_PCM];
        count = (int)ov_read(&s->file, pcm, length, 0, 2, sign, &link);
        lifted[READ]();
        if ((int32_t)g_eax != count || (count > 0 && bitstream && (int32_t)MEM32(bitstream) != link))
            ++evidence.mismatches;
        else if (count > 0)
            compare_pcm(pcm, GPTR(dst), count, sign);
    } else {
        count = (int)ov_read(&s->file, GPTR(dst), length, 0, 2, sign, &link);
        if (count > 0 && bitstream) MEM32(bitstream) = (uint32_t)link;
        sync_vf(s);
        result_int(count);
    }
    ++evidence.reads;
    if (count > 0) evidence.bytes += (unsigned)count;
    if (!count) ++evidence.eofs;
    if ((evidence.reads & 1023u) == 1) log_evidence();
}

void ut3_vorbis_init(void)
{
    char path[1100];
    snprintf(path, sizeof path, "%s/vorbis-native", void_data_dir());
    FILE *f = fopen(path, "rb");
    int value = f ? fgetc(f) : 0;
    if (f) fclose(f);
    mode = void_native_mode(value == '2' ? 2 : value == '1');
    if (!mode) return;

    static const struct { uint32_t va; uint8_t bytes[10]; } pins[] = {
        {0x19001EE0, {0x56,0x8b,0x74,0x24,0x08,0x85,0xf6,0x0f,0x84,0xec}},
        {0x19001FE0, {0x81,0x7c,0x24,0x24,0xd8,0x02,0,0,0x56,0x74}},
        {0x19002470, {0x51,0x53,0x55,0x56,0x57,0x8b,0x7c,0x24,0x18,0x83}},
        {0x190024F0, {0x83,0xec,0x0c,0x56,0x57,0x8b,0x7c,0x24,0x18,0x83}},
        {0x19002870, {0x55,0x8b,0xec,0x83,0xe4,0xf8,0x81,0xec,0x8c,0}},
        {0x19003440, {0x8b,0x4c,0x24,0x04,0x83,0x79,0x04,0,0x74,0x20}},
        {0x19003700, {0x55,0x8b,0xec,0x83,0xe4,0xf8,0x83,0xec,0x14,0x53}},
        {READ_CB, {0x8b,0x4c,0x24,0x08,0x0f,0xaf,0x4c,0x24,0x0c,0x56}},
        {SEEK_CB, {0x8b,0x44,0x24,0x10,0x83,0xe8,0,0x74,0x36,0x83}},
        {CLOSE_CB, {0x33,0xc0,0xc3,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc,0xcc}},
        {TELL_CB, {0x8b,0x44,0x24,0x04,0x8b,0x80,0xe8,0x02,0,0}},
    };
    for (size_t i = 0; i < sizeof pins / sizeof *pins; ++i) {
        uint32_t va = pins[i].va;
        if (!void_vm_readable(va, sizeof pins[i].bytes) || memcmp(GPTR(va), pins[i].bytes, sizeof pins[i].bytes) ||
            (i < API_COUNT && !(lifted[i] = void_dispatch_find(va)))) {
            void_log("[vorbis] guest pin mismatch at %08x; retaining lifted decoder", va);
            return;
        }
    }
    void_dispatch_add(0x19001EE0, native_clear);
    void_dispatch_add(0x19001FE0, native_open);
    void_dispatch_add(0x19002470, native_pcm_total);
    void_dispatch_add(0x190024F0, native_time_total);
    void_dispatch_add(0x19002870, native_seek);
    void_dispatch_add(0x19003440, native_info);
    void_dispatch_add(0x19003700, native_read);
    void_log("[vorbis] native mode %d (%s)", mode, vorbis_version_string());
}
