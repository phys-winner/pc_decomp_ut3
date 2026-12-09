#include "rhi_context.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

int rhi_boot_native_enabled(void) { return 0; }
typedef void (*void_fn)(void);
typedef struct { int refs; } void_com_object;
typedef struct d3d_device { int unused; } d3d_device;

enum {
    BUFFER_BYTES = 64, STACK = 0x10000, OUT = 0x10100,
    RHI = 0x10200, ARRAY = 0x10300, VTABLE = 0x10400, DATA = 0x10500,
    NATIVE = 0x10600, LEGACY = 0x10700,
    GET_DATA = 0x01100000, GET_SIZE = 0x01100010, DISCARD = 0x01100020,
};
static uint8_t *guest;
static uint32_t g_esp, g_ecx, g_eax;
static int rhi_mode, index_buffer, dynamic, initial_data;
static uint32_t index_stride;
static unsigned size_reads, data_reads, discards, creates, originals, compares;
static d3d_device device;
static RhiBuffer created;

#define GPTR(va) (guest + (uint32_t)(va))
#define MEM32(va) (*(uint32_t *)GPTR(va))
#define ARG(i) MEM32(g_esp + 4 + 4 * (i))

void *void_com_host(uint32_t address);
static d3d_device *rhi_device(uint32_t address)
{
    assert(address == RHI);
    return &device;
}

_Noreturn static void void_fatal(const char *message, ...)
{
    puts(message);
    abort();
}

static void rhi_return(uint32_t sp, unsigned bytes, uint32_t result)
{
    g_esp = sp + bytes + 4;
    g_eax = result;
}

static uint32_t void_call_guest(uint32_t fn, int nargs, const uint32_t *args, int pops)
{
    assert(g_ecx == ARRAY && !nargs && !args && pops == 1 && !discards);
    switch (fn) {
    case GET_SIZE:
        assert(size_reads == data_reads);
        ++size_reads;
        return BUFFER_BYTES;
    case GET_DATA:
        assert(size_reads == data_reads + 1);
        ++data_reads;
        return DATA;
    case DISCARD:
        assert(data_reads && size_reads == data_reads);
        ++discards;
        memset(GPTR(DATA), 0, BUFFER_BYTES);
        return 0;
    default:
        abort();
    }
}

static RhiBuffer *check_create(d3d_device *d, int index, uint32_t size, uint32_t usage,
    uint32_t format, uint32_t pool, const void *initial, uint32_t initial_bytes, int cpu_only)
{
    ++creates;
    assert(d == &device && index == index_buffer && size == BUFFER_BYTES);
    assert(usage == (dynamic ? 0x208u : 0u));
    assert(pool == (dynamic ? 0u : 1u));
    assert(format == (index ? (index_stride == 2 ? 101u : 102u) : 0u));
    assert(initial == (initial_data ? GPTR(DATA) : NULL));
    assert(initial_bytes == (initial_data ? BUFFER_BYTES : 0u));
    assert(!initial || ((const uint8_t *)initial)[BUFFER_BYTES - 1] == 0x5a);
    assert(cpu_only == (rhi_mode == 2));
    created.guest = NATIVE;
    return &created;
}

RhiBuffer *rhi_buffer_create(d3d_device *d, int index, uint32_t size, uint32_t usage,
    uint32_t format, uint32_t pool, const void *initial, uint32_t initial_bytes)
{
    return check_create(d, index, size, usage, format, pool, initial, initial_bytes, 0);
}

RhiBuffer *rhi_buffer_create_cpu(d3d_device *d, int index, uint32_t size, uint32_t usage,
    uint32_t format, uint32_t pool, const void *initial, uint32_t initial_bytes)
{
    return check_create(d, index, size, usage, format, pool, initial, initial_bytes, 1);
}

void rhi_buffer_compare_attach(uint32_t legacy_ref, RhiBuffer *candidate, uint32_t native_ref)
{
    assert(legacy_ref == LEGACY + 4 && candidate == &created && native_ref == NATIVE + 4);
    ++compares;
}

void rhi_buffer_compare_result(uint32_t native, uint32_t legacy)
{
    assert(native == legacy);
    ++compares;
}

