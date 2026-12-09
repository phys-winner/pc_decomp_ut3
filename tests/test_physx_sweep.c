#include "host.h"
#include <assert.h>
#include <sys/mman.h>
extern void __wrap_sub_1E1E5840(void);
extern unsigned long long fixture_checks(void), fixture_mismatches(void);

enum {
    scene = 0x100000, bitmap = scene + 0x200, words = scene + 0x340,
    pages = scene + 0x400, records = scene + 0x500, holder = scene + 0x1800,
    boxes = scene + 0x1900, endpoints = scene + 0x2400, pairs = scene + 0x3800,
    nodes = scene + 0x4000, skip = scene + 0x4400, present = scene + 0x4500,
    events = scene + 0x5000, stack = scene + 0x10000, stack_guard = stack - 0x800,
    shape_count = 80, table = 0x1E2757E0, data_size = stack + 16 - scene
};
extern void oracle_sweep(void);
recomp_ehframe_t *g_eh_frames;
uint32_t g_eh_obj, g_eh_info;
static unsigned mode, yields, additions, cases, variant;
static uint32_t yield_trace;
static uint32_t rng = 0xC0768443u;
static uint8_t before[data_size], expected[data_size];

int void_physx_kernel_mode(void) { return mode; }
void void_log(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
}
/* The scheduler and pair callback can hand control to code that grows an
 * array. Keep the old storage mapped and move all four live buffers once. */
