/* UnrealScript execution: native opcode dispatch specializations of the retained
 * 00BD3830/00BD3AC0 bodies. Keep the guest frame, EH chain, flags and cooperative
 * scheduling exact; fuse the common literal/self opcodes and cache their resolved
 * targets in invalidatable sites. 4440/4480 bridge direct VM calls through the same switch.
 * This audited copy is pinned to the canonical bodies by tests/test_guest_hot.py.
 * No regenerated input or build-time source rewriting is required.
 *
 * userdata/guest-hot: absent/0 lifted, 1 native, 2 checked dispatch and literal bodies. Checking
 * compares each native literal prediction with its lifted body, and dispatch
 * decisions with the original resolver. Callbacks execute once.
 * UT3_EXECUTION_MODE=exact always executes the original lifted entry.
 */
#define RECOMP_GENERATED_CODE
#define RECOMP_LOCAL_REGS
#include "host.h"
#include "native_mode.inc"

extern void sub_00404A00(void);
extern void sub_004055A0(void);
extern void sub_00B4F1F0(void);
extern void sub_00B541F0(void);
extern void sub_00B54280(void);
extern void sub_00B778E0(void);
extern void sub_00B81E70(void);
extern void sub_00B86460(void);
extern void sub_00BCA2E0(void);
extern void sub_00BD0A00(void);
extern void sub_00BD0AC0(void);
extern void sub_00BD7BF0(void);
extern void sub_01288EF2(void);
extern void sub_01288FD4(void);
extern void sub_01289150(void);
extern void sub_01289640(void);
extern void sub_01289660(void);
extern void sub_00BD3830(void);
extern void sub_00BD3AC0(void);
extern void sub_00BD4440(void);
extern void sub_00BD4480(void);

static int hot_mode = -1;
static int hot_literal, hot_hud, hot_terrain;
/* Read at startup; core.c consults this only on a polymorphic cache hit. */
int void_guest_hot_icache;
static unsigned long long hot_checked, hot_mismatches;
static recomp_icache_t literal_sites[256];
static void guest_hot_00BD3830(void), guest_hot_00BD3AC0(void);

static int hot_switch(const char *name, int fallback)
{
    char path[1100];
    snprintf(path, sizeof path, "%s/%s", void_data_dir(), name);
    FILE *file = fopen(path, "rb");
    const int value = file ? fgetc(file) : -1;
    if (file) fclose(file);
    return value == '0' ? 0 : value == '1' ? 1 : fallback;
}

static __attribute__((cold, noinline)) int hot_mode_load(void)
{
    char path[1100];
    snprintf(path, sizeof path, "%s/guest-hot", void_data_dir());
    FILE *file = fopen(path, "rb");
    const int value = file ? fgetc(file) : '0';
    if (file) fclose(file);
    hot_mode = void_native_mode(value == '1' ? 1 : value == '2' ? 2 : 0);
    const int fallback = hot_mode != 0;
    /* A component may be enabled with master 0 for an isolated A/B. Exact
     * overrides every component, including explicit component files. */
    hot_literal = void_native_mode(hot_switch("guest-hot-literal", fallback));
    void_guest_hot_icache = void_native_mode(hot_switch("guest-hot-icache", fallback));
    hot_hud = void_native_mode(hot_switch("guest-hot-hud", fallback));
    hot_terrain = void_native_mode(hot_switch("guest-hot-terrain", fallback));
    void_log("[guest-hot] mode %d; literal=%d icache=%d hud=%d terrain=%d (restart to change)",
        hot_mode, hot_literal, void_guest_hot_icache, hot_hud, hot_terrain);
    return hot_mode;
}
static inline int guest_hot_mode(void)
{
    return __builtin_expect(hot_mode >= 0, 1) ? hot_mode : hot_mode_load();
}
int void_guest_hot_mode(void) { return guest_hot_mode(); }
int void_guest_hot_terrain_mode(void)
{
    const int mode = guest_hot_mode();
    return hot_terrain ? (mode == 2 ? 2 : 1) : 0;
}
void void_guest_hot_switch_init(void) { (void)guest_hot_mode(); }

static inline int hot_literal_mode(void)
{
    const int mode = guest_hot_mode();
    return hot_literal ? (mode == 2 ? 2 : 1) : 0;
}

static __attribute__((cold, noinline)) recomp_func_t hot_check(uint32_t va, recomp_func_t native)
{
    /* The lifted body uses precisely this resolver for the same GNatives VA.
     * Compare before the callback and use the lifted decision on any mismatch. */
    const recomp_func_t lifted = void_resolve(va);
    if (native != lifted && hot_mismatches++ < 24)
        void_log("[guest-hot] opcode dispatch mismatch at %08X (%llu mismatches)", va, hot_mismatches);
    if ((++hot_checked & 0xFFFFFu) == 0)
        void_log("[guest-hot] checked %llu dispatches, %llu mismatches", hot_checked, hot_mismatches);
    return lifted;
}

/* MOV-only literal handlers: execute inside the VM's register locals, avoiding
 * a guest register round trip (flags remain visible to the scheduler). Compare the resolved function pointer too:
 * a debugger, HUD hook or later replacement must still get its callback. */
extern void sub_00BC0850(void), sub_00BC0880(void), sub_00BC0890(void);
extern void sub_00BC08A0(void), sub_00BC08B0(void), sub_00BC08C0(void);
static inline int hot_literal_kind(uint32_t va, recomp_func_t fn)
{
    switch (va) {
    case 0x00BC0850u: return fn == sub_00BC0850 ? 2 : -1;
    case 0x00BC0880u: return fn == sub_00BC0880 ? 0 : -1;
    case 0x00BC0890u: return fn == sub_00BC0890 ? 1 : -1;
    case 0x00BC08A0u: return fn == sub_00BC08A0 ? 1 : -1;
    case 0x00BC08B0u: return fn == sub_00BC08B0 ? 0 : -1;
    case 0x00BC08C0u: return fn == sub_00BC08C0 ? 0 : -1;
    default: return -1;
    }
}

static __attribute__((cold, noinline)) void hot_literal_checked(uint32_t va, int kind, recomp_func_t fn)
{
    void_regs expected = {0}, actual = {0};
    void_regs_save(&expected);
    const uint32_t out = MEM32(g_esp + 8u), value = kind == 2 ? g_ecx : (uint32_t)kind;
    expected.eax = out;
    expected.esp += 12u;
#if defined(RECOMP_TRACE) || defined(RECOMP_CALL_DIAG)
    expected.cur = va;
#else
    (void)va;
#endif
    fn(); /* Only the lifted store happens; never repeat a script side effect. */
    void_regs_save(&actual);
    if ((memcmp(&expected, &actual, sizeof actual) || MEM32(out) != value) && hot_mismatches++ < 24)
        void_log("[guest-hot] literal body mismatch at %08X (%llu mismatches)", va, hot_mismatches);
    ++hot_checked;
}

#if defined(RECOMP_TRACE) || defined(RECOMP_CALL_DIAG)
#define HOT_CAN_FUSE 0
#else
#define HOT_CAN_FUSE 1
#endif
#define HOT_LITERAL_OR_CHECKED(target) do { \
    const uint32_t hot_va = (target); \
    recomp_icache_t *hot_site = &literal_sites[((hot_va >> 4) ^ hot_va) & 255u]; \
    recomp_func_t hot_fn; \
    if (__builtin_expect(hot_site->key == ~hot_va, 1)) hot_fn = hot_site->fn; \
    else { \
        RECOMP_FLAGS_OUT(); RECOMP_REGS_OUT(); \
        hot_fn = void_resolve_site(hot_site, hot_va); \
    } \
    const int hot_kind = hot_literal_kind(hot_va, hot_fn); \
    if (HOT_CAN_FUSE && !checking && hot_kind >= 0) { \
        PUSH32(esp, RECOMP_RETADDR); \
        eax = MEM32(esp + 8u); \
        MEM32(eax) = hot_kind == 2 ? ecx : (uint32_t)hot_kind; \
        esp += 12u; \
        RECOMP_FLAGS_OUT(); \
    } else { \
        RECOMP_DIAG_ICALL(hot_va); \
        RECOMP_FLAGS_OUT(); RECOMP_REGS_OUT(); \
        if (checking) hot_fn = hot_check(hot_va, hot_fn); \
        RECOMP_DIAG_CALLER \
        PUSH32(esp, RECOMP_RETADDR); \
        g_esp = esp; \
        if (checking && hot_kind >= 0) hot_literal_checked(hot_va, hot_kind, hot_fn); \
        else hot_fn(); \
        RECOMP_REGS_IN(); \
        RECOMP_FLAGS_IN(); \
        RECOMP_DIAG_RESTORE(); \
    } \
} while (0)

/* Opaque handlers retain the production call-site protocol and its code size.
 * Only the small literal range needs a resolved-pointer fusion test. */
#define HOT_OPCODE_CALL(target) do { \
    const uint32_t hot_target = (target); \
    if (!checking && __builtin_expect(hot_target < 0x00BC0850u || hot_target > 0x00BC08C0u, 1)) { \
        RECOMP_ICALL(hot_target); \
        RECOMP_FLAGS_IN(); \
    } else { HOT_LITERAL_OR_CHECKED(hot_target); } \
} while (0)

