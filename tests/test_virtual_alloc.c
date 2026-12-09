/* Exercise the production guest memory map with UE3's actual allocation flags. */
#include "host.h"
#include <assert.h>
#include <unistd.h>
/* Include production VM/heap internals for precise trim callback checks.
 * ARM64: tools/build_host_test.py tests/test_virtual_alloc.c --objects BUILD/obj --output OUT
 * Portable Linux fixture/runner: verify/relay-20261208/w76/run-tests.sh. */
#include <sys/mman.h>
#include <errno.h>
static int fail_mmap_after;
static void *test_mmap(void *address, size_t size, int prot, int flags, int fd, off_t offset)
{
    if (fail_mmap_after && !--fail_mmap_after) { errno = ENOMEM; return MAP_FAILED; }
    return mmap(address, size, prot, flags, fd, offset);
}
#define mmap test_mmap
#include "../android/host/memory.c"
#undef mmap

void void_process_exit(uint32_t code, int detach) { (void)detach; _exit((int)code); }

static void zeroed(uint32_t address, uint32_t size)
{
    for (uint32_t i = 0; i < size; ++i) assert(!MEM8(address + i));
}

static void trim_tests(uint32_t info)
{
    for (unsigned hp = 1; hp <= 4; hp *= 4) {
        host_pages = hp; /* Emulate 4/16 KiB host protection granularity. */
        mem_trim = 1;
        uint32_t a = GVA(guest_sys_alloc(0x20000));
        uint32_t b = GVA(guest_sys_alloc(0x10000));
        uint32_t c = GVA(guest_sys_alloc(0x10000));
        assert(b == a + 0x20000 && c == b + 0x10000);
        memset(GPTR(a), 0xAB, 0x20000);
        MEM32(c) = 0x76543210;
        uint32_t old;
        assert(void_vm_protect(a + 0x10000, 0x1000, PAGE_READONLY_, &old));
        assert(void_vm_protect(c, 0x1000, PAGE_READONLY_, &old));
        assert(guest_sys_free(GPTR(a + 0x11000), 0x2000) == 0);
        assert(!void_vm_writable(a + 0x10000, 1) && !void_vm_writable(c, 1));
        assert(void_vm_query(c, info) == 28 && MEM32(info + 20) == PAGE_READONLY_);
        assert(!void_vm_readable(a + 0x11000, 1));
        assert(MEM8(a + 0x10000) == 0xAB && MEM8(a + 0x13000) == 0xAB);
        assert(void_vm_query(a + 0x11000, info) == 28);
        assert(MEM32(info + 4) == a && MEM32(info + 16) == MEM_RESERVE_);
        assert(void_vm_alloc(a + 0x11000, 0x2000, MEM_COMMIT_, 4));
        zeroed(a + 0x11000, 0x2000);
        /* Tail of A plus all B: C and the retained A prefix are live. */
        assert(guest_sys_free(GPTR(a + 0x14000), 0x1C000) == 0);
        assert(MEM8(a + 0x13000) == 0xAB && MEM32(c) == 0x76543210);
        assert(!void_vm_writable(c, 1));
        assert(void_vm_query(b, info) == 28 && MEM32(info + 16) == 0x10000);
        assert(guest_sys_free(GPTR(a), 0x40000) == -1); /* Hole: no partial mutation. */
        assert(MEM8(a) == 0xAB && MEM32(c) == 0x76543210);
        assert(guest_sys_free(GPTR(a), 0x20000) == 0);
        assert(guest_sys_free(GPTR(c), 0x10000) == 0);
        uint32_t external = void_vm_alloc(0, 0x10000, 0x3000, 4);
        assert(guest_sys_free(GPTR(external), 0x10000) == -1);
        assert(void_vm_writable(external, 0x10000));
        assert(void_vm_free(external, 0, MEM_RELEASE_));
        a = GVA(guest_sys_alloc(0x10000));
        b = GVA(guest_sys_alloc(0x10000));
        assert(b == a + 0x10000);
        MEM32(b) = 0x1234;
        fail_mmap_after = 2;
        /* Second release fails after the first succeeds: success plus safe leak. */
        assert(guest_sys_free(GPTR(a), 0x20000) == 0);
        assert(!void_vm_readable(a, 1) && MEM32(b) == 0x1234);
        assert(guest_sys_free(GPTR(b), 0x10000) == 0);
        a = GVA(guest_sys_alloc(0x20000));
        assert(guest_sys_free(GPTR(a + 0x1000), 0x1F000) == 0);
        assert(guest_sys_free(GPTR(a), 0x1000) == 0);
        assert(void_vm_query(a, info) == 28 && MEM32(info + 16) == 0x10000);
        a = GVA(guest_sys_alloc(0x1000));
        assert(guest_sys_free(GPTR(a), 0x1000) == 0);
        assert(void_vm_query(a, info) == 28 && MEM32(info + 16) == 0x10000);
        a = GVA(guest_sys_alloc(0x10000));
        assert(void_vm_free(a, 0, MEM_RELEASE_));
        external = void_vm_alloc(a, 0x10000, 0x3000, 4);
        assert(external == a && guest_sys_free(GPTR(external), 0x10000) == -1);
        assert(void_vm_free(external, 0, MEM_RELEASE_));
        /* Mode 2 preserves allocator bookkeeping, ordinary/zero reuse and neighbours. */
        mem_trim = 2;
        uint32_t h = void_heap_create(0, 0);
        uint32_t live = void_heap_alloc(h, 128, 0);
        MEM32(live) = 0xCAFEBABE;
        for (int zero = 0; zero <= 1; ++zero) {
            uint32_t block = void_heap_alloc(h, 512 * 1024, zero);
            assert(block);
            if (zero) zeroed(block, 512 * 1024);
            memset(GPTR(block), 0xCD, 512 * 1024);
            assert(void_heap_free(h, block));
            assert(MEM32(live) == 0xCAFEBABE);
        }
        assert(void_heap_free(h, live));
        assert(void_heap_destroy(h));
        mem_trim = 0;
        a = GVA(guest_sys_alloc(0x20000));
        /* Off keeps legacy semantics: size is ignored, entire base released. */
        assert(guest_sys_free(GPTR(a), 0x1000) == 0);
        assert(!void_vm_readable(a + 0x10000, 1));
    }
    host_pages = 1;
    pthread_mutex_lock(&vm_lock);
    struct timespec now;
    assert(!clock_gettime(CLOCK_MONOTONIC, &now));
    trim_last_ns = (uint64_t)now.tv_sec * 1000000000u + now.tv_nsec - 5000000000ull;
    trim_log();
    assert(!trim_released && !trim_decommitted);
    trim_decommitted = 4096;
    trim_log(); /* Immediate repeat must be throttled. */
    assert(trim_decommitted == 4096);
    pthread_mutex_unlock(&vm_lock);
}

