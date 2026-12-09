/* PhysXCore 1E1E5840 updates the sorted min/max endpoint arrays and their
 * backlinks for every dirty AABB. The pair manager can allocate on overlap.
 * The native specialization keeps the exact ordering of those calls and the
 * lifted x87 bounds (including the double intermediates and binary32 stores).
 *
 * Between the saved registers and the two AABB buffers are 70 private dwords,
 * used for endpoint indices, keys, owners and bitmap iteration. None of their
 * addresses escapes. Use normal host locals there instead of volatile 32-bit
 * guest addresses. Publish the entire frame at guest calls, yields and return.
 * The builder embeds the selected x87/register variant in this TU. */
#include "host.h"

extern int void_physx_kernel_mode(void);
extern void __real_sub_1E1E5840(void);
extern void sub_1E213BC0(void);

static unsigned long long sweep_checked, sweep_mismatches;

static uint32_t sweep_compare(uint32_t address, uint32_t native, uint32_t lifted)
{
    if (native != lifted && sweep_mismatches++ < 24)
        void_log("[physx] sweep %08X: native %08X, lifted %08X", address, native, lifted);
    if ((++sweep_checked & 0x3FFFFFu) == 0)
        void_log("[physx] sweep checked %llu words, %llu mismatches", sweep_checked, sweep_mismatches);
    return lifted;
}

#define SWEEP_LOCAL(off) frame[((off) - 0x10u) / 4u]
#define SWEEP_READ(off) (checking ? sweep_compare(esp + (off), SWEEP_LOCAL(off), MEM32(esp + (off))) : SWEEP_LOCAL(off))
#define SWEEP_STORE(off, value) do { \
    SWEEP_LOCAL(off) = (value); \
    if (checking) MEM32(esp + (off)) = (value); \
} while (0)

/* The original isolates a nonzero bitmap's lowest bit, multiplies by a De
 * Bruijn constant and loads its index from a read-only table. ARM64 lowers
 * ctz to RBIT + CLZ. Diagnostic mode checks the live image's table result. */
#define SWEEP_BIT(word, index) (checking ? sweep_compare(0x1E2757E0u + 4u * (index), \
    (uint32_t)__builtin_ctz(word), MEM32(0x1E2757E0u + 4u * (index))) : (uint32_t)__builtin_ctz(word))

/* Keep the 280-byte handoff in one place. Inlining both copies at every
 * potential scheduler exit bloats the ARM64 endpoint loops. */
static __attribute__((noinline)) void sweep_copy_frame(void *to, const void *from)
{
    memcpy(to, from, 0x118);
}
#define SWEEP_RELOAD() sweep_copy_frame(frame, GPTR(frame_va))
#define SWEEP_RAM32(addr) (*(uint32_t *)RECOMP_MEM_ADDR(addr))
#define SWEEP_RAM16(addr) (*(uint16_t *)RECOMP_MEM_ADDR(addr))
struct sweep_arrays { uint32_t x, y, z, holder, boxes; };
#define SWEEP_ARRAYS() do { \
    arrays.x = MEM32(esi + 0x8Cu); arrays.y = MEM32(esi + 0x98u); arrays.z = MEM32(esi + 0xA4u); \
    arrays.holder = MEM32(esi + 0xB4u); arrays.boxes = MEM32(arrays.holder); \
} while (0)
#define SWEEP_FIELD(field, addr) (checking ? sweep_compare((addr), arrays.field, MEM32(addr)) : arrays.field)
#define SWEEP_PUBLISH() do { \
    if (checking) { \
        for (unsigned i = 0; i < sizeof frame / sizeof frame[0]; ++i) \
            sweep_compare(frame_va + 4u * i, frame[i], MEM32(frame_va + 4u * i)); \
    } else sweep_copy_frame(GPTR(frame_va), frame); \
} while (0)

/* Keep the original scheduler hook and register publication at each backedge.
 * On the ordinary path there is only one increment. A hook may change the
 * resumed guest frame; address it through the resumed ESP. */
#define SWEEP_BACKEDGE(refresh) do { \
    if (__builtin_expect(RECOMP_BACKEDGE_COUNTER + 1u >= RECOMP_YIELD_EVERY && recomp_yield_hook, 0)) { \
        SWEEP_PUBLISH(); \
        RECOMP_BACKEDGE(); \
        frame_va = esp + 0x10u; \
        SWEEP_RELOAD(); \
        refresh; \
    } else { RECOMP_BACKEDGE(); } \
} while (0)

/* The lifted control flow retains original block labels and flag temporaries. */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-label"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#include "physx_sweep_body.inc"
#pragma clang diagnostic pop

static __attribute__((cold, noinline)) void sweep_checked_run(void) { sweep_body(1); }

void __wrap_sub_1E1E5840(void)
{
    const int mode = void_physx_kernel_mode();
    if (mode == 1) sweep_body(0);
    else if (mode == 2) sweep_checked_run();
    else __real_sub_1E1E5840();
}