/* Other indirect calls retain normal per-site caching and invalidation. */
#undef RECOMP_RESOLVE
#define RECOMP_RESOLVE(va) RECOMP_SITE_RESOLVE(va)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-label"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
static inline __attribute__((always_inline)) void hot_body_00BD3830(int checking) {
    uint32_t _cf = 0;
    int _df = 1;
    uint32_t _flag_k = FK_NONE;
    uint32_t _flag_a = 0, _flag_b = 0;
    uint32_t _itail_tgt = 0;
    RECOMP_REGS_LOCALS
    RECOMP_ENTER(0x00BD3830u);

L_00BD3830:
    PUSH32(esp, 0xFFFFFFFFu); /* 0x00BD3830: push -1 */
    PUSH32(esp, 0x01664F48u); /* 0x00BD3832: push 0x1664f48 */
    eax = MEM32(FS_BASE + (0)); /* 0x00BD3837: mov eax, dword ptr fs:[0] */
    PUSH32(esp, eax); /* 0x00BD383D: push eax */
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x60u);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    esp = esp - 0x60u; /* 0x00BD383E: sub esp, 0x60 */
    _flag_k = FK_CMP;
    eax = MEM32(0x1D324E0); /* 0x00BD3841: mov eax, dword ptr [0x1d324e0] */
    _flag_a = (uint32_t)((eax ^ esp)); _flag_b = (uint32_t)((eax ^ esp));
    eax = eax ^ esp; /* 0x00BD3846: xor eax, esp */
    _cf = 0;
    _flag_k = FK_TEST;
    MEM32(esp + 0x5C) = eax; /* 0x00BD3848: mov dword ptr [esp + 0x5c], eax */
    PUSH32(esp, ebx); /* 0x00BD384C: push ebx */
    PUSH32(esp, ebp); /* 0x00BD384D: push ebp */
    PUSH32(esp, esi); /* 0x00BD384E: push esi */
    PUSH32(esp, edi); /* 0x00BD384F: push edi */
    eax = MEM32(0x1D324E0); /* 0x00BD3850: mov eax, dword ptr [0x1d324e0] */
    _flag_a = (uint32_t)((eax ^ esp)); _flag_b = (uint32_t)((eax ^ esp));
    eax = eax ^ esp; /* 0x00BD3855: xor eax, esp */
    _cf = 0;
    _flag_k = FK_TEST;
    PUSH32(esp, eax); /* 0x00BD3857: push eax */
    eax = esp + 0x74; /* 0x00BD3858: lea eax, [esp + 0x74] */
    MEM32(FS_BASE + (0)) = eax; /* 0x00BD385C: mov dword ptr fs:[0], eax */
    esi = MEM32(esp + 0x84); /* 0x00BD3862: mov esi, dword ptr [esp + 0x84] */
    eax = MEM32(esi + 0x4); /* 0x00BD3869: mov eax, dword ptr [esi + 4] */
    ebp = MEM32(eax + 0x90); /* 0x00BD386C: mov ebp, dword ptr [eax + 0x90] */
    ebx = MEM32(esp + 0x88); /* 0x00BD3872: mov ebx, dword ptr [esp + 0x88] */
    edi = ecx; /* 0x00BD3879: mov edi, ecx */
    edx = MEM32(edi); /* 0x00BD387B: mov edx, dword ptr [edi] */
    edx = MEM32(edx + 0xF8); /* 0x00BD387D: mov edx, dword ptr [edx + 0xf8] */
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00BD3883: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)(ebp); _flag_b = (uint32_t)(0x20u);
    ebp = ebp & 0x20u; /* 0x00BD3885: and ebp, 0x20 */
    _cf = 0;
    _flag_k = FK_TEST;
    /* cmp MEM32(0x1DBDD78), ecx */ /* 0x00BD3888: cmp dword ptr [0x1dbdd78], ecx */
    _flag_a = (uint32_t)(MEM32(0x1DBDD78)); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    PUSH32(esp, 0); /* 0x00BD388E: push 0 */
    SET_LO8(ecx, (CMP_NE(_flag_a, _flag_b)) ? 1 : 0); /* 0x00BD3890: setne cl */
    MEM32(esp + 0x18) = ebx; /* 0x00BD3893: mov dword ptr [esp + 0x18], ebx */
    MEM32(esp + 0x1C) = ecx; /* 0x00BD3897: mov dword ptr [esp + 0x1c], ecx */
    ecx = MEM32(esi + 0x10); /* 0x00BD389B: mov ecx, dword ptr [esi + 0x10] */
    PUSH32(esp, ecx); /* 0x00BD389E: push ecx */
    PUSH32(esp, eax); /* 0x00BD389F: push eax */
    ecx = edi; /* 0x00BD38A0: mov ecx, edi */
    RECOMP_ICALL(edx); /* 0x00BD38A2: call edx */
    RECOMP_FLAGS_IN();
    /* test eax, eax */ /* 0x00BD38A4: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_NZ(_flag_a, _flag_b)) goto L_00BD391A; /* 0x00BD38A6: jne 0xbd391a */
L_00BD38A8:
    eax = MEM32(esi + 0x4); /* 0x00BD38A8: mov eax, dword ptr [esi + 4] */
    /* cmp MEM32(eax + 0x4), 0xFFFFFFFFu */ /* 0x00BD38AB: cmp dword ptr [eax + 4], -1 */
    _flag_a = (uint32_t)(MEM32(eax + 0x4)); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00BD38B6; /* 0x00BD38AF: je 0xbd38b6 */
L_00BD38B1:
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(0x2Cu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 0x2Cu; /* 0x00BD38B1: add eax, 0x2c */
    _flag_k = FK_ADD;
    goto L_00BD38C8; /* 0x00BD38B4: jmp 0xbd38c8 */
L_00BD38B6:
    PUSH32(esp, 1); /* 0x00BD38B6: push 1 */
    PUSH32(esp, 1); /* 0x00BD38B8: push 1 */
    PUSH32(esp, 0x01737A90u); /* 0x00BD38BA: push 0x1737a90 */
    ecx = esp + 0x34; /* 0x00BD38BF: lea ecx, [esp + 0x34] */
    RECOMP_CALL(sub_00B81E70); /* 0x00BD38C3: call 0xb81e70 */
    RECOMP_FLAGS_IN();
L_00BD38C8:
    ecx = MEM32(eax); /* 0x00BD38C8: mov ecx, dword ptr [eax] */
    eax = MEM32(eax + 0x4); /* 0x00BD38CA: mov eax, dword ptr [eax + 4] */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(0xFFFFFED4u);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + 0xFFFFFED4u; /* 0x00BD38CD: add ecx, 0xfffffed4 */
    _flag_k = FK_ADD;
    /* cmp ecx, 0x3Fu */ /* 0x00BD38D3: cmp ecx, 0x3f */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(0x3Fu);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    MEM32(esp + 0x20) = eax; /* 0x00BD38D6: mov dword ptr [esp + 0x20], eax */
    if (CMP_A(_flag_a, _flag_b)) goto L_00BD38F9; /* 0x00BD38DA: ja 0xbd38f9 */
L_00BD38DC:
    ebx = MEM32(edi + 0x18); /* 0x00BD38DC: mov ebx, dword ptr [edi + 0x18] */
    /* test ebx, ebx */ /* 0x00BD38DF: test ebx, ebx */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(ebx);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD38F9; /* 0x00BD38E1: je 0xbd38f9 */
L_00BD38E3:
    eax = 1; /* 0x00BD38E3: mov eax, 1 */
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00BD38E8: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    RECOMP_CALL(sub_01289640); /* 0x00BD38EA: call 0x1289640 */
    RECOMP_FLAGS_IN();
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(MEM32(ebx + 0x20));
    eax = eax & MEM32(ebx + 0x20); /* 0x00BD38EF: and eax, dword ptr [ebx + 0x20] */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(MEM32(ebx + 0x24));
    edx = edx & MEM32(ebx + 0x24); /* 0x00BD38F2: and edx, dword ptr [ebx + 0x24] */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)((eax | edx)); _flag_b = (uint32_t)((eax | edx));
    eax = eax | edx; /* 0x00BD38F5: or eax, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3916; /* 0x00BD38F7: je 0xbd3916 */
L_00BD38F9:
    ecx = MEM32(edi + 0x8); /* 0x00BD38F9: mov ecx, dword ptr [edi + 8] */
    ebx = MEM32(edi + 0xC); /* 0x00BD38FC: mov ebx, dword ptr [edi + 0xc] */
    eax = ecx; /* 0x00BD38FF: mov eax, ecx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(2);
    eax = eax & 2; /* 0x00BD3901: and eax, 2 */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00BD3904: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)((eax | edx)); _flag_b = (uint32_t)((eax | edx));
    eax = eax | edx; /* 0x00BD3906: or eax, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3993; /* 0x00BD3908: je 0xbd3993 */
L_00BD390E:
    /* test ebp, ebp */ /* 0x00BD390E: test ebp, ebp */
    _flag_a = (uint32_t)(ebp); _flag_b = (uint32_t)(ebp);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD39A0; /* 0x00BD3910: je 0xbd39a0 */
L_00BD3916:
    ebx = MEM32(esp + 0x14); /* 0x00BD3916: mov ebx, dword ptr [esp + 0x14] */
L_00BD391A:
    ecx = MEM32(esi + 0x4); /* 0x00BD391A: mov ecx, dword ptr [esi + 4] */
    RECOMP_CALL(sub_00B778E0); /* 0x00BD391D: call 0xb778e0 */
    RECOMP_FLAGS_IN();
    edi = eax; /* 0x00BD3922: mov edi, eax */
    /* test edi, edi */ /* 0x00BD3924: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3956; /* 0x00BD3926: je 0xbd3956 */
L_00BD3928:
    eax = MEM32(edi + 0x4C); /* 0x00BD3928: mov eax, dword ptr [edi + 0x4c] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(0x00400000u);
    eax = eax & 0x00400000u; /* 0x00BD392B: and eax, 0x400000 */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00BD3930: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)((eax | ecx)); _flag_b = (uint32_t)((eax | ecx));
    eax = eax | ecx; /* 0x00BD3932: or eax, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3943; /* 0x00BD3934: je 0xbd3943 */
L_00BD3936:
    edx = MEM32(edi); /* 0x00BD3936: mov edx, dword ptr [edi] */
    eax = MEM32(edx + 0x158); /* 0x00BD3938: mov eax, dword ptr [edx + 0x158] */
    PUSH32(esp, ebx); /* 0x00BD393E: push ebx */
    ecx = edi; /* 0x00BD393F: mov ecx, edi */
    RECOMP_ICALL(eax); /* 0x00BD3941: call eax */
    RECOMP_FLAGS_IN();
L_00BD3943:
    ecx = MEM32(edi + 0x48); /* 0x00BD3943: mov ecx, dword ptr [edi + 0x48] */
    ecx = (uint32_t)((int32_t)ecx * (int32_t)MEM32(edi + 0x44)); /* 0x00BD3946: imul ecx, dword ptr [edi + 0x44] */
    PUSH32(esp, ecx); /* 0x00BD394A: push ecx */
    PUSH32(esp, 0); /* 0x00BD394B: push 0 */
    PUSH32(esp, ebx); /* 0x00BD394D: push ebx */
    RECOMP_CALL(sub_01288FD4); /* 0x00BD394E: call 0x1288fd4 */
    RECOMP_FLAGS_IN();
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0xCu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 0xCu; /* 0x00BD3953: add esp, 0xc */
    _flag_k = FK_ADD;
L_00BD3956:
    /* cmp MEM32(esp + 0x18), 0 */ /* 0x00BD3956: cmp dword ptr [esp + 0x18], 0 */
    _flag_a = (uint32_t)(MEM32(esp + 0x18)); _flag_b = (uint32_t)(0);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_NE(_flag_a, _flag_b)) goto L_00BD3972; /* 0x00BD395B: jne 0xbd3972 */
L_00BD395D:
    edx = MEM32(esi + 0x4); /* 0x00BD395D: mov edx, dword ptr [esi + 4] */
    /* cmp edx, MEM32(0x1DBDD78) */ /* 0x00BD3960: cmp edx, dword ptr [0x1dbdd78] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(MEM32(0x1DBDD78));
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_NE(_flag_a, _flag_b)) goto L_00BD3972; /* 0x00BD3966: jne 0xbd3972 */
L_00BD3968:
    MEM32(0x1DBDD78) = 0; /* 0x00BD3968: mov dword ptr [0x1dbdd78], 0 */
L_00BD3972:
    ecx = MEM32(esp + 0x74); /* 0x00BD3972: mov ecx, dword ptr [esp + 0x74] */
    MEM32(FS_BASE + (0)) = ecx; /* 0x00BD3976: mov dword ptr fs:[0], ecx */
    ecx = POP32_VAL(esp); /* 0x00BD397D: pop ecx */
    edi = POP32_VAL(esp); /* 0x00BD397E: pop edi */
    esi = POP32_VAL(esp); /* 0x00BD397F: pop esi */
    ebp = POP32_VAL(esp); /* 0x00BD3980: pop ebp */
    ebx = POP32_VAL(esp); /* 0x00BD3981: pop ebx */
    ecx = MEM32(esp + 0x5C); /* 0x00BD3982: mov ecx, dword ptr [esp + 0x5c] */
    _flag_a = (uint32_t)((ecx ^ esp)); _flag_b = (uint32_t)((ecx ^ esp));
    ecx = ecx ^ esp; /* 0x00BD3986: xor ecx, esp */
    _cf = 0;
    _flag_k = FK_TEST;
    RECOMP_CALL(sub_01288EF2); /* 0x00BD3988: call 0x1288ef2 */
    RECOMP_FLAGS_IN();
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x6Cu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 0x6Cu; /* 0x00BD398D: add esp, 0x6c */
    _flag_k = FK_ADD;
    RECOMP_FLAGS_OUT(); esp += 12; { RECOMP_REGS_OUT(); return; } /* 0x00BD3990: ret 8 */