typedef struct void_com_class void_com_class;
int rhi_token_active(void) { return 0; }
void *rhi_token_lookup(uint32_t guest) { (void)guest; return NULL; }
int rhi_token_owns(const void_com_object *object) { (void)object; return 0; }
uint32_t rhi_token_publish(void_com_object *object, void_com_class *cls)
{ (void)object; (void)cls; abort(); return 0; }
uint32_t rhi_token_release(void_com_object *object) { (void)object; abort(); return 0; }
#define RHI_BUFFER_HOOKS
#include "rhi_buffer.inc"

/* Original-entry stand-ins use literal guest stack locations from
 * functions_0693.c:3951,3969,4027 and :4444,4462,4506. */
static void original_create(uint32_t out, uint32_t size, uint32_t array, uint32_t flags,
    unsigned stack_bytes)
{
    assert(g_esp == STACK && g_ecx == RHI && out == OUT && size == BUFFER_BYTES);
    assert(array == (initial_data ? ARRAY : 0) && flags == (uint32_t)dynamic);
    ++originals;
    if (array) {
        g_ecx = array;
        assert(void_call_guest(GET_SIZE, 0, NULL, 1) == size);
        assert(void_call_guest(GET_DATA, 0, NULL, 1) == DATA);
        void_call_guest(DISCARD, 0, NULL, 1);
    }
    MEM32(out) = LEGACY + 4;
    rhi_return(STACK, stack_bytes, out);
}

void sub_01593090(void)
{
    original_create(MEM32(STACK + 4), MEM32(STACK + 8), MEM32(STACK + 12), MEM32(STACK + 16), 16);
}

void sub_01592D30(void)
{
    assert(MEM32(STACK + 8) == index_stride);
    original_create(MEM32(STACK + 4), MEM32(STACK + 12), MEM32(STACK + 16), MEM32(STACK + 20), 20);
}

int main(int argc, char **argv)
{
    assert(argc == 5);
    rhi_mode = atoi(argv[1]);
    index_buffer = strcmp(argv[2], "vb") != 0;
    index_stride = strcmp(argv[2], "ib16") == 0 ? 2 : 4;
    dynamic = atoi(argv[3]);
    initial_data = atoi(argv[4]);
    const struct rlimit no_core = {0, 0};
    assert(setrlimit(RLIMIT_CORE, &no_core) == 0);
    /* A mapped guest zero page with no access reproduces the port8 fault
     * when the boolean 1 is used by MEM32(array). */
    const size_t page = (size_t)sysconf(_SC_PAGESIZE);
    const size_t bytes = 0x20000;
    guest = mmap(NULL, bytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(guest != MAP_FAILED && page <= STACK);
    assert(mprotect(guest + page, bytes - page, PROT_READ | PROT_WRITE) == 0);
    MEM32(ARRAY) = VTABLE;
    MEM32(VTABLE) = GET_DATA;
    MEM32(VTABLE + 4) = GET_SIZE;
    MEM32(VTABLE + 8) = DISCARD;
    memset(GPTR(DATA), 0x5a, BUFFER_BYTES);

    g_esp = STACK;
    g_ecx = RHI;
    MEM32(STACK) = 0xdeadbeef;
    MEM32(STACK + 4) = OUT;
    const uint32_t array = initial_data ? ARRAY : 0;
    if (index_buffer) {
        MEM32(STACK + 8) = index_stride;
        MEM32(STACK + 12) = BUFFER_BYTES;
        MEM32(STACK + 16) = array;
        MEM32(STACK + 20) = dynamic;
        rhi_create_index_buffer();
    } else {
        MEM32(STACK + 8) = BUFFER_BYTES;
        MEM32(STACK + 12) = array;
        MEM32(STACK + 16) = dynamic;
        rhi_create_vertex_buffer();
    }

    assert(g_eax == OUT && g_esp == STACK + (index_buffer ? 24 : 20));
    assert(MEM32(OUT) == (rhi_mode == 1 ? NATIVE : LEGACY) + 4u);
    assert(creates == (unsigned)(rhi_mode != 0) && originals == (unsigned)(rhi_mode != 1));
    assert(compares == (rhi_mode == 2 ? 3u : 0u));
    assert(size_reads == (unsigned)initial_data * (rhi_mode == 2 ? 2u : 1u));
    assert(data_reads == size_reads && discards == (unsigned)initial_data);
    assert(munmap(guest, bytes) == 0);
    return 0;
}