int main(int argc, char **argv)
{
    void_mem_trim_init();
    if (argc > 1) assert(mem_trim == atoi(argv[1]));
    mem_trim = 0;
    void_mem_trim_init(); /* Once-only: a second call cannot reread/re-enable. */
    assert(mem_trim == 0);
    assert(void_guest_reserve());
    uint32_t info = void_vm_alloc(0, 4096, 0x3000, 4);
    assert(info);
    const uint32_t sizes[] = {1, 0x10000, 0x10001};
    for (unsigned i = 0; i < sizeof sizes / sizeof *sizes; ++i) {
        uint32_t rounded = (sizes[i] + 4095) & ~4095u;
        uint32_t address = void_vm_alloc(0, sizes[i], 0x1000, 4);
        assert(address && !(address & 0xFFFF));
        assert(void_vm_readable(address, rounded) && void_vm_writable(address, rounded));
        zeroed(address, rounded);
        assert(void_vm_query(address, info) == 28);
        assert(MEM32(info) == address && MEM32(info + 4) == address);
        assert(MEM32(info + 8) == 4 && MEM32(info + 12) == rounded);
        assert(MEM32(info + 16) == 0x1000 && MEM32(info + 20) == 4 && MEM32(info + 24) == 0x20000);
        MEM32(address) = 0x12345678;
        assert(void_vm_alloc(address, sizes[i], 0x1000, 4) == address);
        assert(MEM32(address) == 0x12345678);  /* Recommit keeps live contents. */
        memset(GPTR(address), 0xAB, rounded);
        assert(void_vm_free(address, rounded, 0x4000));
        assert(!void_vm_readable(address, rounded));
        assert(void_vm_alloc(address, sizes[i], 0x1000, 4) == address);
        zeroed(address, rounded);
        assert(void_vm_free(address, 0, 0x8000));
        assert(void_vm_query(address, info) == 28 && MEM32(info + 16) == 0x10000);
        assert(!void_vm_alloc(address, sizes[i], 0x1000, 4));
        assert(void_get_last_error() == ERROR_INVALID_ADDRESS_);
    }
    uint32_t reserved = void_vm_alloc(0, 0x3000, 0x2000, 4);
    assert(reserved && !void_vm_readable(reserved, 0x3000));
    assert(void_vm_alloc(reserved + 0xFFF, 2, 0x1000, 4) == reserved);
    assert(void_vm_readable(reserved, 0x2000) && !void_vm_readable(reserved + 0x2000, 1));
    assert(!void_vm_alloc(reserved + 0x2FFF, 2, 0x1000, 4));
    assert(!void_vm_readable(reserved + 0x2000, 1)); /* Failed ranges are not partially committed. */
    assert(void_vm_free(reserved, 0, 0x8000));
    assert(!void_vm_alloc(0, 0xFFFFFFFF, 0x1000, 4));
    assert(!void_vm_alloc(0xFFFFFFF0, 0x100, 0x1000, 4));
    assert(!void_vm_alloc(0x7FFDFFF0, 0x100, 0x1000, 4));
    assert(!void_vm_alloc(0, 0, 0x1000, 4));
    trim_tests(info);
    assert(void_vm_free(info, 0, 0x8000));
    puts("VirtualAlloc production host PASS: trim/off, ownership, failure-after-return, live neighbours, 4/16 KiB, purge/reuse; NULL COMMIT reserve, alignment, rounding, query, zeroing, recommit, decommit/release, non-NULL failure and overflow");
    return 0;
}