L_00BD3993:
    /* test ebp, ebp */ /* 0x00BD3993: test ebp, ebp */
    _flag_a = (uint32_t)(ebp); _flag_b = (uint32_t)(ebp);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD39A0; /* 0x00BD3995: je 0xbd39a0 */
L_00BD3997:
    _flag_a = (uint32_t)((ecx | 2)); _flag_b = (uint32_t)((ecx | 2));
    ecx = ecx | 2; /* 0x00BD3997: or ecx, 2 */
    _cf = 0;
    _flag_k = FK_TEST;
    MEM32(edi + 0x8) = ecx; /* 0x00BD399A: mov dword ptr [edi + 8], ecx */
    MEM32(edi + 0xC) = ebx; /* 0x00BD399D: mov dword ptr [edi + 0xc], ebx */
L_00BD39A0:
    eax = MEM32(0x1DEA74C); /* 0x00BD39A0: mov eax, dword ptr [0x1dea74c] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 1; /* 0x00BD39A5: add eax, 1 */
    _flag_k = FK_ADD;
    /* cmp eax, 0xFAu */ /* 0x00BD39A8: cmp eax, 0xfa */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(0xFAu);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    MEM32(0x1DEA74C) = eax; /* 0x00BD39AD: mov dword ptr [0x1dea74c], eax */
    if (CMP_LE(_flag_a, _flag_b)) goto L_00BD3A31; /* 0x00BD39B2: jle 0xbd3a31 */
L_00BD39B4:
    ecx = MEM32(0x1DB44D8); /* 0x00BD39B4: mov ecx, dword ptr [0x1db44d8] */
    /* test ecx, ecx */ /* 0x00BD39BA: test ecx, ecx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ecx);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD39D5; /* 0x00BD39BC: je 0xbd39d5 */
L_00BD39BE:
    edx = MEM32(ecx); /* 0x00BD39BE: mov edx, dword ptr [ecx] */
    eax = MEM32(edx + 0x18); /* 0x00BD39C0: mov eax, dword ptr [edx + 0x18] */
    RECOMP_ICALL(eax); /* 0x00BD39C3: call eax */
    RECOMP_FLAGS_IN();
    /* test eax, eax */ /* 0x00BD39C5: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD39D5; /* 0x00BD39C7: je 0xbd39d5 */
L_00BD39C9:
    MEM32(0x1DEA74C) = 0; /* 0x00BD39C9: mov dword ptr [0x1dea74c], 0 */
    goto L_00BD3A31; /* 0x00BD39D3: jmp 0xbd3a31 */
L_00BD39D5:
    ecx = esp + 0x1C; /* 0x00BD39D5: lea ecx, [esp + 0x1c] */
    PUSH32(esp, ecx); /* 0x00BD39D9: push ecx */
    ecx = esi; /* 0x00BD39DA: mov ecx, esi */
    RECOMP_CALL(sub_00BD0AC0); /* 0x00BD39DC: call 0xbd0ac0 */
    RECOMP_FLAGS_IN();
    /* cmp MEM32(eax + 0x4), 0 */ /* 0x00BD39E1: cmp dword ptr [eax + 4], 0 */
    _flag_a = (uint32_t)(MEM32(eax + 0x4)); _flag_b = (uint32_t)(0);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    MEM32(esp + 0x7C) = 0; /* 0x00BD39E5: mov dword ptr [esp + 0x7c], 0 */
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00BD39F3; /* 0x00BD39ED: je 0xbd39f3 */
L_00BD39EF:
    eax = MEM32(eax); /* 0x00BD39EF: mov eax, dword ptr [eax] */
    goto L_00BD39F8; /* 0x00BD39F1: jmp 0xbd39f8 */
L_00BD39F3:
    eax = 0x0173421Cu; /* 0x00BD39F3: mov eax, 0x173421c */
L_00BD39F8:
    edx = MEM32(0x1D13040); /* 0x00BD39F8: mov edx, dword ptr [0x1d13040] */
    PUSH32(esp, eax); /* 0x00BD39FE: push eax */
    PUSH32(esp, edx); /* 0x00BD39FF: push edx */
    RECOMP_CALL(sub_00B54280); /* 0x00BD3A00: call 0xb54280 */
    RECOMP_FLAGS_IN();
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(8);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 8; /* 0x00BD3A05: add esp, 8 */
    _flag_k = FK_ADD;
    ecx = esp + 0x1C; /* 0x00BD3A08: lea ecx, [esp + 0x1c] */
    MEM32(esp + 0x7C) = 0xFFFFFFFFu; /* 0x00BD3A0C: mov dword ptr [esp + 0x7c], 0xffffffff */
    RECOMP_CALL(sub_00404A00); /* 0x00BD3A14: call 0x404a00 */
    RECOMP_FLAGS_IN();
    PUSH32(esp, 0xFAu); /* 0x00BD3A19: push 0xfa */
    PUSH32(esp, 0x01985A58u); /* 0x00BD3A1E: push 0x1985a58 */
    PUSH32(esp, 0x2F9u); /* 0x00BD3A23: push 0x2f9 */
    PUSH32(esp, esi); /* 0x00BD3A28: push esi */
    RECOMP_CALL(sub_00B541F0); /* 0x00BD3A29: call 0xb541f0 */
    RECOMP_FLAGS_IN();
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x10u);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 0x10u; /* 0x00BD3A2E: add esp, 0x10 */
    _flag_k = FK_ADD;
L_00BD3A31:
    eax = MEM32(esi + 0xC); /* 0x00BD3A31: mov eax, dword ptr [esi + 0xc] */
    /* cmp MEM8(eax), 4 */ /* 0x00BD3A34: cmp byte ptr [eax], 4 */
    _flag_a = (uint32_t)(MEM8(eax)) << 24; _flag_b = (uint32_t)(4) << 24;
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_NARROW(FK_CMP, 24);
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00BD3A66; /* 0x00BD3A37: je 0xbd3a66 */
L_00BD3A39:
    esp = esp; /* 0x00BD3A39: lea esp, [esp] */
L_00BD3A40:
    eax = MEM32(esi + 0xC); /* 0x00BD3A40: mov eax, dword ptr [esi + 0xc] */
    edx = (uint32_t)MEM8(eax); /* 0x00BD3A43: movzx edx, byte ptr [eax] */
    ecx = esp + 0x30; /* 0x00BD3A46: lea ecx, [esp + 0x30] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 1; /* 0x00BD3A4A: add eax, 1 */
    _flag_k = FK_ADD;
    PUSH32(esp, ecx); /* 0x00BD3A4D: push ecx */
    ecx = MEM32(esi + 0x8); /* 0x00BD3A4E: mov ecx, dword ptr [esi + 8] */
    MEM32(esi + 0xC) = eax; /* 0x00BD3A51: mov dword ptr [esi + 0xc], eax */
    edx = MEM32(edx * 4 + 0x1DE6740); /* 0x00BD3A54: mov edx, dword ptr [edx*4 + 0x1de6740] */
    PUSH32(esp, esi); /* 0x00BD3A5B: push esi */
    HOT_OPCODE_CALL(edx); /* 0x00BD3A5C: call edx */
    eax = MEM32(esi + 0xC); /* 0x00BD3A5E: mov eax, dword ptr [esi + 0xc] */
    /* cmp MEM8(eax), 4 */ /* 0x00BD3A61: cmp byte ptr [eax], 4 */
    _flag_a = (uint32_t)(MEM8(eax)) << 24; _flag_b = (uint32_t)(4) << 24;
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_NARROW(FK_CMP, 24);
    RECOMP_BACKEDGE();
    if (CMP_NE(_flag_a, _flag_b)) goto L_00BD3A40; /* 0x00BD3A64: jne 0xbd3a40 */
L_00BD3A66:
    _flag_a = (uint32_t)(MEM32(esi + 0xC)); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    MEM32(esi + 0xC) = MEM32(esi + 0xC) + 1; /* 0x00BD3A66: add dword ptr [esi + 0xc], 1 */
    _flag_k = FK_ADD;
    eax = MEM32(esi + 0xC); /* 0x00BD3A6A: mov eax, dword ptr [esi + 0xc] */
    edx = (uint32_t)MEM8(eax); /* 0x00BD3A6D: movzx edx, byte ptr [eax] */
    ebx = MEM32(esp + 0x14); /* 0x00BD3A70: mov ebx, dword ptr [esp + 0x14] */
    ecx = MEM32(esi + 0x8); /* 0x00BD3A74: mov ecx, dword ptr [esi + 8] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 1; /* 0x00BD3A77: add eax, 1 */
    _flag_k = FK_ADD;
    PUSH32(esp, ebx); /* 0x00BD3A7A: push ebx */
    MEM32(esi + 0xC) = eax; /* 0x00BD3A7B: mov dword ptr [esi + 0xc], eax */
    edx = MEM32(edx * 4 + 0x1DE6740); /* 0x00BD3A7E: mov edx, dword ptr [edx*4 + 0x1de6740] */
    PUSH32(esp, esi); /* 0x00BD3A85: push esi */
    HOT_OPCODE_CALL(edx); /* 0x00BD3A86: call edx */
    eax = MEM32(esi + 0xC); /* 0x00BD3A88: mov eax, dword ptr [esi + 0xc] */
    /* cmp MEM8(eax), 0x41u */ /* 0x00BD3A8B: cmp byte ptr [eax], 0x41 */
    _flag_a = (uint32_t)(MEM8(eax)) << 24; _flag_b = (uint32_t)(0x41u) << 24;
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_NARROW(FK_CMP, 24);
    if (CMP_NE(_flag_a, _flag_b)) goto L_00BD3AA1; /* 0x00BD3A8E: jne 0xbd3aa1 */
L_00BD3A90:
    ecx = MEM32(esi + 0x8); /* 0x00BD3A90: mov ecx, dword ptr [esi + 8] */
    PUSH32(esp, ebx); /* 0x00BD3A93: push ebx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 1; /* 0x00BD3A94: add eax, 1 */
    _flag_k = FK_ADD;
    PUSH32(esp, esi); /* 0x00BD3A97: push esi */
    MEM32(esi + 0xC) = eax; /* 0x00BD3A98: mov dword ptr [esi + 0xc], eax */
    RECOMP_ICALL(MEM32(0x1DE6844)); /* 0x00BD3A9B: call dword ptr [0x1de6844] */
    RECOMP_FLAGS_IN();
L_00BD3AA1:
    /* test ebp, ebp */ /* 0x00BD3AA1: test ebp, ebp */
    _flag_a = (uint32_t)(ebp); _flag_b = (uint32_t)(ebp);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3AAF; /* 0x00BD3AA3: je 0xbd3aaf */
