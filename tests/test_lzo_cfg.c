/* Execute actual UE3 compressed blocks in the production lifted LZO owner. */
#include "host.h"
#include "functions.h"
#include "../android/host/lzo_native.c"
#include <assert.h>
#include <sys/mman.h>

enum { INPUT = 0x30000000, OUTPUT = 0x31000000, LENGTH = 0x32000000,
       REGION = 0x40000, IMAGE = 0x01570000, IMAGE_SIZE = 0x20000, STACK = 0x308000 };

static void claim(uint32_t address, size_t size)
{
    assert(mmap(GPTR(address), size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS |
                MAP_FIXED_NOREPLACE, -1, 0) == GPTR(address));
}

int void_vm_readable(uint32_t address, uint32_t size)
{
    return (address >= INPUT && (uint64_t)address + size <= INPUT + REGION) ||
           (address >= LENGTH && (uint64_t)address + size <= LENGTH + 0x1000u);
}

int void_vm_writable(uint32_t address, uint32_t size)
{
    return (address >= OUTPUT && (uint64_t)address + size <= OUTPUT + REGION) ||
           (address >= LENGTH && (uint64_t)address + size <= LENGTH + 0x1000u);
}

void void_lift_trap(uint32_t address, const char *reason)
{
    fprintf(stderr, "Unexpected LZO dispatch %08x: %s\n", address, reason);
    abort();
}

recomp_func_t void_resolve(uint32_t address)
{
    void_lift_trap(address, "unresolved");
    return NULL;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    claim(IMAGE, IMAGE_SIZE);
    FILE *image = fopen(argv[1], "rb");
    assert(image && fread(GPTR(IMAGE), IMAGE_SIZE, 1, image) == 1);
    assert(!fclose(image));
    claim(INPUT, REGION); claim(OUTPUT, REGION); claim(LENGTH, 4096);
    claim(STACK - 0x1000, 0x2000);
    const uint32_t input = INPUT, output = OUTPUT, length = LENGTH, region = REGION, stack = STACK;
    uint8_t source[0x40000], expected[0x40000];
    FILE *file = fopen(argv[2], "rb"); assert(file);
    uint32_t cases, native_cases = 0; assert(fread(&cases, 4, 1, file) == 1);
    for (uint32_t index = 0; index < cases; ++index) {
        uint32_t row[6]; assert(fread(row, 4, 6, file) == 6);
        uint32_t size = row[0], capacity = row[1], source_offset = 64 + row[2], destination_offset = 64 + row[3];
        assert(source_offset + size < region && destination_offset + capacity < region);
        memset(source, 0xCC, region);
        assert(fread(source + source_offset, 1, size, file) == size);
        assert(fread(expected, 1, region, file) == region);
        memcpy(GPTR(input), source, region); memset(GPTR(output), 0xA5, region); memset(GPTR(length), 0xA5, 16);
        MEM32(length + 4) = capacity;
        g_esp = stack; g_ebp = 0x71234567; g_ebx = 0xB1234567; g_esi = 0x51234567; g_edi = 0x61234567;
        MEM32(stack) = 0xDEAD0000; MEM32(stack + 4) = input + source_offset;
        MEM32(stack + 8) = size; MEM32(stack + 12) = output + destination_offset;
        MEM32(stack + 16) = length + 4; MEM32(stack + 20) = 0;
        int used_native = lzo_guest_block(ARG(0), ARG(1), ARG(2), ARG(3));
        assert(used_native == (row[4] == 0));
        native_cases += (unsigned)used_native;
        if (used_native) {
            g_eax = 0;
            g_esp += 4;
        } else {
            __real_sub_01579230();
        }
        if (g_eax != row[4] || MEM32(length + 4) != row[5] || memcmp(GPTR(output), expected, region) ||
            memcmp(GPTR(input), source, region) || MEM32(length) != 0xA5A5A5A5 ||
            MEM32(length + 8) != 0xA5A5A5A5 || MEM32(length + 12) != 0xA5A5A5A5 ||
            g_esp != stack + 4 || g_ebp != 0x71234567 || g_ebx != 0xB1234567 ||
            g_esi != 0x51234567 || g_edi != 0x61234567) {
            fprintf(stderr, "LZO failure case%u input%u capacity%u align%u/%u result%d/%d output%u/%u\n",
                    index, size, capacity, row[2], row[3], (int32_t)g_eax, (int32_t)row[4], MEM32(length + 4), row[5]);
            return 1;
        }
    }
    assert(fgetc(file) == EOF); fclose(file);
    printf("LZO native PASS: %u native blocks, %u exact fallbacks, x86 oracle output/guards/ABI\n",
           native_cases, cases - native_cases);
    return 0;
}