static void relocate_arrays(void)
{
    if (MEM32(holder) != boxes) return;
    memcpy(GPTR(scene + 0x8000), GPTR(boxes), shape_count * 32u);
    MEM32(holder) = scene + 0x8000;
    for (unsigned axis = 0; axis < 3; ++axis) {
        uint32_t from = MEM32(scene + 0x8C + axis * 12), to = scene + 0x9000 + axis * 0x600;
        memcpy(GPTR(to), GPTR(from), (shape_count * 2 + 2) * 8u);
        MEM32(scene + 0x8C + axis * 12) = to;
    }
}
static void on_yield(void)
{
    ++yields;
    for (unsigned i = 0; i < 0x158; i += 4)
        yield_trace = (yield_trace ^ MEM32(g_esp + i)) * 16777619u;
    if (variant % 22 == 0) relocate_arrays();
}
static uint32_t next_u32(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

/* Preserve the order and identity of calls across the boundary. The original
 * pair-removal code runs unmodified against live chains and bitmaps. */
void sub_1E213BC0(void)
{
    assert(g_ecx == pairs);
    const uint32_t a = MEM32(g_esp + 4), b = MEM32(g_esp + 8);
    assert(a < shape_count && b < shape_count);
    MEM32(events) = MEM32(events) * 16777619u ^ (a * 256u + b);
    ++MEM32(events + 4);
    ++additions;
    if (variant % 19 == 0) relocate_arrays();
    g_esp += 12;
}

struct endpoint { uint32_t value, tag; };
static int ordered(const void *a, const void *b)
{
    const struct endpoint *x = a, *y = b;
    if (x->value != y->value) return x->value > y->value ? 1 : -1;
    return x->tag < y->tag ? 1 : x->tag > y->tag ? -1 : 0;
}
static uint32_t key(float f)
{
    uint32_t bits;
    memcpy(&bits, &f, 4);
    return bits & 0x80000000u ? ~bits : bits | 0x80000000u;
}
static uint32_t record(unsigned i)
{
    return records + (i / 16) * 0x380 + (i % 16) * 0x34;
}

static void setup(unsigned n)
{
    variant = n;
    memset(GPTR(scene), 0, stack + 16 - scene);
    memset(GPTR(stack_guard), n % 256, stack - stack_guard);
    MEM32(scene + 8) = bitmap;
    MEM32(bitmap + 0x118) = words;
    MEM32(bitmap + 0x11C) = n % 17 ? 3 : 0;
    for (unsigned w = 0; w < 3; ++w)
        MEM32(words + 4 * w) = n % 17 == 1 ? 0 : next_u32() & (w == 2 ? 0xFFFFu : UINT32_MAX);
    MEM32(scene + 12) = 16;
    MEM32(scene + 0x18) = 4;
    MEM32(scene + 0x24) = pages;
    for (unsigned p = 0; p < 5; ++p) MEM32(pages + 4 * p) = record(p * 16);
    MEM32(scene + 0xB4) = holder;
    MEM32(holder) = boxes;
    MEM32(scene + 0xB0) = pairs;
    MEM32(pairs) = present;
    MEM32(pairs + 0x10) = skip;
    MEM32(pairs + 0x30) = nodes;
    MEM32(pairs + 0x40) = holder;
    memset(GPTR(present), 0xFF, 64);
    for (unsigned i = 0; i < shape_count; ++i) {
        const unsigned id = (i * 13 + n) % shape_count;
        MEM32(record(i) + 12) = id;
        MEM32(boxes + id * 32 + 24) = n % 4 ? id : 0;
        MEM16(boxes + id * 32 + 28) = id + 1;
        for (unsigned k = 0; k < 4; ++k)
            MEM16(nodes + (id + 1) * 12 + k * 2) = (id + 1 + k) % shape_count;
    }
    for (unsigned axis = 0; axis < 3; ++axis) {
        struct endpoint sorted[shape_count * 2];
        const uint32_t array = endpoints + 0x600 * axis;
        MEM32(scene + 0x8C + axis * 12) = array;
        for (unsigned i = 0; i < shape_count; ++i) {
            const uint32_t id = MEM32(record(i) + 12);
            float c = (int)i - 40 + (int)axis;
            float h = n % 8 <= 4 ? 96.0f : 2.0f;
            if (n % 8 == 6) c = i % 4;
            if (n % 8 == 7) { c = (i & 1) ? -0.0f : 0.0f; h = 0.0f; }
            sorted[i * 2] = (struct endpoint){key(c - h), id | 0x80000000u};
            sorted[i * 2 + 1] = (struct endpoint){key(c + h), id};
            int delta = (int)(next_u32() % 9) - 4;
            if (n % 8 == 0) delta = 0;
            if (n % 8 == 3) h += delta;
            else if (n % 8 == 4) c += delta * 5;
            else if (n % 8 != 7) c += delta * (n % 8 == 1 ? 0.125f : 1.0f);
            MEMF(record(i) + 28 + axis * 4) = c;
            MEMF(record(i) + 40 + axis * 4) = h;
            if (n % 23 == 0 && i < 8 && axis == 1) {
                static const uint32_t edge[] = {0, 0x80000000u, 1, 0x807FFFFFu,
                    0x7F800000u, 0xFF800000u, 0x7FC01234u, 0x7F7FFFFFu};
                MEM32(record(i) + 32) = edge[i];
            }
        }
        qsort(sorted, shape_count * 2, sizeof *sorted, ordered);
        memcpy(GPTR(array + 8), sorted, sizeof sorted);
        MEM32(array + (shape_count * 2 + 1) * 8) = UINT32_MAX;
        for (unsigned j = 0; j < shape_count * 2; ++j) {
            uint32_t tag = sorted[j].tag;
            MEM32(boxes + (tag << 5) + axis * 4 + ((tag >> 31) ? 0 : 12)) = j + 1;
        }
    }
    g_eax = next_u32(); g_ecx = scene; g_edx = next_u32(); g_ebx = next_u32();
    g_esi = next_u32(); g_edi = next_u32(); g_ebp = next_u32(); g_esp = stack;
    MEM32(stack) = RECOMP_RETADDR;
    g_backedges = n % 11 ? 0 : RECOMP_YIELD_EVERY - 3;
    recomp_yield_hook = on_yield;
}

static void run_case(unsigned n)
{
    setup(n);
    void_regs entry = {0}, oracle = {0}, actual = {0};
    void_regs_save(&entry);
    memcpy(before, GPTR(scene), data_size);
    yields = yield_trace = 0;
    oracle_sweep();
    const unsigned oracle_yields = yields;
    const uint32_t oracle_trace = yield_trace;
    void_regs_save(&oracle);
    memcpy(expected, GPTR(scene), data_size);
    for (mode = 0; mode <= 2; ++mode) {
        memcpy(GPTR(scene), before, data_size);
        void_regs_load(&entry);
        yields = yield_trace = 0;
        __wrap_sub_1E1E5840();
        void_regs_save(&actual);
        if (memcmp(expected, GPTR(scene), data_size) || memcmp(&actual, &oracle, sizeof actual) ||
            yields != oracle_yields || yield_trace != oracle_trace || fixture_mismatches()) {
            fprintf(stderr, "case %u mode %u differs: backedges %u/%u yields %u/%u\n",
                n, mode, actual.backedges, oracle.backedges, yields, oracle_yields);
            abort();
        }
        ++cases;
    }
}

static void time_batches(void)
{
    LARGE_INTEGER start, end;
    for (unsigned style = 0; style < 8; ++style) {
        int64_t ticks[2] = {0, 0};
        for (unsigned sample = 0; sample < 100; ++sample) {
            setup(8 * sample + style);
            void_regs entry = {0};
            void_regs_save(&entry);
            memcpy(before, GPTR(scene), data_size);
            for (unsigned repeat = 0; repeat < 40; ++repeat) {
                mode = (repeat ^ sample) & 1;
                memcpy(GPTR(scene), before, data_size);
                void_regs_load(&entry);
                QueryPerformanceCounter(&start);
                __wrap_sub_1E1E5840();
                QueryPerformanceCounter(&end);
                ticks[mode] += end.QuadPart - start.QuadPart;
            }
        }
        printf("style %u native/lifted elapsed %.3f\n", style, (double)ticks[1] / ticks[0]);
    }
}

int main(int argc, char **argv)
{
    assert(VirtualAlloc(GPTR(scene), 0x20000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE) == GPTR(scene));
    const uint32_t base = table & ~65535u;
    assert(VirtualAlloc(GPTR(base), 65536, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE) == GPTR(base));
    FILE *bits = fopen("bit-table.bin", "rb");
    assert(bits && fread(GPTR(table), 4, 32, bits) == 32);
    fclose(bits);
    for (unsigned n = 0; n < 1800; ++n) run_case(n);
    assert(fixture_checks() && additions && !fixture_mismatches());
    printf("PASS %u batch comparisons, %llu checked words, zero mismatches\n",
        cases, fixture_checks());
    if (argc == 2 && !strcmp(argv[1], "--timing")) time_batches();
    return 0;
}