L_00BD3AA5:
    eax = MEM32(edi + 0xC); /* 0x00BD3AA5: mov eax, dword ptr [edi + 0xc] */
    _flag_a = (uint32_t)(MEM32(edi + 0x8)); _flag_b = (uint32_t)(0xFFFFFFFDu);
    MEM32(edi + 0x8) = MEM32(edi + 0x8) & 0xFFFFFFFDu; /* 0x00BD3AA8: and dword ptr [edi + 8], 0xfffffffd */
    _cf = 0;
    _flag_k = FK_TEST;
    MEM32(edi + 0xC) = eax; /* 0x00BD3AAC: mov dword ptr [edi + 0xc], eax */
L_00BD3AAF:
    _flag_a = (uint32_t)(MEM32(0x1DEA74C)); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    MEM32(0x1DEA74C) = MEM32(0x1DEA74C) - 1; /* 0x00BD3AAF: sub dword ptr [0x1dea74c], 1 */
    _flag_k = FK_CMP;
    RECOMP_BACKEDGE();
    goto L_00BD3956; /* 0x00BD3AB6: jmp 0xbd3956 */
    { RECOMP_REGS_OUT(); return; } /* end of function */
    RECOMP_REGS_OUT();
}

static inline __attribute__((always_inline)) void hot_body_00BD3AC0(int checking) {
    uint32_t _cf = 0;
    int _df = 1;
    uint32_t _flag_k = FK_NONE;
    uint32_t _flag_a = 0, _flag_b = 0;
    uint32_t _itail_tgt = 0;
    RECOMP_REGS_LOCALS
    RECOMP_ENTER(0x00BD3AC0u);

L_00BD3AC0:
    PUSH32(esp, ebp); /* 0x00BD3AC0: push ebp */
    ebp = esp + (-0x404); /* 0x00BD3AC1: lea ebp, [esp - 0x404] */
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x404u);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    esp = esp - 0x404u; /* 0x00BD3AC8: sub esp, 0x404 */
    _flag_k = FK_CMP;
    PUSH32(esp, 0xFFFFFFFFu); /* 0x00BD3ACE: push -1 */
    PUSH32(esp, 0x01664F80u); /* 0x00BD3AD0: push 0x1664f80 */
    eax = MEM32(FS_BASE + (0)); /* 0x00BD3AD5: mov eax, dword ptr fs:[0] */
    PUSH32(esp, eax); /* 0x00BD3ADB: push eax */
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x40u);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    esp = esp - 0x40u; /* 0x00BD3ADC: sub esp, 0x40 */
    _flag_k = FK_CMP;
    eax = MEM32(0x1D324E0); /* 0x00BD3ADF: mov eax, dword ptr [0x1d324e0] */
    _flag_a = (uint32_t)((eax ^ ebp)); _flag_b = (uint32_t)((eax ^ ebp));
    eax = eax ^ ebp; /* 0x00BD3AE4: xor eax, ebp */
    _cf = 0;
    _flag_k = FK_TEST;
    MEM32(ebp + 0x400) = eax; /* 0x00BD3AE6: mov dword ptr [ebp + 0x400], eax */
    PUSH32(esp, ebx); /* 0x00BD3AEC: push ebx */
    PUSH32(esp, esi); /* 0x00BD3AED: push esi */
    PUSH32(esp, edi); /* 0x00BD3AEE: push edi */
    PUSH32(esp, eax); /* 0x00BD3AEF: push eax */
    eax = ebp + (-0xC); /* 0x00BD3AF0: lea eax, [ebp - 0xc] */
    MEM32(FS_BASE + (0)) = eax; /* 0x00BD3AF3: mov dword ptr fs:[0], eax */
    ebx = MEM32(ebp + 0x414); /* 0x00BD3AF9: mov ebx, dword ptr [ebp + 0x414] */
    eax = MEM32(ebp + 0x410); /* 0x00BD3AFF: mov eax, dword ptr [ebp + 0x410] */
    edi = MEM32(ebp + 0x40C); /* 0x00BD3B05: mov edi, dword ptr [ebp + 0x40c] */
    esi = ecx; /* 0x00BD3B0B: mov esi, ecx */
    PUSH32(esp, ebx); /* 0x00BD3B0D: push ebx */
    ecx = ebp + (-0x4C); /* 0x00BD3B0E: lea ecx, [ebp - 0x4c] */
    MEM32(ebp + (-0x10)) = esi; /* 0x00BD3B11: mov dword ptr [ebp - 0x10], esi */
    MEM32(ebp + (-0x18)) = eax; /* 0x00BD3B14: mov dword ptr [ebp - 0x18], eax */
    MEM32(ebp + (-0x40)) = ebx; /* 0x00BD3B17: mov dword ptr [ebp - 0x40], ebx */
    RECOMP_CALL(sub_00BD0A00); /* 0x00BD3B1A: call 0xbd0a00 */
    RECOMP_FLAGS_IN();
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00BD3B1F: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    /* cmp MEM16(ebx + 0x94), LO16(ecx) */ /* 0x00BD3B21: cmp word ptr [ebx + 0x94], cx */
    _flag_a = (uint32_t)(MEM16(ebx + 0x94)) << 16; _flag_b = (uint32_t)(LO16(ecx)) << 16;
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_NARROW(FK_CMP, 16);
    MEM32(ebp + (-0x4)) = ecx; /* 0x00BD3B28: mov dword ptr [ebp - 4], ecx */
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00BD3B41; /* 0x00BD3B2B: je 0xbd3b41 */
L_00BD3B2D:
    ecx = MEM32(ebp + (-0x18)); /* 0x00BD3B2D: mov ecx, dword ptr [ebp - 0x18] */
    edx = MEM32(ebx + 0xAC); /* 0x00BD3B30: mov edx, dword ptr [ebx + 0xac] */
    PUSH32(esp, ecx); /* 0x00BD3B36: push ecx */
    PUSH32(esp, edi); /* 0x00BD3B37: push edi */
    ecx = esi; /* 0x00BD3B38: mov ecx, esi */
    RECOMP_ICALL(edx); /* 0x00BD3B3A: call edx */
    RECOMP_FLAGS_IN();
    goto L_00BD3E70; /* 0x00BD3B3C: jmp 0xbd3e70 */
L_00BD3B41:
    eax = MEM32(ebx + 0x90); /* 0x00BD3B41: mov eax, dword ptr [ebx + 0x90] */
    /* test eax, 0x400u */ /* 0x00BD3B47: test eax, 0x400 */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(0x400u);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3BB0; /* 0x00BD3B4C: je 0xbd3bb0 */
L_00BD3B4E:
    edx = MEM32(esi); /* 0x00BD3B4E: mov edx, dword ptr [esi] */
    edx = MEM32(edx + 0xF8); /* 0x00BD3B50: mov edx, dword ptr [edx + 0xf8] */
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00BD3B56: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    /* cmp MEM32(0x1DBDD78), ecx */ /* 0x00BD3B58: cmp dword ptr [0x1dbdd78], ecx */
    _flag_a = (uint32_t)(MEM32(0x1DBDD78)); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    PUSH32(esp, edi); /* 0x00BD3B5E: push edi */
    SET_LO8(eax, (CMP_NE(_flag_a, _flag_b)) ? 1 : 0); /* 0x00BD3B5F: setne al */
    ecx = esi; /* 0x00BD3B62: mov ecx, esi */
    MEM32(ebp + (-0x10)) = eax; /* 0x00BD3B64: mov dword ptr [ebp - 0x10], eax */
    eax = ebp; /* 0x00BD3B67: lea eax, [ebp] */
    PUSH32(esp, eax); /* 0x00BD3B6A: push eax */
    PUSH32(esp, ebx); /* 0x00BD3B6B: push ebx */
    RECOMP_ICALL(edx); /* 0x00BD3B6C: call edx */
    RECOMP_FLAGS_IN();
    /* test eax, eax */ /* 0x00BD3B6E: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    eax = MEM32(ebp + (-0x18)); /* 0x00BD3B70: mov eax, dword ptr [ebp - 0x18] */
    ecx = esi; /* 0x00BD3B73: mov ecx, esi */
    if (TEST_NZ(_flag_a, _flag_b)) goto L_00BD3B83; /* 0x00BD3B75: jne 0xbd3b83 */
L_00BD3B77:
    edx = MEM32(ebx + 0xAC); /* 0x00BD3B77: mov edx, dword ptr [ebx + 0xac] */
    PUSH32(esp, eax); /* 0x00BD3B7D: push eax */
    PUSH32(esp, edi); /* 0x00BD3B7E: push edi */
    RECOMP_ICALL(edx); /* 0x00BD3B7F: call edx */
    RECOMP_FLAGS_IN();
    goto L_00BD3B8B; /* 0x00BD3B81: jmp 0xbd3b8b */
L_00BD3B83:
    PUSH32(esp, ebx); /* 0x00BD3B83: push ebx */
    PUSH32(esp, eax); /* 0x00BD3B84: push eax */
    PUSH32(esp, edi); /* 0x00BD3B85: push edi */
    RECOMP_CALL(sub_00BCA2E0); /* 0x00BD3B86: call 0xbca2e0 */
    RECOMP_FLAGS_IN();
L_00BD3B8B:
    /* cmp MEM32(ebp + (-0x10)), 0 */ /* 0x00BD3B8B: cmp dword ptr [ebp - 0x10], 0 */
    _flag_a = (uint32_t)(MEM32(ebp + (-0x10))); _flag_b = (uint32_t)(0);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_NE(_flag_a, _flag_b)) goto L_00BD3E70; /* 0x00BD3B8F: jne 0xbd3e70 */
L_00BD3B95:
    /* cmp ebx, MEM32(0x1DBDD78) */ /* 0x00BD3B95: cmp ebx, dword ptr [0x1dbdd78] */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(MEM32(0x1DBDD78));
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_NE(_flag_a, _flag_b)) goto L_00BD3E70; /* 0x00BD3B9B: jne 0xbd3e70 */
L_00BD3BA1:
    MEM32(0x1DBDD78) = 0; /* 0x00BD3BA1: mov dword ptr [0x1dbdd78], 0 */
    goto L_00BD3E70; /* 0x00BD3BAB: jmp 0xbd3e70 */
L_00BD3BB0:
    /* test LO8(eax), 2 */ /* 0x00BD3BB0: test al, 2 */
    _flag_a = (uint32_t)(LO8(eax)) << 24; _flag_b = (uint32_t)(2) << 24;
    _cf = 0;
    _flag_k = FK_NARROW(FK_TEST, 24);
    if (TEST_NZ(_flag_a, _flag_b)) goto L_00BD3BC6; /* 0x00BD3BB2: jne 0xbd3bc6 */
L_00BD3BB4:
    ecx = MEM32(ebp + (-0x18)); /* 0x00BD3BB4: mov ecx, dword ptr [ebp - 0x18] */
    PUSH32(esp, ebx); /* 0x00BD3BB7: push ebx */
    PUSH32(esp, ecx); /* 0x00BD3BB8: push ecx */
    PUSH32(esp, edi); /* 0x00BD3BB9: push edi */
    ecx = esi; /* 0x00BD3BBA: mov ecx, esi */
    RECOMP_CALL(sub_00BCA2E0); /* 0x00BD3BBC: call 0xbca2e0 */
    RECOMP_FLAGS_IN();
    goto L_00BD3E70; /* 0x00BD3BC1: jmp 0xbd3e70 */
