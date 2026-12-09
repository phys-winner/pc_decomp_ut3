/* UE3 package blocks use LZO1X and are at most 128 KiB. */
#include "host.h"
#include "native_mode.inc"

#define LZO_BLOCK_MAX 0x20000u

extern void __real_sub_01579230(void);

static int lzo_mode = -1;

static int lzo_length(const uint8_t **input, const uint8_t *end, size_t *length, size_t base)
{
    while (*input != end && **input == 0) {
        ++*input;
        base += 255;
        if (base > LZO_BLOCK_MAX) return 0;
    }
    if (*input == end) return 0;
    *length = base + *(*input)++;
    return 1;
}

static void lzo_match(uint8_t *output, size_t distance, size_t length)
{
    const uint8_t *match = output - distance;
    if (distance >= length) {
        memcpy(output, match, length);
    } else if (distance == 1) {
        memset(output, *match, length);
    } else {
        while (length--) *output++ = *match++;
    }
}

static int lzo_block(const uint8_t *input, size_t size, uint8_t *output, size_t capacity, size_t *written)
{
    const uint8_t *end = input + size;
    size_t produced = 0;
    unsigned state = 0;
    if (input != end && *input > 17) {
        size_t count = *input++ - 17u;
        if (count > (size_t)(end - input) || count > capacity) return 0;
        memcpy(output, input, count);
        input += count;
        produced = count;
        state = count < 4 ? (unsigned)count : 4;
    }
    while (input != end) {
        unsigned token = *input++, tail;
        size_t length, distance;
        if (token < 16 && !state) {
            length = token + 3u;
            if (!token && !lzo_length(&input, end, &length, 18u)) return 0;
            if (length > (size_t)(end - input) || length > capacity - produced) return 0;
            memcpy(output + produced, input, length);
            input += length;
            produced += length;
            state = 4;
            continue;
        }
        if (token < 16 || token >= 64) {
            if (input == end) return 0;
            tail = token & 3u;
            if (token >= 64) {
                length = (token >> 5) + 1u;
                distance = 1u + ((token >> 2) & 7u) + ((size_t)*input++ << 3);
            } else {
                length = state == 4 ? 3 : 2;
                distance = (state == 4 ? 2049u : 1u) + (token >> 2) + ((size_t)*input++ << 2);
            }
        } else {
            const int far = token < 32;
            unsigned count = token & (far ? 7u : 31u);
            length = count + 2u;
            if (!count && !lzo_length(&input, end, &length, far ? 9u : 33u)) return 0;
            if (end - input < 2) return 0;
            tail = input[0] & 3u;
            distance = (input[0] >> 2) + ((size_t)input[1] << 6);
            input += 2;
            if (far) {
                distance += (token & 8u) << 11;
                if (!distance) {
                    if (length != 3 || input != end) return 0;
                    *written = produced;
                    return 1;
                }
                distance += 0x4000u;
            } else {
                ++distance;
            }
        }
        if (distance > produced || length + tail > capacity - produced || tail > (size_t)(end - input))
            return 0;
        lzo_match(output + produced, distance, length);
        produced += length;
        memcpy(output + produced, input, tail);
        produced += tail;
        input += tail;
        state = tail;
    }
    return 0;
}

static int lzo_overlaps(uint32_t a, uint32_t a_size, uint32_t b, uint32_t b_size)
{
    return a_size && b_size && (uint64_t)a < (uint64_t)b + b_size && (uint64_t)b < (uint64_t)a + a_size;
}

static int lzo_guest_block(uint32_t src, uint32_t size, uint32_t dst, uint32_t length)
{
    uint8_t scratch[LZO_BLOCK_MAX];
    size_t written;
    if (!void_vm_readable(length, 4) || !void_vm_writable(length, 4) ||
        !size || size > LZO_BLOCK_MAX + 1024u || !void_vm_readable(src, size))
        return 0;
    const uint32_t capacity = MEM32(length);
    if (capacity > LZO_BLOCK_MAX || (capacity && !void_vm_writable(dst, capacity)) ||
        lzo_overlaps(src, size, dst, capacity) || lzo_overlaps(length, 4, dst, capacity) ||
        lzo_overlaps(length, 4, src, size) ||
        lzo_overlaps(g_esp - 36u, 60, dst, capacity) || lzo_overlaps(g_esp - 36u, 60, src, size) ||
        lzo_overlaps(g_esp - 36u, 60, length, 4) ||
        !lzo_block(GPTR(src), size, scratch, capacity, &written))
        return 0;
    if (written) memcpy(GPTR(dst), scratch, written);
    MEM32(length) = (uint32_t)written;
    return 1;
}

void __wrap_sub_01579230(void)
{
    if (!lzo_mode || !lzo_guest_block(ARG(0), ARG(1), ARG(2), ARG(3))) {
        __real_sub_01579230();
        return;
    }
    g_eax = 0;
    g_esp += 4;
}

void void_lzo_native_init(void)
{
    char path[1100];
    snprintf(path, sizeof path, "%s/lzo-native", void_data_dir());
    FILE *file = fopen(path, "rb");
    int selected = !file || fgetc(file) != '0';
    if (file) fclose(file);
    lzo_mode = void_native_mode(selected);
    void_log("[native-lzo] UE3 package decoder: mode %d", lzo_mode);
    void_dispatch_add(0x01579230u, __wrap_sub_01579230);
}