L_00BD3BC6:
    eax = MEM32(ebx + 0x50); /* 0x00BD3BC6: mov eax, dword ptr [ebx + 0x50] */
    /* cmp eax, ecx */ /* 0x00BD3BC9: cmp eax, ecx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_NE(_flag_a, _flag_b)) goto L_00BD3BD2; /* 0x00BD3BCB: jne 0xbd3bd2 */
L_00BD3BCD:
    MEM32(ebp + (-0x14)) = ecx; /* 0x00BD3BCD: mov dword ptr [ebp - 0x14], ecx */
    goto L_00BD3BE0; /* 0x00BD3BD0: jmp 0xbd3be0 */
L_00BD3BD2:
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(7);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 7; /* 0x00BD3BD2: add eax, 7 */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(0xFFFFFFF8u);
    eax = eax & 0xFFFFFFF8u; /* 0x00BD3BD5: and eax, 0xfffffff8 */
    _cf = 0;
    _flag_k = FK_TEST;
    RECOMP_CALL(sub_01289660); /* 0x00BD3BD8: call 0x1289660 */
    RECOMP_FLAGS_IN();
    MEM32(ebp + (-0x14)) = esp; /* 0x00BD3BDD: mov dword ptr [ebp - 0x14], esp */
L_00BD3BE0:
    eax = MEM32(ebx + 0x50); /* 0x00BD3BE0: mov eax, dword ptr [ebx + 0x50] */
    edx = MEM32(ebp + (-0x14)); /* 0x00BD3BE3: mov edx, dword ptr [ebp - 0x14] */
    PUSH32(esp, eax); /* 0x00BD3BE6: push eax */
    PUSH32(esp, 0); /* 0x00BD3BE7: push 0 */
    PUSH32(esp, edx); /* 0x00BD3BE9: push edx */
    RECOMP_CALL(sub_01288FD4); /* 0x00BD3BEA: call 0x1288fd4 */
    RECOMP_FLAGS_IN();
    eax = MEM32(ebx + 0x54); /* 0x00BD3BEF: mov eax, dword ptr [ebx + 0x54] */
    ecx = MEM32(ebp + (-0x14)); /* 0x00BD3BF2: mov ecx, dword ptr [ebp - 0x14] */
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0xCu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 0xCu; /* 0x00BD3BF5: add esp, 0xc */
    _flag_k = FK_ADD;
    MEM32(ebp + (-0x3C)) = 0x0176D0BCu; /* 0x00BD3BF8: mov dword ptr [ebp - 0x3c], 0x176d0bc */
    MEM32(ebp + (-0x38)) = ebx; /* 0x00BD3BFF: mov dword ptr [ebp - 0x38], ebx */
    MEM32(ebp + (-0x34)) = esi; /* 0x00BD3C02: mov dword ptr [ebp - 0x34], esi */
    MEM32(ebp + (-0x30)) = eax; /* 0x00BD3C05: mov dword ptr [ebp - 0x30], eax */
    MEM32(ebp + (-0x2C)) = ecx; /* 0x00BD3C08: mov dword ptr [ebp - 0x2c], ecx */
    MEM32(ebp + (-0x28)) = edi; /* 0x00BD3C0B: mov dword ptr [ebp - 0x28], edi */
    MEM32(ebp + (-0x24)) = 0; /* 0x00BD3C0E: mov dword ptr [ebp - 0x24], 0 */
    eax = MEM32(edi + 0xC); /* 0x00BD3C15: mov eax, dword ptr [edi + 0xc] */
    /* cmp MEM8(eax), 0x16u */ /* 0x00BD3C18: cmp byte ptr [eax], 0x16 */
    _flag_a = (uint32_t)(MEM8(eax)) << 24; _flag_b = (uint32_t)(0x16u) << 24;
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_NARROW(FK_CMP, 24);
    esi = MEM32(ebx + 0x4C); /* 0x00BD3C1B: mov esi, dword ptr [ebx + 0x4c] */
    edx = ebp + (-0x24); /* 0x00BD3C1E: lea edx, [ebp - 0x24] */
    MEM8(ebp + (-0x4)) = (uint8_t)(1); /* 0x00BD3C21: mov byte ptr [ebp - 4], 1 */
    MEM32(ebp + (-0x1C)) = edx; /* 0x00BD3C25: mov dword ptr [ebp - 0x1c], edx */
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00BD3D57; /* 0x00BD3C28: je 0xbd3d57 */
L_00BD3C2E:
    _flag_a = (uint32_t)(MEM32(0x1DAC47C)); _flag_b = (uint32_t)(0xFFFFFFFDu);
    MEM32(0x1DAC47C) = MEM32(0x1DAC47C) & 0xFFFFFFFDu; /* 0x00BD3C2E: and dword ptr [0x1dac47c], 0xfffffffd */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ebx = 0; /* 0x00BD3C35: xor ebx, ebx */
    _cf = 0;
    _flag_k = FK_TEST;
    MEM32(0x1DAC474) = ebx; /* 0x00BD3C37: mov dword ptr [0x1dac474], ebx */
    MEM32(0x1DAC478) = ebx; /* 0x00BD3C3D: mov dword ptr [0x1dac478], ebx */
    eax = MEM32(esi + 0x4C); /* 0x00BD3C43: mov eax, dword ptr [esi + 0x4c] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(0x100u);
    eax = eax & 0x100u; /* 0x00BD3C46: and eax, 0x100 */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00BD3C4B: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)((eax | ecx)); _flag_b = (uint32_t)((eax | ecx));
    eax = eax | ecx; /* 0x00BD3C4D: or eax, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    eax = MEM32(edi + 0xC); /* 0x00BD3C4F: mov eax, dword ptr [edi + 0xc] */
    ecx = MEM32(edi + 0x8); /* 0x00BD3C52: mov ecx, dword ptr [edi + 8] */
    edx = (uint32_t)MEM8(eax); /* 0x00BD3C55: movzx edx, byte ptr [eax] */
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3CE5; /* 0x00BD3C58: je 0xbd3ce5 */
L_00BD3C5E:
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 1; /* 0x00BD3C5E: add eax, 1 */
    _flag_k = FK_ADD;
    PUSH32(esp, ebx); /* 0x00BD3C61: push ebx */
    MEM32(edi + 0xC) = eax; /* 0x00BD3C62: mov dword ptr [edi + 0xc], eax */
    edx = MEM32(edx * 4 + 0x1DE6740); /* 0x00BD3C65: mov edx, dword ptr [edx*4 + 0x1de6740] */
    PUSH32(esp, edi); /* 0x00BD3C6C: push edi */
    HOT_OPCODE_CALL(edx); /* 0x00BD3C6D: call edx */
    eax = ebx + 0x10; /* 0x00BD3C6F: lea eax, [ebx + 0x10] */
    RECOMP_CALL(sub_01289150); /* 0x00BD3C72: call 0x1289150 */
    RECOMP_FLAGS_IN();
    ecx = MEM32(0x1DAC474); /* 0x00BD3C77: mov ecx, dword ptr [0x1dac474] */
    /* cmp ecx, ebx */ /* 0x00BD3C7D: cmp ecx, ebx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    eax = esp; /* 0x00BD3C7F: mov eax, esp */
    if (CMP_NE(_flag_a, _flag_b)) goto L_00BD3C89; /* 0x00BD3C81: jne 0xbd3c89 */
L_00BD3C83:
    ecx = MEM32(esi + 0x64); /* 0x00BD3C83: mov ecx, dword ptr [esi + 0x64] */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(MEM32(ebp + (-0x14)));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + MEM32(ebp + (-0x14)); /* 0x00BD3C86: add ecx, dword ptr [ebp - 0x14] */
    _flag_k = FK_ADD;
L_00BD3C89:
    edx = MEM32(ebp + (-0x1C)); /* 0x00BD3C89: mov edx, dword ptr [ebp - 0x1c] */
    MEM32(eax + 0x4) = ecx; /* 0x00BD3C8C: mov dword ptr [eax + 4], ecx */
    MEM32(eax) = esi; /* 0x00BD3C8F: mov dword ptr [eax], esi */
    ebx = ecx; /* 0x00BD3C91: mov ebx, ecx */
    ecx = MEM32(edx); /* 0x00BD3C93: mov ecx, dword ptr [edx] */
    /* test ecx, ecx */ /* 0x00BD3C95: test ecx, ecx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ecx);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3CA6; /* 0x00BD3C97: je 0xbd3ca6 */
L_00BD3C99:
    MEM32(ecx + 0x8) = eax; /* 0x00BD3C99: mov dword ptr [ecx + 8], eax */
    eax = MEM32(edx); /* 0x00BD3C9C: mov eax, dword ptr [edx] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(8);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 8; /* 0x00BD3C9E: add eax, 8 */
    _flag_k = FK_ADD;
    MEM32(ebp + (-0x1C)) = eax; /* 0x00BD3CA1: mov dword ptr [ebp - 0x1c], eax */
    goto L_00BD3CA8; /* 0x00BD3CA4: jmp 0xbd3ca8 */
L_00BD3CA6:
    MEM32(edx) = eax; /* 0x00BD3CA6: mov dword ptr [edx], eax */
L_00BD3CA8:
    /* cmp MEM32(0x1DAC478), 0 */ /* 0x00BD3CA8: cmp dword ptr [0x1dac478], 0 */
    _flag_a = (uint32_t)(MEM32(0x1DAC478)); _flag_b = (uint32_t)(0);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00BD3CFC; /* 0x00BD3CAF: je 0xbd3cfc */
L_00BD3CB1:
    ecx = MEM32(0x1DAC46C); /* 0x00BD3CB1: mov ecx, dword ptr [0x1dac46c] */
    /* test ecx, ecx */ /* 0x00BD3CB7: test ecx, ecx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ecx);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3CFC; /* 0x00BD3CB9: je 0xbd3cfc */
L_00BD3CBB:
    eax = MEM32(ecx + 0x4C); /* 0x00BD3CBB: mov eax, dword ptr [ecx + 0x4c] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(0x20u);
    eax = eax & 0x20u; /* 0x00BD3CBE: and eax, 0x20 */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00BD3CC1: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)((eax | edx)); _flag_b = (uint32_t)((eax | edx));
    eax = eax | edx; /* 0x00BD3CC3: or eax, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3CFC; /* 0x00BD3CC5: je 0xbd3cfc */
L_00BD3CC7:
    eax = MEM32(esi + 0x4C); /* 0x00BD3CC7: mov eax, dword ptr [esi + 0x4c] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(2);
    eax = eax & 2; /* 0x00BD3CCA: and eax, 2 */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)((eax | edx)); _flag_b = (uint32_t)((eax | edx));
    eax = eax | edx; /* 0x00BD3CCD: or eax, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_NZ(_flag_a, _flag_b)) goto L_00BD3CFC; /* 0x00BD3CCF: jne 0xbd3cfc */
L_00BD3CD1:
    eax = MEM32(0x1DAC478); /* 0x00BD3CD1: mov eax, dword ptr [0x1dac478] */
    edx = MEM32(eax); /* 0x00BD3CD6: mov edx, dword ptr [eax] */
    PUSH32(esp, ecx); /* 0x00BD3CD8: push ecx */
    ecx = eax; /* 0x00BD3CD9: mov ecx, eax */
    eax = MEM32(edx + 0xB0); /* 0x00BD3CDB: mov eax, dword ptr [edx + 0xb0] */
    RECOMP_ICALL(eax); /* 0x00BD3CE1: call eax */
    RECOMP_FLAGS_IN();
    goto L_00BD3CFC; /* 0x00BD3CE3: jmp 0xbd3cfc */
L_00BD3CE5:
    ebx = MEM32(esi + 0x64); /* 0x00BD3CE5: mov ebx, dword ptr [esi + 0x64] */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(MEM32(ebp + (-0x2C)));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ebx = ebx + MEM32(ebp + (-0x2C)); /* 0x00BD3CE8: add ebx, dword ptr [ebp - 0x2c] */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 1; /* 0x00BD3CEB: add eax, 1 */
    _flag_k = FK_ADD;
    PUSH32(esp, ebx); /* 0x00BD3CEE: push ebx */
    MEM32(edi + 0xC) = eax; /* 0x00BD3CEF: mov dword ptr [edi + 0xc], eax */
    edx = MEM32(edx * 4 + 0x1DE6740); /* 0x00BD3CF2: mov edx, dword ptr [edx*4 + 0x1de6740] */
    PUSH32(esp, edi); /* 0x00BD3CF9: push edi */
    HOT_OPCODE_CALL(edx); /* 0x00BD3CFA: call edx */
L_00BD3CFC:
    eax = MEM32(esi + 0x4C); /* 0x00BD3CFC: mov eax, dword ptr [esi + 0x4c] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(0x10u);
    eax = eax & 0x10u; /* 0x00BD3CFF: and eax, 0x10 */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00BD3D02: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)((eax | ecx)); _flag_b = (uint32_t)((eax | ecx));
    eax = eax | ecx; /* 0x00BD3D04: or eax, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3D45; /* 0x00BD3D06: je 0xbd3d45 */
L_00BD3D08:
    /* test MEM8(0x1DAC47C), 2 */ /* 0x00BD3D08: test byte ptr [0x1dac47c], 2 */
    _flag_a = (uint32_t)(MEM8(0x1DAC47C)) << 24; _flag_b = (uint32_t)(2) << 24;
    _cf = 0;
    _flag_k = FK_NARROW(FK_TEST, 24);
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3D28; /* 0x00BD3D0F: je 0xbd3d28 */
L_00BD3D11:
    eax = MEM32(esi + 0x34); /* 0x00BD3D11: mov eax, dword ptr [esi + 0x34] */
    /* test MEM32(eax + 0xBC), 0x00100000u */ /* 0x00BD3D14: test dword ptr [eax + 0xbc], 0x100000 */
    _flag_a = (uint32_t)(MEM32(eax + 0xBC)); _flag_b = (uint32_t)(0x00100000u);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3D28; /* 0x00BD3D1E: je 0xbd3d28 */
L_00BD3D20:
    PUSH32(esp, ebx); /* 0x00BD3D20: push ebx */
    ecx = esi; /* 0x00BD3D21: mov ecx, esi */
    RECOMP_CALL(sub_00BD7BF0); /* 0x00BD3D23: call 0xbd7bf0 */
    RECOMP_FLAGS_IN();
L_00BD3D28:
    eax = MEM32(ebp + (-0x30)); /* 0x00BD3D28: mov eax, dword ptr [ebp - 0x30] */
    edx = (uint32_t)MEM8(eax); /* 0x00BD3D2B: movzx edx, byte ptr [eax] */
    ecx = MEM32(ebp + (-0x10)); /* 0x00BD3D2E: mov ecx, dword ptr [ebp - 0x10] */
    edx = MEM32(edx * 4 + 0x1DE6740); /* 0x00BD3D31: mov edx, dword ptr [edx*4 + 0x1de6740] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 1; /* 0x00BD3D38: add eax, 1 */
    _flag_k = FK_ADD;
    MEM32(ebp + (-0x30)) = eax; /* 0x00BD3D3B: mov dword ptr [ebp - 0x30], eax */
    PUSH32(esp, ebx); /* 0x00BD3D3E: push ebx */
    eax = ebp + (-0x3C); /* 0x00BD3D3F: lea eax, [ebp - 0x3c] */
    PUSH32(esp, eax); /* 0x00BD3D42: push eax */
    HOT_OPCODE_CALL(edx); /* 0x00BD3D43: call edx */
L_00BD3D45:
    eax = MEM32(edi + 0xC); /* 0x00BD3D45: mov eax, dword ptr [edi + 0xc] */
    /* cmp MEM8(eax), 0x16u */ /* 0x00BD3D48: cmp byte ptr [eax], 0x16 */
    _flag_a = (uint32_t)(MEM8(eax)) << 24; _flag_b = (uint32_t)(0x16u) << 24;
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_NARROW(FK_CMP, 24);
    esi = MEM32(esi + 0x40); /* 0x00BD3D4B: mov esi, dword ptr [esi + 0x40] */
    RECOMP_BACKEDGE();
    if (CMP_NE(_flag_a, _flag_b)) goto L_00BD3C2E; /* 0x00BD3D4E: jne 0xbd3c2e */
L_00BD3D54:
    ebx = MEM32(ebp + (-0x40)); /* 0x00BD3D54: mov ebx, dword ptr [ebp - 0x40] */
L_00BD3D57:
    _flag_a = (uint32_t)(MEM32(edi + 0xC)); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    MEM32(edi + 0xC) = MEM32(edi + 0xC) + 1; /* 0x00BD3D57: add dword ptr [edi + 0xc], 1 */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00BD3D5B: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3DD8; /* 0x00BD3D5D: je 0xbd3dd8 */
L_00BD3D5F:
    eax = MEM32(esi + 0x4C); /* 0x00BD3D5F: mov eax, dword ptr [esi + 0x4c] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(0x10u);
    eax = eax & 0x10u; /* 0x00BD3D62: and eax, 0x10 */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00BD3D65: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)((eax | ecx)); _flag_b = (uint32_t)((eax | ecx));
    eax = eax | ecx; /* 0x00BD3D67: or eax, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3DD8; /* 0x00BD3D69: je 0xbd3dd8 */
L_00BD3D6B:
    MEM32(0x1DAC474) = ecx; /* 0x00BD3D6B: mov dword ptr [0x1dac474], ecx */
    MEM32(0x1DAC478) = ecx; /* 0x00BD3D71: mov dword ptr [0x1dac478], ecx */
    eax = MEM32(esi + 0x4C); /* 0x00BD3D77: mov eax, dword ptr [esi + 0x4c] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(0x100u);
    eax = eax & 0x100u; /* 0x00BD3D7A: and eax, 0x100 */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)((eax | ecx)); _flag_b = (uint32_t)((eax | ecx));
    eax = eax | ecx; /* 0x00BD3D7F: or eax, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3DB0; /* 0x00BD3D81: je 0xbd3db0 */
L_00BD3D83:
    eax = ecx + 0x10; /* 0x00BD3D83: lea eax, [ecx + 0x10] */
    RECOMP_CALL(sub_01289150); /* 0x00BD3D86: call 0x1289150 */
    RECOMP_FLAGS_IN();
    ecx = MEM32(esi + 0x64); /* 0x00BD3D8B: mov ecx, dword ptr [esi + 0x64] */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(MEM32(ebp + (-0x14)));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + MEM32(ebp + (-0x14)); /* 0x00BD3D8E: add ecx, dword ptr [ebp - 0x14] */
    _flag_k = FK_ADD;
    edx = MEM32(ebp + (-0x1C)); /* 0x00BD3D91: mov edx, dword ptr [ebp - 0x1c] */
    eax = esp; /* 0x00BD3D94: mov eax, esp */
    MEM32(eax + 0x4) = ecx; /* 0x00BD3D96: mov dword ptr [eax + 4], ecx */
    MEM32(eax) = esi; /* 0x00BD3D99: mov dword ptr [eax], esi */
    ecx = MEM32(edx); /* 0x00BD3D9B: mov ecx, dword ptr [edx] */
    /* test ecx, ecx */ /* 0x00BD3D9D: test ecx, ecx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ecx);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3DAE; /* 0x00BD3D9F: je 0xbd3dae */
L_00BD3DA1:
    MEM32(ecx + 0x8) = eax; /* 0x00BD3DA1: mov dword ptr [ecx + 8], eax */
    edx = MEM32(edx); /* 0x00BD3DA4: mov edx, dword ptr [edx] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(8);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + 8; /* 0x00BD3DA6: add edx, 8 */
    _flag_k = FK_ADD;
    MEM32(ebp + (-0x1C)) = edx; /* 0x00BD3DA9: mov dword ptr [ebp - 0x1c], edx */
    goto L_00BD3DB0; /* 0x00BD3DAC: jmp 0xbd3db0 */
L_00BD3DAE:
    MEM32(edx) = eax; /* 0x00BD3DAE: mov dword ptr [edx], eax */
L_00BD3DB0:
    eax = MEM32(esi + 0x64); /* 0x00BD3DB0: mov eax, dword ptr [esi + 0x64] */
    ecx = MEM32(ebp + (-0x30)); /* 0x00BD3DB3: mov ecx, dword ptr [ebp - 0x30] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(MEM32(ebp + (-0x14)));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + MEM32(ebp + (-0x14)); /* 0x00BD3DB6: add eax, dword ptr [ebp - 0x14] */
    _flag_k = FK_ADD;
    edx = (uint32_t)MEM8(ecx); /* 0x00BD3DB9: movzx edx, byte ptr [ecx] */
    ecx = MEM32(ebp + (-0x10)); /* 0x00BD3DBC: mov ecx, dword ptr [ebp - 0x10] */
    edx = MEM32(edx * 4 + 0x1DE6740); /* 0x00BD3DBF: mov edx, dword ptr [edx*4 + 0x1de6740] */
    _flag_a = (uint32_t)(MEM32(ebp + (-0x30))); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    MEM32(ebp + (-0x30)) = MEM32(ebp + (-0x30)) + 1; /* 0x00BD3DC6: add dword ptr [ebp - 0x30], 1 */
    _flag_k = FK_ADD;
    PUSH32(esp, eax); /* 0x00BD3DCA: push eax */
    eax = ebp + (-0x3C); /* 0x00BD3DCB: lea eax, [ebp - 0x3c] */
    PUSH32(esp, eax); /* 0x00BD3DCE: push eax */
    HOT_OPCODE_CALL(edx); /* 0x00BD3DCF: call edx */
    esi = MEM32(esi + 0x40); /* 0x00BD3DD1: mov esi, dword ptr [esi + 0x40] */
    /* test esi, esi */ /* 0x00BD3DD4: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    RECOMP_BACKEDGE();
    if (TEST_NZ(_flag_a, _flag_b)) goto L_00BD3D5F; /* 0x00BD3DD6: jne 0xbd3d5f */
L_00BD3DD8:
    eax = MEM32(edi + 0xC); /* 0x00BD3DD8: mov eax, dword ptr [edi + 0xc] */
    /* cmp MEM8(eax), 0x41u */ /* 0x00BD3DDB: cmp byte ptr [eax], 0x41 */
    _flag_a = (uint32_t)(MEM8(eax)) << 24; _flag_b = (uint32_t)(0x41u) << 24;
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_NARROW(FK_CMP, 24);
    if (CMP_NE(_flag_a, _flag_b)) goto L_00BD3DF2; /* 0x00BD3DDE: jne 0xbd3df2 */
L_00BD3DE0:
    ecx = MEM32(edi + 0x8); /* 0x00BD3DE0: mov ecx, dword ptr [edi + 8] */
    PUSH32(esp, 0); /* 0x00BD3DE3: push 0 */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 1; /* 0x00BD3DE5: add eax, 1 */
    _flag_k = FK_ADD;
    PUSH32(esp, edi); /* 0x00BD3DE8: push edi */
    MEM32(edi + 0xC) = eax; /* 0x00BD3DE9: mov dword ptr [edi + 0xc], eax */
    RECOMP_ICALL(MEM32(0x1DE6844)); /* 0x00BD3DEC: call dword ptr [0x1de6844] */
    RECOMP_FLAGS_IN();
L_00BD3DF2:
    esi = MEM32(ebx + 0xA8); /* 0x00BD3DF2: mov esi, dword ptr [ebx + 0xa8] */
    /* test esi, esi */ /* 0x00BD3DF8: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3E20; /* 0x00BD3DFA: je 0xbd3e20 */
L_00BD3DFC:
    eax = MEM32(esi + 0x34); /* 0x00BD3DFC: mov eax, dword ptr [esi + 0x34] */
    /* test MEM32(eax + 0xBC), 0x00100000u */ /* 0x00BD3DFF: test dword ptr [eax + 0xbc], 0x100000 */
    _flag_a = (uint32_t)(MEM32(eax + 0xBC)); _flag_b = (uint32_t)(0x00100000u);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3E19; /* 0x00BD3E09: je 0xbd3e19 */
L_00BD3E0B:
    eax = MEM32(esi + 0x64); /* 0x00BD3E0B: mov eax, dword ptr [esi + 0x64] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(MEM32(ebp + (-0x2C)));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + MEM32(ebp + (-0x2C)); /* 0x00BD3E0E: add eax, dword ptr [ebp - 0x2c] */
    _flag_k = FK_ADD;
    ecx = esi; /* 0x00BD3E11: mov ecx, esi */
    PUSH32(esp, eax); /* 0x00BD3E13: push eax */
    RECOMP_CALL(sub_00BD7BF0); /* 0x00BD3E14: call 0xbd7bf0 */
    RECOMP_FLAGS_IN();
L_00BD3E19:
    esi = MEM32(esi + 0x40); /* 0x00BD3E19: mov esi, dword ptr [esi + 0x40] */
    /* test esi, esi */ /* 0x00BD3E1C: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    RECOMP_BACKEDGE();
    if (TEST_NZ(_flag_a, _flag_b)) goto L_00BD3DFC; /* 0x00BD3E1E: jne 0xbd3dfc */
L_00BD3E20:
    ecx = MEM32(ebp + (-0x18)); /* 0x00BD3E20: mov ecx, dword ptr [ebp - 0x18] */
    PUSH32(esp, ecx); /* 0x00BD3E23: push ecx */
    ecx = MEM32(ebp + (-0x10)); /* 0x00BD3E24: mov ecx, dword ptr [ebp - 0x10] */
    edx = ebp + (-0x3C); /* 0x00BD3E27: lea edx, [ebp - 0x3c] */
    PUSH32(esp, edx); /* 0x00BD3E2A: push edx */
    RECOMP_CALL(guest_hot_00BD3830); /* 0x00BD3E2B: call 0xbd3830 */
    RECOMP_FLAGS_IN();
    esi = MEM32(ebx + 0x78); /* 0x00BD3E30: mov esi, dword ptr [ebx + 0x78] */
    /* test esi, esi */ /* 0x00BD3E33: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3E70; /* 0x00BD3E35: je 0xbd3e70 */
L_00BD3E37:
    eax = MEM32(esi + 0x50); /* 0x00BD3E37: mov eax, dword ptr [esi + 0x50] */
    ecx = MEM32(esi + 0x4C); /* 0x00BD3E3A: mov ecx, dword ptr [esi + 0x4c] */
    MEM32(ebp + (-0x40)) = eax; /* 0x00BD3E3D: mov dword ptr [ebp - 0x40], eax */
    eax = ecx; /* 0x00BD3E40: mov eax, ecx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(0x100u);
    eax = eax & 0x100u; /* 0x00BD3E42: and eax, 0x100 */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00BD3E47: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)((eax | edx)); _flag_b = (uint32_t)((eax | edx));
    eax = eax | edx; /* 0x00BD3E49: or eax, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3E56; /* 0x00BD3E4B: je 0xbd3e56 */
L_00BD3E4D:
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(0x10u);
    ecx = ecx & 0x10u; /* 0x00BD3E4D: and ecx, 0x10 */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00BD3E50: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)((ecx | eax)); _flag_b = (uint32_t)((ecx | eax));
    ecx = ecx | eax; /* 0x00BD3E52: or ecx, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3E69; /* 0x00BD3E54: je 0xbd3e69 */
L_00BD3E56:
    eax = MEM32(esi + 0x64); /* 0x00BD3E56: mov eax, dword ptr [esi + 0x64] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(MEM32(ebp + (-0x2C)));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + MEM32(ebp + (-0x2C)); /* 0x00BD3E59: add eax, dword ptr [ebp - 0x2c] */
    _flag_k = FK_ADD;
    edx = MEM32(esi); /* 0x00BD3E5C: mov edx, dword ptr [esi] */
    edx = MEM32(edx + 0x158); /* 0x00BD3E5E: mov edx, dword ptr [edx + 0x158] */
    PUSH32(esp, eax); /* 0x00BD3E64: push eax */
    ecx = esi; /* 0x00BD3E65: mov ecx, esi */
    RECOMP_ICALL(edx); /* 0x00BD3E67: call edx */
    RECOMP_FLAGS_IN();
L_00BD3E69:
    esi = MEM32(esi + 0x70); /* 0x00BD3E69: mov esi, dword ptr [esi + 0x70] */
    /* test esi, esi */ /* 0x00BD3E6C: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    RECOMP_BACKEDGE();
    if (TEST_NZ(_flag_a, _flag_b)) goto L_00BD3E37; /* 0x00BD3E6E: jne 0xbd3e37 */
L_00BD3E70:
    _flag_a = (uint32_t)(MEM32(0x1DAC47C)); _flag_b = (uint32_t)(0xFFFFFFFDu);
    MEM32(0x1DAC47C) = MEM32(0x1DAC47C) & 0xFFFFFFFDu; /* 0x00BD3E70: and dword ptr [0x1dac47c], 0xfffffffd */
    _cf = 0;
    _flag_k = FK_TEST;
    /* cmp MEM32(0x1DEA750), 0 */ /* 0x00BD3E77: cmp dword ptr [0x1dea750], 0 */
    _flag_a = (uint32_t)(MEM32(0x1DEA750)); _flag_b = (uint32_t)(0);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    MEM32(ebp + (-0x4)) = 0xFFFFFFFFu; /* 0x00BD3E7E: mov dword ptr [ebp - 4], 0xffffffff */
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00BD3F24; /* 0x00BD3E85: je 0xbd3f24 */
L_00BD3E8B:
    /* cmp MEM32(ebp + (-0x4C)), 0 */ /* 0x00BD3E8B: cmp dword ptr [ebp - 0x4c], 0 */
    _flag_a = (uint32_t)(MEM32(ebp + (-0x4C))); _flag_b = (uint32_t)(0);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00BD3F24; /* 0x00BD3E8F: je 0xbd3f24 */
L_00BD3E95:
    _flag_a = (uint32_t)(MEM32(0x1DBDD50)); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    MEM32(0x1DBDD50) = MEM32(0x1DBDD50) + 1; /* 0x00BD3E95: add dword ptr [0x1dbdd50], 1 */
    _flag_k = FK_ADD;
    eax = ebp + (-0x20); /* 0x00BD3E9C: lea eax, [ebp - 0x20] */
    PUSH32(esp, eax); /* 0x00BD3E9F: push eax */
    { uint32_t _aa = MEM32(0x1DBDD54), _ab = 0, _ac = recomp_carry(_flag_k, _flag_a, _flag_b, _cf); /* 0x00BD3EA0: adc dword ptr [0x1dbdd54], 0 */
      MEM32(0x1DBDD54) = _aa + _ab + _ac;
      _flag_a = recomp_flags_adc(_aa, _ab, _ac); _flag_b = 0;
      _flag_k = FK_EFLAGS; _cf = _flag_a & 1u; }
    RECOMP_ICALL(MEM32(0x1729120)); /* 0x00BD3EA7: call dword ptr [0x1729120] */
    RECOMP_FLAGS_IN();
    eax = MEM32(0x1DEA750); /* 0x00BD3EAD: mov eax, dword ptr [0x1dea750] */
    esi = MEM32(ebp + (-0x20)); /* 0x00BD3EB2: mov esi, dword ptr [ebp - 0x20] */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(MEM32(ebp + (-0x48)));
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    esi = esi - MEM32(ebp + (-0x48)); /* 0x00BD3EB5: sub esi, dword ptr [ebp - 0x48] */
    _flag_k = FK_CMP;
    ebx = MEM32(eax + 0x4); /* 0x00BD3EB8: mov ebx, dword ptr [eax + 4] */
    edi = eax; /* 0x00BD3EBB: mov edi, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(4);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 4; /* 0x00BD3EBD: add eax, 4 */
    _flag_k = FK_ADD;
    ecx = ebx + 0x1; /* 0x00BD3EC0: lea ecx, [ebx + 1] */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(0xFFFFFFFDu);
    esi = esi & 0xFFFFFFFDu; /* 0x00BD3EC3: and esi, 0xfffffffd */
    _cf = 0;
    _flag_k = FK_TEST;
    edx = ecx; /* 0x00BD3EC6: mov edx, ecx */
    _flag_a = (uint32_t)((esi | 1)); _flag_b = (uint32_t)((esi | 1));
    esi = esi | 1; /* 0x00BD3EC8: or esi, 1 */
    _cf = 0;
    _flag_k = FK_TEST;
    /* cmp edx, MEM32(edi + 0x8) */ /* 0x00BD3ECB: cmp edx, dword ptr [edi + 8] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(MEM32(edi + 0x8));
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    MEM32(eax) = ecx; /* 0x00BD3ECE: mov dword ptr [eax], ecx */
    if (CMP_LE(_flag_a, _flag_b)) goto L_00BD3F19; /* 0x00BD3ED0: jle 0xbd3f19 */
L_00BD3ED2:
    PUSH32(esp, 4); /* 0x00BD3ED2: push 4 */
    ecx = edi; /* 0x00BD3ED4: mov ecx, edi */
    RECOMP_CALL(sub_00B4F1F0); /* 0x00BD3ED6: call 0xb4f1f0 */
    RECOMP_FLAGS_IN();
    edx = MEM32(edi); /* 0x00BD3EDB: mov edx, dword ptr [edi] */
    /* test edx, edx */ /* 0x00BD3EDD: test edx, edx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edx);
    _cf = 0;
    _flag_k = FK_TEST;
    MEM32(edi + 0x8) = eax; /* 0x00BD3EDF: mov dword ptr [edi + 8], eax */
    MEM32(ebp + (-0x40)) = edx; /* 0x00BD3EE2: mov dword ptr [ebp - 0x40], edx */
    if (TEST_NZ(_flag_a, _flag_b)) goto L_00BD3EEB; /* 0x00BD3EE5: jne 0xbd3eeb */
L_00BD3EE7:
    /* test eax, eax */ /* 0x00BD3EE7: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3F19; /* 0x00BD3EE9: je 0xbd3f19 */
L_00BD3EEB:
    ecx = MEM32(0x1DAC458); /* 0x00BD3EEB: mov ecx, dword ptr [0x1dac458] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + eax; /* 0x00BD3EF1: add eax, eax */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + eax; /* 0x00BD3EF3: add eax, eax */
    _flag_k = FK_ADD;
    /* test ecx, ecx */ /* 0x00BD3EF5: test ecx, ecx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ecx);
    _cf = 0;
    _flag_k = FK_TEST;
    MEM32(ebp + (-0x10)) = eax; /* 0x00BD3EF7: mov dword ptr [ebp - 0x10], eax */
    if (TEST_NZ(_flag_a, _flag_b)) goto L_00BD3F0A; /* 0x00BD3EFA: jne 0xbd3f0a */
L_00BD3EFC:
    RECOMP_CALL(sub_004055A0); /* 0x00BD3EFC: call 0x4055a0 */
    RECOMP_FLAGS_IN();
    ecx = MEM32(0x1DAC458); /* 0x00BD3F01: mov ecx, dword ptr [0x1dac458] */
    edx = MEM32(ebp + (-0x40)); /* 0x00BD3F07: mov edx, dword ptr [ebp - 0x40] */
L_00BD3F0A:
    eax = MEM32(ecx); /* 0x00BD3F0A: mov eax, dword ptr [ecx] */
    PUSH32(esp, 8); /* 0x00BD3F0C: push 8 */
    PUSH32(esp, MEM32(ebp + (-0x10))); /* 0x00BD3F0E: push dword ptr [ebp - 0x10] */
    PUSH32(esp, edx); /* 0x00BD3F11: push edx */
    edx = MEM32(eax + 0x8); /* 0x00BD3F12: mov edx, dword ptr [eax + 8] */
    RECOMP_ICALL(edx); /* 0x00BD3F15: call edx */
    RECOMP_FLAGS_IN();
    MEM32(edi) = eax; /* 0x00BD3F17: mov dword ptr [edi], eax */
L_00BD3F19:
    eax = MEM32(edi); /* 0x00BD3F19: mov eax, dword ptr [edi] */
    ebx = eax + ebx * 4; /* 0x00BD3F1B: lea ebx, [eax + ebx*4] */
    /* test ebx, ebx */ /* 0x00BD3F1E: test ebx, ebx */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(ebx);
    _cf = 0;
    _flag_k = FK_TEST;
    if (TEST_Z(_flag_a, _flag_b)) goto L_00BD3F24; /* 0x00BD3F20: je 0xbd3f24 */
L_00BD3F22:
    MEM32(ebx) = esi; /* 0x00BD3F22: mov dword ptr [ebx], esi */
L_00BD3F24:
    esp = ebp + (-0x5C); /* 0x00BD3F24: lea esp, [ebp - 0x5c] */
    ecx = MEM32(ebp + (-0xC)); /* 0x00BD3F27: mov ecx, dword ptr [ebp - 0xc] */
    MEM32(FS_BASE + (0)) = ecx; /* 0x00BD3F2A: mov dword ptr fs:[0], ecx */
    ecx = POP32_VAL(esp); /* 0x00BD3F31: pop ecx */
    edi = POP32_VAL(esp); /* 0x00BD3F32: pop edi */
    esi = POP32_VAL(esp); /* 0x00BD3F33: pop esi */
    ebx = POP32_VAL(esp); /* 0x00BD3F34: pop ebx */
    ecx = MEM32(ebp + 0x400); /* 0x00BD3F35: mov ecx, dword ptr [ebp + 0x400] */
    _flag_a = (uint32_t)((ecx ^ ebp)); _flag_b = (uint32_t)((ecx ^ ebp));
    ecx = ecx ^ ebp; /* 0x00BD3F3B: xor ecx, ebp */
    _cf = 0;
    _flag_k = FK_TEST;
    RECOMP_CALL(sub_01288EF2); /* 0x00BD3F3D: call 0x1288ef2 */
    RECOMP_FLAGS_IN();
    _flag_a = (uint32_t)(ebp); _flag_b = (uint32_t)(0x404u);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ebp = ebp + 0x404u; /* 0x00BD3F42: add ebp, 0x404 */
    _flag_k = FK_ADD;
    esp = ebp; /* 0x00BD3F48: mov esp, ebp */
    ebp = POP32_VAL(esp); /* 0x00BD3F4A: pop ebp */
    RECOMP_FLAGS_OUT(); esp += 16; { RECOMP_REGS_OUT(); return; } /* 0x00BD3F4B: ret 0xc */
    RECOMP_REGS_OUT();
}

static void hot_body_00BD4440(void) {
    uint32_t _cf = 0;
    int _df = 1;
    uint32_t _flag_k = FK_NONE;
    uint32_t _flag_a = 0, _flag_b = 0;
    uint32_t _itail_tgt = 0;
    RECOMP_REGS_LOCALS
    RECOMP_ENTER(0x00BD4440u);

L_00BD4440:
    PUSH32(esp, esi); /* 0x00BD4440: push esi */
    PUSH32(esp, edi); /* 0x00BD4441: push edi */
    edi = MEM32(esp + 0xC); /* 0x00BD4442: mov edi, dword ptr [esp + 0xc] */
    eax = MEM32(edi + 0xC); /* 0x00BD4446: mov eax, dword ptr [edi + 0xc] */
    edx = MEM32(eax + 0x4); /* 0x00BD4449: mov edx, dword ptr [eax + 4] */
    PUSH32(esp, 0); /* 0x00BD444C: push 0 */
    esi = ecx; /* 0x00BD444E: mov esi, ecx */
    ecx = MEM32(eax); /* 0x00BD4450: mov ecx, dword ptr [eax] */
    PUSH32(esp, edx); /* 0x00BD4452: push edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(8);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 8; /* 0x00BD4453: add eax, 8 */
    _flag_k = FK_ADD;
    PUSH32(esp, ecx); /* 0x00BD4456: push ecx */
    ecx = esi; /* 0x00BD4457: mov ecx, esi */
    MEM32(edi + 0xC) = eax; /* 0x00BD4459: mov dword ptr [edi + 0xc], eax */
    RECOMP_CALL(sub_00B86460); /* 0x00BD445C: call 0xb86460 */
    RECOMP_FLAGS_IN();
    PUSH32(esp, eax); /* 0x00BD4461: push eax */
    eax = MEM32(esp + 0x14); /* 0x00BD4462: mov eax, dword ptr [esp + 0x14] */
    PUSH32(esp, eax); /* 0x00BD4466: push eax */
    PUSH32(esp, edi); /* 0x00BD4467: push edi */
    ecx = esi; /* 0x00BD4468: mov ecx, esi */
    RECOMP_CALL(guest_hot_00BD3AC0); /* 0x00BD446A: call 0xbd3ac0 */
    RECOMP_FLAGS_IN();
    edi = POP32_VAL(esp); /* 0x00BD446F: pop edi */
    esi = POP32_VAL(esp); /* 0x00BD4470: pop esi */
    RECOMP_FLAGS_OUT(); esp += 12; { RECOMP_REGS_OUT(); return; } /* 0x00BD4471: ret 8 */
    RECOMP_REGS_OUT();
}

static void hot_body_00BD4480(void) {
    uint32_t _cf = 0;
    int _df = 1;
    uint32_t _flag_k = FK_NONE;
    uint32_t _flag_a = 0, _flag_b = 0;
    uint32_t _itail_tgt = 0;
    RECOMP_REGS_LOCALS
    RECOMP_ENTER(0x00BD4480u);

L_00BD4480:
    eax = MEM32(esp + 0x4); /* 0x00BD4480: mov eax, dword ptr [esp + 4] */
    edx = MEM32(eax + 0xC); /* 0x00BD4484: mov edx, dword ptr [eax + 0xc] */
    PUSH32(esp, esi); /* 0x00BD4487: push esi */
    esi = MEM32(edx); /* 0x00BD4488: mov esi, dword ptr [edx] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(4);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + 4; /* 0x00BD448A: add edx, 4 */
    _flag_k = FK_ADD;
    MEM32(eax + 0xC) = edx; /* 0x00BD448D: mov dword ptr [eax + 0xc], edx */
    edx = MEM32(esp + 0xC); /* 0x00BD4490: mov edx, dword ptr [esp + 0xc] */
    PUSH32(esp, esi); /* 0x00BD4494: push esi */
    PUSH32(esp, edx); /* 0x00BD4495: push edx */
    PUSH32(esp, eax); /* 0x00BD4496: push eax */
    RECOMP_CALL(guest_hot_00BD3AC0); /* 0x00BD4497: call 0xbd3ac0 */
    RECOMP_FLAGS_IN();
    esi = POP32_VAL(esp); /* 0x00BD449C: pop esi */
    RECOMP_FLAGS_OUT(); esp += 12; { RECOMP_REGS_OUT(); return; } /* 0x00BD449D: ret 8 */
    RECOMP_REGS_OUT();
}
#pragma clang diagnostic pop

static __attribute__((cold, noinline)) void hot_checked_00BD3830(void) { hot_body_00BD3830(1); }
static __attribute__((cold, noinline)) void hot_checked_00BD3AC0(void) { hot_body_00BD3AC0(1); }

static void guest_hot_00BD3830(void)
{
    const int mode = hot_literal_mode();
    if (mode == 0) sub_00BD3830();
    else if (mode == 1) hot_body_00BD3830(0);
    else hot_checked_00BD3830();
}
static void guest_hot_00BD3AC0(void)
{
    const int mode = hot_literal_mode();
    if (mode == 0) sub_00BD3AC0();
    else if (mode == 1) hot_body_00BD3AC0(0);
    else hot_checked_00BD3AC0();
}
static void guest_hot_00BD4440(void)
{
    (void)guest_hot_mode();
    if (!hot_hud) sub_00BD4440();
    else hot_body_00BD4440();
}
static void guest_hot_00BD4480(void)
{
    (void)guest_hot_mode();
    if (!hot_hud) sub_00BD4480();
    else hot_body_00BD4480();
}

extern void void_ui_hud_guest_hot_bind(void_fn virtual_entry, void_fn final_entry);
extern void void_guest_terrain_init(void);

void void_guest_hot_init(void)
{
    (void)guest_hot_mode();
    void_guest_terrain_init();
    /* Select once, so the safe disabled path adds no dispatch trampoline. */
    void_dispatch_add(0x00BD3830u, hot_literal ? guest_hot_00BD3830 : sub_00BD3830);
    void_dispatch_add(0x00BD3AC0u, hot_literal ? guest_hot_00BD3AC0 : sub_00BD3AC0);
    void_fn virtual_entry = hot_hud ? guest_hot_00BD4440 : sub_00BD4440;
    void_fn final_entry = hot_hud ? guest_hot_00BD4480 : sub_00BD4480;
    void_dispatch_add(0x00BD4440u, virtual_entry);
    void_dispatch_add(0x00BD4480u, final_entry);
    void_ui_hud_guest_hot_bind(virtual_entry, final_entry);
}
