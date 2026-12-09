/* Terrain vertex-buffer generation, sub_00F69C90 (UnTerrainRender.cpp).
 * Preserve the canonical control flow, callback ordering, SSE binary32 steps,
 * x87 height-return conversion, guest flags and scheduler boundaries. Thirty
 * private frame words become host storage between transfers. The two tangent
 * lanes use NEON with separate subtract/divide/multiply/multiply instructions;
 * all inputs retain the scalar lifted expression order, including NaNs.
 * tests/terrain_specialization.py pins the audited body to generated C.
 * guest-hot absent/0: lifted, 1: native, 2: checked. Exact selects lifted.
 */
#define RECOMP_GENERATED_CODE
#define RECOMP_LOCAL_REGS
/* Ordinary RAM, owned by the guest machine until a callback or yield. */
#define RECOMP_PLAIN_MEMORY
#include "host.h"
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

extern int void_guest_hot_terrain_mode(void);
extern void sub_00F69C90(void), sub_00B55380(void), sub_004050E0(void);
extern void sub_0054A470(void), sub_00DC81B0(void), sub_00405190(void);
static unsigned long long terrain_checked, terrain_mismatches;

static uint32_t terrain_compare(uint32_t address, uint32_t native, uint32_t lifted)
{
    if (native != lifted && terrain_mismatches++ < 24)
        void_log("[guest-hot] terrain mismatch at %08X: native %08X, lifted %08X", address, native, lifted);
    if ((++terrain_checked & 0x3FFFFFu) == 0)
        void_log("[guest-hot] terrain checked %llu words, %llu mismatches", terrain_checked, terrain_mismatches);
    return lifted;
}

/* DC81B0 is a pure byte-displacement lookup with no calls or backedges. Fuse
 * its thiscall transition while retaining its argument/ESI stack writes,
 * integer wrap, branch-dependent flags, SSE stores and x87 push. This macro
 * starts at callee ESP, with the dummy return address already on the stack. */
#define TERRAIN_HEIGHT_BODY() do { \
    eax = MEM32(ecx + 0x270u); edx = MEM32(esp + 0x10u); \
    PUSH32(esp, esi); \
    const uint32_t terrain_y = MEM32(esp + 0xCu) + edx; \
    eax = (eax + 1u) * terrain_y + MEM32(esp + 8u); \
    esi = POP32_VAL(esp); \
    _flag_a = eax; _flag_b = MEM32(esp + 0xCu); \
    eax += _flag_b; _cf = eax < _flag_a; _flag_k = FK_ADD; \
    int terrain_inside = (int32_t)eax >= 0; \
    if (terrain_inside) { \
        _flag_a = eax; _flag_b = MEM32(ecx + 0x228u); \
        _cf = eax < _flag_b; _flag_k = FK_CMP; \
        terrain_inside = (int32_t)eax < (int32_t)_flag_b; \
    } \
    if (terrain_inside) { \
        edx = MEM32(ecx + 0x224u); eax = MEM8(edx + eax); \
        _flag_a = eax; _flag_b = 0x7Fu; _cf = eax < 0x7Fu; _flag_k = FK_CMP; \
        eax -= 0x7Fu; \
        _xmm[0].f32[0] = (float)(int32_t)eax; \
        _xmm[0].f32[0] = (float)(_xmm[0].f32[0] * sse_f32(MEM32(ecx + 0x230u))); \
        _xmm[0].f32[0] = (float)(_xmm[0].f32[0] * sse_f32(MEM32(0x1A347B0))); \
    } else { memset(&_xmm[0], 0, sizeof _xmm[0]); } \
    MEM32(esp + 0x10u) = _xmm[0].u32[0]; \
    fp_push(sse_f32(MEM32(esp + 0x10u))); \
    RECOMP_FLAGS_OUT(); esp += 20u; \
} while (0)

static void terrain_height_native(uint32_t canonical_flags[4])
{
    /* Production DC81B0 has RECOMP_EXIT_P(0x17): the retained whole-program
     * protocol proves its exit flags dead and leaves the incoming global
     * lazy-flag bundle untouched. Match that boundary exactly, rather than
     * comparing the full-protocol prediction with a masked-protocol callee.
     * The inlined height body still keeps canonical local flags in terrain. */
    const uint32_t saved_k = g_flag_k, saved_a = g_flag_a;
    const uint32_t saved_b = g_flag_b, saved_cf = g_flag_cf;
    uint32_t _cf, _flag_k, _flag_a, _flag_b;
    RECOMP_REGS_LOCALS
    TERRAIN_HEIGHT_BODY();
    RECOMP_REGS_OUT();
    if (canonical_flags) {
        canonical_flags[0] = g_flag_k; canonical_flags[1] = g_flag_a;
        canonical_flags[2] = g_flag_b; canonical_flags[3] = g_flag_cf;
    }
    g_flag_k = saved_k; g_flag_a = saved_a;
    g_flag_b = saved_b; g_flag_cf = saved_cf;
}

static __attribute__((cold, noinline)) void terrain_height_checked(void)
{
    void_regs initial = {0}, predicted = {0}, lifted = {0};
    uint32_t before[6], after[6], canonical_flags[4];
    const uint32_t base = g_esp - 4u;
    void_regs_save(&initial); memcpy(before, GPTR(base), sizeof before);
    terrain_height_native(canonical_flags);
    void_regs_save(&predicted); memcpy(after, GPTR(base), sizeof after);
    void_regs_load(&initial); memcpy(GPTR(base), before, sizeof before);
    sub_00DC81B0();
    void_regs_save(&lifted);
    const unsigned char *a = (const unsigned char *)&predicted, *b = (const unsigned char *)&lifted;
    /* Compare bytes too: void_regs contains small fields and padding. Both
     * snapshots start zeroed, just as in the independent fixture. */
    uint32_t different = 0;
    unsigned first = sizeof predicted;
    for (unsigned i = 0; i < sizeof predicted; ++i) {
        if (a[i] != b[i] && first == sizeof predicted) first = i;
        different |= a[i] ^ b[i];
    }
    if (different && terrain_mismatches < 24)
        void_log("[guest-hot] height register byte %u: native %02X lifted %02X; flag offsets %u/%u/%u/%u",
            first, a[first], b[first], (unsigned)offsetof(void_regs, flag_k),
            (unsigned)offsetof(void_regs, flag_a), (unsigned)offsetof(void_regs, flag_b),
            (unsigned)offsetof(void_regs, flag_cf));
    terrain_compare(0x00DC81B0u, different, 0);
    for (unsigned i = 0; i < 6; ++i)
        terrain_compare(base + 4u * i, after[i], MEM32(base + 4u * i));
    /* The surrounding native terrain body retains the full canonical flag
     * protocol (including scheduler publication). Hand it the local helper
     * flags after validating the actual masked callee's complete boundary. */
    g_flag_k = canonical_flags[0]; g_flag_a = canonical_flags[1];
    g_flag_b = canonical_flags[2]; g_flag_cf = canonical_flags[3];
}

/* No reciprocal estimates or fused multiply-add: each operation rounds to
 * binary32 exactly where the lifted SSE instruction does. Keep scalar NaN
 * operand order (and integer-indefinite conversion) for exceptional scales. */
static inline void terrain_slopes(float xp, float xm, float yp, float ym,
    float width, float sx, float sy, float half, int checking, float out[2])
{
#if defined(__aarch64__)
    /* AArch64 scalar and vector F(SUB/DIV/MUL) have the same per-lane NaN,
     * zero and infinity rules. Operand order is identical. Nine finite tests
     * and two zero tests per vertex bought no extra precision. */
    {
        const float plus[2] = {xp, yp}, minus[2] = {xm, ym}, scales[2] = {sx, sy};
        float32x2_t value = vsub_f32(vld1_f32(plus), vld1_f32(minus));
        value = vdiv_f32(value, vdup_n_f32(width));
        value = vmul_f32(value, vld1_f32(scales));
        value = vmul_f32(value, vdup_n_f32(half));
        vst1_f32(out, value);
        if (!checking) return;
    }
#else
    {
        out[0] = (float)(xp - xm); out[1] = (float)(yp - ym);
        out[0] = (float)(out[0] / width); out[1] = (float)(out[1] / width);
        out[0] = (float)(out[0] * sx); out[1] = (float)(out[1] * sy);
        out[0] = (float)(out[0] * half); out[1] = (float)(out[1] * half);
        if (!checking) return;
    }
#endif
    float x = (float)(xp - xm), y = (float)(yp - ym);
    x = (float)(x / width); x = (float)(x * sx); x = (float)(x * half);
    y = (float)(y / width); y = (float)(y * sy); y = (float)(y * half);
    out[0] = sse_f32(terrain_compare(0x00F6A0B8u, sse_u32(out[0]), sse_u32(x)));
    out[1] = sse_f32(terrain_compare(0x00F6A0DEu, sse_u32(out[1]), sse_u32(y)));
}

#define TERRAIN_LOCAL(off) frame[((off) - 0x14u) / 4u]
#define TERRAIN_READ(off) (checking ? terrain_compare(frame_va + (off) - 0x14u, TERRAIN_LOCAL(off), \
    MEM32(frame_va + (off) - 0x14u)) : TERRAIN_LOCAL(off))
#define TERRAIN_STORE(off, value) do { \
    const uint32_t terrain_value = (value); \
    TERRAIN_LOCAL(off) = terrain_value; \
    if (checking) MEM32(frame_va + (off) - 0x14u) = terrain_value; \
} while (0)

static __attribute__((noinline)) void terrain_copy_frame(void *to, const void *from)
{
    memcpy(to, from, 0x78);
}
#define TERRAIN_RELOAD() terrain_copy_frame(frame, GPTR(frame_va))
#define TERRAIN_PUBLISH() do { \
    if (checking) { \
        for (unsigned i = 0; i < sizeof frame / sizeof frame[0]; ++i) \
            terrain_compare(frame_va + 4u * i, frame[i], MEM32(frame_va + 4u * i)); \
    } else terrain_copy_frame(GPTR(frame_va), frame); \
} while (0)
#define TERRAIN_BACKEDGE() do { \
    if (__builtin_expect(RECOMP_BACKEDGE_COUNTER + 1u >= RECOMP_YIELD_EVERY && recomp_yield_hook, 0)) { \
        TERRAIN_PUBLISH(); RECOMP_BACKEDGE(); \
        frame_va = esp + 0x14u; TERRAIN_RELOAD(); \
    } else { RECOMP_BACKEDGE(); } \
} while (0)

#if defined(RECOMP_TRACE) || defined(RECOMP_CALL_DIAG)
#define TERRAIN_HEIGHT_CALL() do { \
    TERRAIN_PUBLISH(); RECOMP_CALL(sub_00DC81B0); TERRAIN_RELOAD(); \
} while (0)
#else
#define TERRAIN_HEIGHT_CALL() do { \
    if (checking) { \
        TERRAIN_PUBLISH(); RECOMP_CALL(terrain_height_checked); TERRAIN_RELOAD(); \
    } else { PUSH32(esp, RECOMP_RETADDR); TERRAIN_HEIGHT_BODY(); } \
} while (0)
#endif

/* Guest stores cannot alias private SIMD locals. Keep the 128-byte file local
 * between actual callbacks/yields, publishing it through the runtime transfer
 * macros. The previous global file forced reloads after guest output stores. */
#undef _xmm
#define _xmm terrain_xmm
#undef RECOMP_XMM_OUT
#undef RECOMP_XMM_IN
#define RECOMP_XMM_OUT() memcpy(g_xmm, terrain_xmm, sizeof terrain_xmm)
#define RECOMP_XMM_IN() memcpy(terrain_xmm, g_xmm, sizeof terrain_xmm)
#undef RECOMP_REGS_LOCALS
#define RECOMP_REGS_LOCALS \
    uint32_t l_eax = g_eax, l_ecx = g_ecx, l_edx = g_edx, l_ebx = g_ebx, \
        l_esp = g_esp, l_esi = g_esi, l_edi = g_edi, l_ebp = g_ebp; \
    xmm_t terrain_xmm[8]; RECOMP_XMM_IN();

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-label"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
/* BEGIN PINNED TERRAIN BODY */
static inline __attribute__((always_inline)) void terrain_body(int checking) {
    uint32_t frame[0x78 / 4], frame_va;
    uint32_t _cf = 0;
    int _df = 1;
    uint32_t _flag_k = FK_NONE;
    uint32_t _flag_a = 0, _flag_b = 0;
    uint32_t _itail_tgt = 0;
    RECOMP_REGS_LOCALS
    RECOMP_ENTER(0x00F69C90u);

L_00F69C90:
    PUSH32(esp, 0xFFFFFFFFu); /* 0x00F69C90: push -1 */
    PUSH32(esp, 0x01698F68u); /* 0x00F69C92: push 0x1698f68 */
    eax = MEM32(FS_BASE + (0)); /* 0x00F69C97: mov eax, dword ptr fs:[0] */
    PUSH32(esp, eax); /* 0x00F69C9D: push eax */
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x80u);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    esp = esp - 0x80u; /* 0x00F69C9E: sub esp, 0x80 */
    _flag_k = FK_CMP;
    PUSH32(esp, ebx); /* 0x00F69CA4: push ebx */
    PUSH32(esp, ebp); /* 0x00F69CA5: push ebp */
    PUSH32(esp, esi); /* 0x00F69CA6: push esi */
    PUSH32(esp, edi); /* 0x00F69CA7: push edi */
    eax = MEM32(0x1D324E0); /* 0x00F69CA8: mov eax, dword ptr [0x1d324e0] */
    _flag_a = (uint32_t)((eax ^ esp)); _flag_b = (uint32_t)((eax ^ esp));
    eax = eax ^ esp; /* 0x00F69CAD: xor eax, esp */
    _cf = 0;
    _flag_k = FK_TEST;
    PUSH32(esp, eax); /* 0x00F69CAF: push eax */
    eax = esp + 0x94; /* 0x00F69CB0: lea eax, [esp + 0x94] */
    MEM32(FS_BASE + (0)) = eax; /* 0x00F69CB7: mov dword ptr fs:[0], eax */
    esi = ecx; /* 0x00F69CBD: mov esi, ecx */
    MEM32(esp + 0x28) = esi; /* 0x00F69CBF: mov dword ptr [esp + 0x28], esi */
    /* cmp MEM32(esi + 0x14), 0 */ /* 0x00F69CC3: cmp dword ptr [esi + 0x14], 0 */
    _flag_a = (uint32_t)(MEM32(esi + 0x14)); _flag_b = (uint32_t)(0);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_NE(_flag_a, _flag_b)) goto L_00F69CE5; /* 0x00F69CC7: jne 0xf69ce5 */
L_00F69CC9:
    PUSH32(esp, 0x01A90FE0u); /* 0x00F69CC9: push 0x1a90fe0 */
    PUSH32(esp, 0x438u); /* 0x00F69CCE: push 0x438 */
    PUSH32(esp, 0x01A90FE4u); /* 0x00F69CD3: push 0x1a90fe4 */
    PUSH32(esp, 0x01A91000u); /* 0x00F69CD8: push 0x1a91000 */
    RECOMP_CALL(sub_00B55380); /* 0x00F69CDD: call 0xb55380 */
    RECOMP_FLAGS_IN();
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x10u);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 0x10u; /* 0x00F69CE2: add esp, 0x10 */
    _flag_k = FK_ADD;
L_00F69CE5:
    ebx = MEM32(esp + 0xA4); /* 0x00F69CE5: mov ebx, dword ptr [esp + 0xa4] */
    /* cmp ebx, MEM32(esi + 0x24) */ /* 0x00F69CEC: cmp ebx, dword ptr [esi + 0x24] */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(MEM32(esi + 0x24));
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_LE(_flag_a, _flag_b)) goto L_00F69D0D; /* 0x00F69CEF: jle 0xf69d0d */
L_00F69CF1:
    PUSH32(esp, 0x01A9106Cu); /* 0x00F69CF1: push 0x1a9106c */
    PUSH32(esp, 0x439u); /* 0x00F69CF6: push 0x439 */
    PUSH32(esp, 0x01A91070u); /* 0x00F69CFB: push 0x1a91070 */
    PUSH32(esp, 0x01A9108Cu); /* 0x00F69D00: push 0x1a9108c */
    RECOMP_CALL(sub_00B55380); /* 0x00F69D05: call 0xb55380 */
    RECOMP_FLAGS_IN();
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x10u);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 0x10u; /* 0x00F69D0A: add esp, 0x10 */
    _flag_k = FK_ADD;
L_00F69D0D:
    /* test ebx, ebx */ /* 0x00F69D0D: test ebx, ebx */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(ebx);
    _cf = 0;
    _flag_k = FK_TEST;
    if ((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) != 0u && (((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F69D2D; /* 0x00F69D0F: jg 0xf69d2d */
L_00F69D11:
    PUSH32(esp, 0x01A910ECu); /* 0x00F69D11: push 0x1a910ec */
    PUSH32(esp, 0x43Au); /* 0x00F69D16: push 0x43a */
    PUSH32(esp, 0x01A910F0u); /* 0x00F69D1B: push 0x1a910f0 */
    PUSH32(esp, 0x01A9110Cu); /* 0x00F69D20: push 0x1a9110c */
    RECOMP_CALL(sub_00B55380); /* 0x00F69D25: call 0xb55380 */
    RECOMP_FLAGS_IN();
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x10u);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 0x10u; /* 0x00F69D2A: add esp, 0x10 */
    _flag_k = FK_ADD;
L_00F69D2D:
    PUSH32(esp, 0xCCu); /* 0x00F69D2D: push 0xcc */
    ecx = esp + 0x90; /* 0x00F69D32: lea ecx, [esp + 0x90] */
    RECOMP_CALL(sub_004050E0); /* 0x00F69D39: call 0x4050e0 */
    RECOMP_FLAGS_IN();
    eax = MEM32(esi + 0x20); /* 0x00F69D3E: mov eax, dword ptr [esi + 0x20] */
    eax = MEM32(eax + 0x4C); /* 0x00F69D41: mov eax, dword ptr [eax + 0x4c] */
    PUSH32(esp, eax); /* 0x00F69D44: push eax */
    MEM32(esp + 0xA0) = 0; /* 0x00F69D45: mov dword ptr [esp + 0xa0], 0 */
    RECOMP_CALL(sub_0054A470); /* 0x00F69D50: call 0x54a470 */
    RECOMP_FLAGS_IN();
    ebp = eax; /* 0x00F69D55: mov ebp, eax */
    eax = MEM32(esi + 0x1C); /* 0x00F69D57: mov eax, dword ptr [esi + 0x1c] */
    ecx = MEM32(eax + 0x18); /* 0x00F69D5A: mov ecx, dword ptr [eax + 0x18] */
    eax = MEM32(eax + 0x1C); /* 0x00F69D5D: mov eax, dword ptr [eax + 0x1c] */
    MEM32(esp + 0x50) = ecx; /* 0x00F69D60: mov dword ptr [esp + 0x50], ecx */
    ecx = (uint32_t)((int32_t)ecx * (int32_t)ebx); /* 0x00F69D64: imul ecx, ebx */
    MEM32(esp + 0x5C) = eax; /* 0x00F69D67: mov dword ptr [esp + 0x5c], eax */
    eax = (uint32_t)((int32_t)eax * (int32_t)ebx); /* 0x00F69D6B: imul eax, ebx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + 1; /* 0x00F69D6E: add ecx, 1 */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 1; /* 0x00F69D71: add eax, 1 */
    _flag_k = FK_ADD;
    eax = (uint32_t)((int32_t)eax * (int32_t)ecx); /* 0x00F69D74: imul eax, ecx */
    SET_LO8(ecx, MEM8(esi + 0x38)); /* 0x00F69D77: mov cl, byte ptr [esi + 0x38] */
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(4);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 4; /* 0x00F69D7A: add esp, 4 */
    _flag_k = FK_ADD;
    /* cmp LO8(ecx), 1 */ /* 0x00F69D7D: cmp cl, 1 */
    _flag_a = (uint32_t)(LO8(ecx)) << 24; _flag_b = (uint32_t)(1) << 24;
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_NARROW(FK_CMP, 24);
    edx = 0xCu; /* 0x00F69D80: mov edx, 0xc */
    MEM32(esi + 0x30) = eax; /* 0x00F69D85: mov dword ptr [esi + 0x30], eax */
    MEM32(esp + 0x48) = edx; /* 0x00F69D88: mov dword ptr [esp + 0x48], edx */
    if (CMP_NE(_flag_a, _flag_b)) goto L_00F69D95; /* 0x00F69D8C: jne 0xf69d95 */
L_00F69D8E:
    edx = 0x10u; /* 0x00F69D8E: mov edx, 0x10 */
    goto L_00F69D9F; /* 0x00F69D93: jmp 0xf69d9f */
L_00F69D95:
    /* cmp LO8(ecx), 3 */ /* 0x00F69D95: cmp cl, 3 */
    _flag_a = (uint32_t)(LO8(ecx)) << 24; _flag_b = (uint32_t)(3) << 24;
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_NARROW(FK_CMP, 24);
    if (CMP_NE(_flag_a, _flag_b)) goto L_00F69DA3; /* 0x00F69D98: jne 0xf69da3 */
L_00F69D9A:
    edx = 0x14u; /* 0x00F69D9A: mov edx, 0x14 */
L_00F69D9F:
    MEM32(esp + 0x48) = edx; /* 0x00F69D9F: mov dword ptr [esp + 0x48], edx */
L_00F69DA3:
    ecx = MEM32(esp + 0x28); /* 0x00F69DA3: mov ecx, dword ptr [esp + 0x28] */
    eax = (uint32_t)((int32_t)eax * (int32_t)edx); /* 0x00F69DA7: imul eax, edx */
    edi = MEM32(ecx + 0x14); /* 0x00F69DAA: mov edi, dword ptr [ecx + 0x14] */
    ecx = MEM32(0x1DEB3E8); /* 0x00F69DAD: mov ecx, dword ptr [0x1deb3e8] */
    /* test ecx, ecx */ /* 0x00F69DB3: test ecx, ecx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ecx);
    _cf = 0;
    _flag_k = FK_TEST;
    esi = eax; /* 0x00F69DB5: mov esi, eax */
    if (TEST_NZ(_flag_a, _flag_b)) goto L_00F69DD8; /* 0x00F69DB7: jne 0xf69dd8 */
L_00F69DB9:
    PUSH32(esp, 0x0173421Cu); /* 0x00F69DB9: push 0x173421c */
    PUSH32(esp, 0x7Bu); /* 0x00F69DBE: push 0x7b */
    PUSH32(esp, 0x01734390u); /* 0x00F69DC0: push 0x1734390 */
    PUSH32(esp, 0x01734384u); /* 0x00F69DC5: push 0x1734384 */
    RECOMP_CALL(sub_00B55380); /* 0x00F69DCA: call 0xb55380 */
    RECOMP_FLAGS_IN();
    ecx = MEM32(0x1DEB3E8); /* 0x00F69DCF: mov ecx, dword ptr [0x1deb3e8] */
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x10u);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 0x10u; /* 0x00F69DD5: add esp, 0x10 */
    _flag_k = FK_ADD;
L_00F69DD8:
    edx = MEM32(ecx); /* 0x00F69DD8: mov edx, dword ptr [ecx] */
    eax = MEM32(edx + 0x38); /* 0x00F69DDA: mov eax, dword ptr [edx + 0x38] */
    PUSH32(esp, 0); /* 0x00F69DDD: push 0 */
    PUSH32(esp, esi); /* 0x00F69DDF: push esi */
    PUSH32(esp, 0); /* 0x00F69DE0: push 0 */
    PUSH32(esp, edi); /* 0x00F69DE2: push edi */
    RECOMP_ICALL(eax); /* 0x00F69DE3: call eax */
    RECOMP_FLAGS_IN();
    frame_va = esp + 0x14u; TERRAIN_RELOAD();
    ecx = TERRAIN_READ(0x28); /* 0x00F69DE5: mov ecx, dword ptr [esp + 0x28] */
    ecx = MEM32(ecx + 0x1C); /* 0x00F69DE9: mov ecx, dword ptr [ecx + 0x1c] */
    TERRAIN_STORE(0x20, eax); /* 0x00F69DEC: mov dword ptr [esp + 0x20], eax */
    eax = MEM32(ecx + 0x28); /* 0x00F69DF0: mov eax, dword ptr [ecx + 0x28] */
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F69DF3: cdq  */
    { int64_t _dividend = ((int64_t)(int32_t)edx << 32) | eax; int32_t _dv = (int32_t)TERRAIN_READ(0x4C); /* 0x00F69DF4: idiv dword ptr [esp + 0x4c] */
      if (_dv && !(_dv == -1 && _dividend == INT64_MIN)) { eax = (uint32_t)((int32_t)(_dividend / _dv)); edx = (uint32_t)((int32_t)(_dividend % _dv)); }
      else { eax = 0; edx = 0; } }
    _xmm[0].u64[0] = MEM32(ebp + 0x150); _xmm[0].u64[1] = 0; /* 0x00F69DF8: movss xmm0, dword ptr [ebp + 0x150] */
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    esi = 0; /* 0x00F69E00: xor esi, esi */
    _cf = 0;
    _flag_k = FK_TEST;
    _xmm[1] = _xmm[0]; /* 0x00F69E02: movaps xmm1, xmm0 */
    { float _s = sse_f32(MEM32(ebp + 0x148)); _xmm[1].f32[0] = (float)(_xmm[1].f32[0] / _s); } /* 0x00F69E05: divss xmm1, dword ptr [ebp + 0x148] */
    { float _s = sse_f32(MEM32(ebp + 0x14C)); _xmm[0].f32[0] = (float)(_xmm[0].f32[0] / _s); } /* 0x00F69E0D: divss xmm0, dword ptr [ebp + 0x14c] */
    TERRAIN_STORE(0x5C, esi); /* 0x00F69E15: mov dword ptr [esp + 0x5c], esi */
    TERRAIN_STORE(0x60, _xmm[1].u32[0]); /* 0x00F69E19: movss dword ptr [esp + 0x60], xmm1 */
    TERRAIN_STORE(0x64, _xmm[0].u32[0]); /* 0x00F69E1F: movss dword ptr [esp + 0x64], xmm0 */
    TERRAIN_STORE(0x54, esi); /* 0x00F69E25: mov dword ptr [esp + 0x54], esi */
    TERRAIN_STORE(0x70, eax); /* 0x00F69E29: mov dword ptr [esp + 0x70], eax */
    eax = MEM32(ecx + 0x2C); /* 0x00F69E2D: mov eax, dword ptr [ecx + 0x2c] */
    ecx = TERRAIN_READ(0x58); /* 0x00F69E30: mov ecx, dword ptr [esp + 0x58] */
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F69E34: cdq  */
    { int64_t _dividend = ((int64_t)(int32_t)edx << 32) | eax; int32_t _dv = (int32_t)ecx; /* 0x00F69E35: idiv ecx */
      if (_dv && !(_dv == -1 && _dividend == INT64_MIN)) { eax = (uint32_t)((int32_t)(_dividend / _dv)); edx = (uint32_t)((int32_t)(_dividend % _dv)); }
      else { eax = 0; edx = 0; } }
    TERRAIN_STORE(0x74, eax); /* 0x00F69E37: mov dword ptr [esp + 0x74], eax */
    eax = MEM32(ebp + 0x234); /* 0x00F69E3B: mov eax, dword ptr [ebp + 0x234] */
    TERRAIN_STORE(0x80, eax); /* 0x00F69E41: mov dword ptr [esp + 0x80], eax */
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F69E48: cdq  */
    { int64_t _dividend = ((int64_t)(int32_t)edx << 32) | eax; int32_t _dv = (int32_t)ebx; /* 0x00F69E49: idiv ebx */
      if (_dv && !(_dv == -1 && _dividend == INT64_MIN)) { eax = (uint32_t)((int32_t)(_dividend / _dv)); edx = (uint32_t)((int32_t)(_dividend % _dv)); }
      else { eax = 0; edx = 0; } }
    /* cmp ecx, esi */ /* 0x00F69E4B: cmp ecx, esi */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(esi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    edx = (uint32_t)LO16(eax); /* 0x00F69E4D: movzx edx, ax */
    TERRAIN_STORE(0x6C, edx); /* 0x00F69E50: mov dword ptr [esp + 0x6c], edx */
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6AC80; /* 0x00F69E54: jl 0xf6ac80 */
L_00F69E5A:
    edx = TERRAIN_READ(0x4C); /* 0x00F69E5A: mov edx, dword ptr [esp + 0x4c] */
    edi = edi; /* 0x00F69E5E: mov edi, edi */
L_00F69E60:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00F69E60: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    /* test edx, edx */ /* 0x00F69E62: test edx, edx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edx);
    _cf = 0;
    _flag_k = FK_TEST;
    TERRAIN_STORE(0x50, ecx); /* 0x00F69E64: mov dword ptr [esp + 0x50], ecx */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) != 0u)) goto L_00F6AC6F; /* 0x00F69E68: jl 0xf6ac6f */
L_00F69E6E:
    TERRAIN_STORE(0x40, 0); /* 0x00F69E6E: mov dword ptr [esp + 0x40], 0 */
L_00F69E76:
    /* cmp esi, TERRAIN_READ(0x58) */ /* 0x00F69E76: cmp esi, dword ptr [esp + 0x58] */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(TERRAIN_READ(0x58));
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    eax = ebx; /* 0x00F69E7A: mov eax, ebx */
    if (CMP_L(_flag_a, _flag_b)) goto L_00F69E83; /* 0x00F69E7C: jl 0xf69e83 */
L_00F69E7E:
    eax = 1; /* 0x00F69E7E: mov eax, 1 */
L_00F69E83:
    /* cmp TERRAIN_READ(0x40), eax */ /* 0x00F69E83: cmp dword ptr [esp + 0x40], eax */
    _flag_a = (uint32_t)(TERRAIN_READ(0x40)); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_GE(_flag_a, _flag_b)) goto L_00F6AC60; /* 0x00F69E87: jge 0xf6ac60 */
L_00F69E8D:
    TERRAIN_STORE(0x3C, 0); /* 0x00F69E8D: mov dword ptr [esp + 0x3c], 0 */
L_00F69E95:
    /* cmp ecx, edx */ /* 0x00F69E95: cmp ecx, edx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    eax = ebx; /* 0x00F69E97: mov eax, ebx */
    if (CMP_L(_flag_a, _flag_b)) goto L_00F69EA0; /* 0x00F69E99: jl 0xf69ea0 */
L_00F69E9B:
    eax = 1; /* 0x00F69E9B: mov eax, 1 */
L_00F69EA0:
    /* cmp TERRAIN_READ(0x3C), eax */ /* 0x00F69EA0: cmp dword ptr [esp + 0x3c], eax */
    _flag_a = (uint32_t)(TERRAIN_READ(0x3C)); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_GE(_flag_a, _flag_b)) goto L_00F6AC52; /* 0x00F69EA4: jge 0xf6ac52 */
L_00F69EAA:
    ebx = (uint32_t)(uint16_t)TERRAIN_READ(0x6C); /* 0x00F69EAA: movzx ebx, word ptr [esp + 0x6c] */
    ecx = TERRAIN_READ(0x50); /* 0x00F69EAF: mov ecx, dword ptr [esp + 0x50] */
    ecx = (uint32_t)((int32_t)ecx * (int32_t)TERRAIN_READ(0x70)); /* 0x00F69EB3: imul ecx, dword ptr [esp + 0x70] */
    edx = TERRAIN_READ(0x54); /* 0x00F69EB8: mov edx, dword ptr [esp + 0x54] */
    edx = (uint32_t)((int32_t)edx * (int32_t)TERRAIN_READ(0x74)); /* 0x00F69EBC: imul edx, dword ptr [esp + 0x74] */
    eax = ebx; /* 0x00F69EC1: mov eax, ebx */
    eax = (uint32_t)((int32_t)eax * (int32_t)TERRAIN_READ(0x3C)); /* 0x00F69EC3: imul eax, dword ptr [esp + 0x3c] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + ecx; /* 0x00F69EC8: add eax, ecx */
    _flag_k = FK_ADD;
    ecx = ebx; /* 0x00F69ECA: mov ecx, ebx */
    ecx = (uint32_t)((int32_t)ecx * (int32_t)TERRAIN_READ(0x40)); /* 0x00F69ECC: imul ecx, dword ptr [esp + 0x40] */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + edx; /* 0x00F69ED1: add ecx, edx */
    _flag_k = FK_ADD;
    edx = TERRAIN_READ(0x28); /* 0x00F69ED3: mov edx, dword ptr [esp + 0x28] */
    edx = MEM32(edx + 0x20); /* 0x00F69ED7: mov edx, dword ptr [edx + 0x20] */
    esi = MEM32(edx + 0x1D4); /* 0x00F69EDA: mov esi, dword ptr [edx + 0x1d4] */
    edi = MEM32(edx + 0x1D8); /* 0x00F69EE0: mov edi, dword ptr [edx + 0x1d8] */
    edx = TERRAIN_READ(0x20); /* 0x00F69EE6: mov edx, dword ptr [esp + 0x20] */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esi = esi + eax; /* 0x00F69EEA: add esi, eax */
    _flag_k = FK_ADD;
    MEM8(edx + 0x1) = (uint8_t)(LO8(ecx)); /* 0x00F69EEC: mov byte ptr [edx + 1], cl */
    MEM8(edx) = (uint8_t)(LO8(eax)); /* 0x00F69EEF: mov byte ptr [edx], al */
    eax = MEM32(ebp + 0x268); /* 0x00F69EF1: mov eax, dword ptr [ebp + 0x268] */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edi = edi + ecx; /* 0x00F69EF7: add edi, ecx */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00F69EF9: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    ecx = edi; /* 0x00F69EFB: mov ecx, edi */
    TERRAIN_STORE(0x38, esi); /* 0x00F69EFD: mov dword ptr [esp + 0x38], esi */
    edx = eax + (-0x1); /* 0x00F69F01: lea edx, [eax - 1] */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F69F10; /* 0x00F69F04: jge 0xf69f10 */
L_00F69F06:
    TERRAIN_STORE(0x38, 0); /* 0x00F69F06: mov dword ptr [esp + 0x38], 0 */
    goto L_00F69F18; /* 0x00F69F0E: jmp 0xf69f18 */
L_00F69F10:
    /* cmp esi, edx */ /* 0x00F69F10: cmp esi, edx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F69F18; /* 0x00F69F12: jl 0xf69f18 */
L_00F69F14:
    TERRAIN_STORE(0x38, edx); /* 0x00F69F14: mov dword ptr [esp + 0x38], edx */
L_00F69F18:
    edx = MEM32(ebp + 0x26C); /* 0x00F69F18: mov edx, dword ptr [ebp + 0x26c] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    edx = edx - 1; /* 0x00F69F1E: sub edx, 1 */
    _flag_k = FK_CMP;
    /* test edi, edi */ /* 0x00F69F21: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F69F29; /* 0x00F69F23: jge 0xf69f29 */
L_00F69F25:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00F69F25: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F69F2F; /* 0x00F69F27: jmp 0xf69f2f */
L_00F69F29:
    /* cmp edi, edx */ /* 0x00F69F29: cmp edi, edx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F69F2F; /* 0x00F69F2B: jl 0xf69f2f */
L_00F69F2D:
    ecx = edx; /* 0x00F69F2D: mov ecx, edx */
L_00F69F2F:
    eax = (uint32_t)((int32_t)eax * (int32_t)ecx); /* 0x00F69F2F: imul eax, ecx */
    ecx = MEM32(ebp + 0x1B4); /* 0x00F69F32: mov ecx, dword ptr [ebp + 0x1b4] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x38));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x38); /* 0x00F69F38: add eax, dword ptr [esp + 0x38] */
    _flag_k = FK_ADD;
    PUSH32(esp, 0); /* 0x00F69F3C: push 0 */
    eax = (uint32_t)MEM16(ecx + eax * 2); /* 0x00F69F3E: movzx eax, word ptr [ecx + eax*2] */
    ecx = TERRAIN_READ(0x20); /* 0x00F69F42: mov ecx, dword ptr [esp + 0x24] */
    PUSH32(esp, 0); /* 0x00F69F46: push 0 */
    PUSH32(esp, edi); /* 0x00F69F48: push edi */
    MEM8(ecx + 0x2) = (uint8_t)(LO8(eax)); /* 0x00F69F49: mov byte ptr [ecx + 2], al */
    MEM8(ecx + 0x3) = (uint8_t)(HI8(eax)); /* 0x00F69F4C: mov byte ptr [ecx + 3], ah */
    PUSH32(esp, esi); /* 0x00F69F4F: push esi */
    ecx = ebp; /* 0x00F69F50: mov ecx, ebp */
    TERRAIN_HEIGHT_CALL(); /* 0x00F69F52: call 0xdc81b0 */
    RECOMP_FLAGS_IN();
    edx = TERRAIN_READ(0x20); /* 0x00F69F57: mov edx, dword ptr [esp + 0x20] */
    eax = esi; /* 0x00F69F5B: mov eax, esi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - ebx; /* 0x00F69F5D: sub eax, ebx */
    _flag_k = FK_CMP;
    { float _v = (float)fp_pop(); *(float*)ADDR(edx + 0x4) = _v; } /* 0x00F69F5F: fstp dword ptr [edx + 4] */
    ecx = MEM32(ebp + 0x268); /* 0x00F69F62: mov ecx, dword ptr [ebp + 0x268] */
    TERRAIN_STORE(0x38, edi); /* 0x00F69F68: mov dword ptr [esp + 0x38], edi */
    ecx = ecx + (-0x1); /* 0x00F69F6C: lea ecx, [ecx - 1] */
    if (/* sub result */ CMP_NS(_flag_a, _flag_b)) goto L_00F69F75; /* 0x00F69F6F: jns 0xf69f75 */
L_00F69F71:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F69F71: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F69F7B; /* 0x00F69F73: jmp 0xf69f7b */
L_00F69F75:
    /* cmp eax, ecx */ /* 0x00F69F75: cmp eax, ecx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F69F7B; /* 0x00F69F77: jl 0xf69f7b */
L_00F69F79:
    eax = ecx; /* 0x00F69F79: mov eax, ecx */
L_00F69F7B:
    ecx = MEM32(ebp + 0x26C); /* 0x00F69F7B: mov ecx, dword ptr [ebp + 0x26c] */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + 0xFFFFFFFFu; /* 0x00F69F81: add ecx, -1 */
    _flag_k = FK_ADD;
    /* test edi, edi */ /* 0x00F69F84: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    TERRAIN_STORE(0x14, ecx); /* 0x00F69F86: mov dword ptr [esp + 0x14], ecx */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F69F96; /* 0x00F69F8A: jge 0xf69f96 */
L_00F69F8C:
    TERRAIN_STORE(0x38, 0); /* 0x00F69F8C: mov dword ptr [esp + 0x38], 0 */
    goto L_00F69F9E; /* 0x00F69F94: jmp 0xf69f9e */
L_00F69F96:
    /* cmp edi, ecx */ /* 0x00F69F96: cmp edi, ecx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F69F9E; /* 0x00F69F98: jl 0xf69f9e */
L_00F69F9A:
    TERRAIN_STORE(0x38, ecx); /* 0x00F69F9A: mov dword ptr [esp + 0x38], ecx */
L_00F69F9E:
    edx = MEM32(ebp + 0x268); /* 0x00F69F9E: mov edx, dword ptr [ebp + 0x268] */
    edx = (uint32_t)((int32_t)edx * (int32_t)TERRAIN_READ(0x38)); /* 0x00F69FA4: imul edx, dword ptr [esp + 0x38] */
    ecx = MEM32(ebp + 0x1B4); /* 0x00F69FA9: mov ecx, dword ptr [ebp + 0x1b4] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + eax; /* 0x00F69FAF: add edx, eax */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(ecx + edx * 2); /* 0x00F69FB1: movzx eax, word ptr [ecx + edx*2] */
    edx = ebx + esi; /* 0x00F69FB5: lea edx, [ebx + esi] */
    TERRAIN_STORE(0x34, edx); /* 0x00F69FB8: mov dword ptr [esp + 0x34], edx */
    edx = MEM32(ebp + 0x268); /* 0x00F69FBC: mov edx, dword ptr [ebp + 0x268] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + 0xFFFFFFFFu; /* 0x00F69FC2: add edx, -1 */
    _flag_k = FK_ADD;
    /* cmp TERRAIN_READ(0x34), 0 */ /* 0x00F69FC5: cmp dword ptr [esp + 0x34], 0 */
    _flag_a = (uint32_t)(TERRAIN_READ(0x34)); _flag_b = (uint32_t)(0);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    _xmm[3].f32[0] = (float)(int32_t)(eax); /* 0x00F69FCA: cvtsi2ss xmm3, eax */
    eax = edi; /* 0x00F69FCE: mov eax, edi */
    TERRAIN_STORE(0x68, edx); /* 0x00F69FD0: mov dword ptr [esp + 0x68], edx */
    if (CMP_GE(_flag_a, _flag_b)) goto L_00F69FE0; /* 0x00F69FD4: jge 0xf69fe0 */
L_00F69FD6:
    TERRAIN_STORE(0x34, 0); /* 0x00F69FD6: mov dword ptr [esp + 0x34], 0 */
    goto L_00F69FEE; /* 0x00F69FDE: jmp 0xf69fee */
L_00F69FE0:
    edx = TERRAIN_READ(0x68); /* 0x00F69FE0: mov edx, dword ptr [esp + 0x68] */
    /* cmp TERRAIN_READ(0x34), edx */ /* 0x00F69FE4: cmp dword ptr [esp + 0x34], edx */
    _flag_a = (uint32_t)(TERRAIN_READ(0x34)); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F69FEE; /* 0x00F69FE8: jl 0xf69fee */
L_00F69FEA:
    TERRAIN_STORE(0x34, edx); /* 0x00F69FEA: mov dword ptr [esp + 0x34], edx */
L_00F69FEE:
    /* test edi, edi */ /* 0x00F69FEE: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F69FF6; /* 0x00F69FF0: jge 0xf69ff6 */
L_00F69FF2:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F69FF2: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A000; /* 0x00F69FF4: jmp 0xf6a000 */
L_00F69FF6:
    edx = TERRAIN_READ(0x14); /* 0x00F69FF6: mov edx, dword ptr [esp + 0x14] */
    /* cmp edi, edx */ /* 0x00F69FFA: cmp edi, edx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A000; /* 0x00F69FFC: jl 0xf6a000 */
L_00F69FFE:
    eax = edx; /* 0x00F69FFE: mov eax, edx */
L_00F6A000:
    eax = (uint32_t)((int32_t)eax * (int32_t)MEM32(ebp + 0x268)); /* 0x00F6A000: imul eax, dword ptr [ebp + 0x268] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x34));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x34); /* 0x00F6A007: add eax, dword ptr [esp + 0x34] */
    _flag_k = FK_ADD;
    edx = MEM32(ebp + 0x268); /* 0x00F6A00B: mov edx, dword ptr [ebp + 0x268] */
    eax = (uint32_t)MEM16(ecx + eax * 2); /* 0x00F6A011: movzx eax, word ptr [ecx + eax*2] */
    _xmm[1].f32[0] = (float)(int32_t)(eax); /* 0x00F6A015: cvtsi2ss xmm1, eax */
    eax = edi; /* 0x00F6A019: mov eax, edi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - ebx; /* 0x00F6A01B: sub eax, ebx */
    _flag_k = FK_CMP;
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + 0xFFFFFFFFu; /* 0x00F6A01D: add edx, -1 */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00F6A020: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    TERRAIN_STORE(0x38, esi); /* 0x00F6A022: mov dword ptr [esp + 0x38], esi */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A032; /* 0x00F6A026: jge 0xf6a032 */
L_00F6A028:
    TERRAIN_STORE(0x38, 0); /* 0x00F6A028: mov dword ptr [esp + 0x38], 0 */
    goto L_00F6A03A; /* 0x00F6A030: jmp 0xf6a03a */
L_00F6A032:
    /* cmp esi, edx */ /* 0x00F6A032: cmp esi, edx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A03A; /* 0x00F6A034: jl 0xf6a03a */
L_00F6A036:
    TERRAIN_STORE(0x38, edx); /* 0x00F6A036: mov dword ptr [esp + 0x38], edx */
L_00F6A03A:
    /* test eax, eax */ /* 0x00F6A03A: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A042; /* 0x00F6A03C: jge 0xf6a042 */
L_00F6A03E:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A03E: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A04C; /* 0x00F6A040: jmp 0xf6a04c */
L_00F6A042:
    edx = TERRAIN_READ(0x14); /* 0x00F6A042: mov edx, dword ptr [esp + 0x14] */
    /* cmp eax, edx */ /* 0x00F6A046: cmp eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A04C; /* 0x00F6A048: jl 0xf6a04c */
L_00F6A04A:
    eax = edx; /* 0x00F6A04A: mov eax, edx */
L_00F6A04C:
    eax = (uint32_t)((int32_t)eax * (int32_t)MEM32(ebp + 0x268)); /* 0x00F6A04C: imul eax, dword ptr [ebp + 0x268] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x38));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x38); /* 0x00F6A053: add eax, dword ptr [esp + 0x38] */
    _flag_k = FK_ADD;
    TERRAIN_STORE(0x38, esi); /* 0x00F6A057: mov dword ptr [esp + 0x38], esi */
    edx = (uint32_t)MEM16(ecx + eax * 2); /* 0x00F6A05B: movzx edx, word ptr [ecx + eax*2] */
    eax = MEM32(ebp + 0x268); /* 0x00F6A05F: mov eax, dword ptr [ebp + 0x268] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + 0xFFFFFFFFu; /* 0x00F6A065: add eax, -1 */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00F6A068: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    _xmm[4].f32[0] = (float)(int32_t)(edx); /* 0x00F6A06A: cvtsi2ss xmm4, edx */
    edx = ebx + edi; /* 0x00F6A06E: lea edx, [ebx + edi] */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A07D; /* 0x00F6A071: jge 0xf6a07d */
L_00F6A073:
    TERRAIN_STORE(0x38, 0); /* 0x00F6A073: mov dword ptr [esp + 0x38], 0 */
    goto L_00F6A085; /* 0x00F6A07B: jmp 0xf6a085 */
L_00F6A07D:
    /* cmp esi, eax */ /* 0x00F6A07D: cmp esi, eax */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A085; /* 0x00F6A07F: jl 0xf6a085 */
L_00F6A081:
    TERRAIN_STORE(0x38, eax); /* 0x00F6A081: mov dword ptr [esp + 0x38], eax */
L_00F6A085:
    /* test edx, edx */ /* 0x00F6A085: test edx, edx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edx);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A08D; /* 0x00F6A087: jge 0xf6a08d */
L_00F6A089:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00F6A089: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A097; /* 0x00F6A08B: jmp 0xf6a097 */
L_00F6A08D:
    eax = TERRAIN_READ(0x14); /* 0x00F6A08D: mov eax, dword ptr [esp + 0x14] */
    /* cmp edx, eax */ /* 0x00F6A091: cmp edx, eax */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A097; /* 0x00F6A093: jl 0xf6a097 */
L_00F6A095:
    edx = eax; /* 0x00F6A095: mov edx, eax */
L_00F6A097:
    eax = MEM32(ebp + 0x268); /* 0x00F6A097: mov eax, dword ptr [ebp + 0x268] */
    eax = (uint32_t)((int32_t)eax * (int32_t)edx); /* 0x00F6A09D: imul eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x38));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x38); /* 0x00F6A0A0: add eax, dword ptr [esp + 0x38] */
    _flag_k = FK_ADD;
    {
        const float left = _xmm[3].f32[0];
        _xmm[3].u64[0] = MEM32(0x173D5B8); _xmm[3].u64[1] = 0;
        _xmm[2].f32[0] = (float)(int32_t)ebx;
        eax = (uint32_t)MEM16(ecx + eax * 2);
        float slopes[2];
        terrain_slopes(_xmm[1].f32[0], left, (float)(int32_t)eax, _xmm[4].f32[0],
            _xmm[2].f32[0], sse_f32(TERRAIN_READ(0x60)), sse_f32(TERRAIN_READ(0x64)),
            _xmm[3].f32[0], checking, slopes);
        _xmm[1].f32[0] = slopes[0];
        _xmm[0].f32[0] = slopes[1];
        TERRAIN_STORE(0x78, _xmm[1].u32[0]);
        eax = (uint32_t)sse_cvt_i32((double)sse_f32(TERRAIN_READ(0x78)), 1);
        ecx = TERRAIN_READ(0x20);
        MEM16(ecx + 0x8) = (uint16_t)LO16(eax);
        TERRAIN_STORE(0x7C, _xmm[0].u32[0]);
        eax = (uint32_t)sse_cvt_i32((double)sse_f32(TERRAIN_READ(0x7C)), 1);
        MEM16(ecx + 0xA) = (uint16_t)LO16(eax);
    }
    ecx = TERRAIN_READ(0x28); /* 0x00F6A100: mov ecx, dword ptr [esp + 0x28] */
    /* cmp MEM8(ecx + 0x38), 0 */ /* 0x00F6A104: cmp byte ptr [ecx + 0x38], 0 */
    _flag_a = (uint32_t)(MEM8(ecx + 0x38)) << 24; _flag_b = (uint32_t)(0) << 24;
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_NARROW(FK_CMP, 24);
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00F6AC29; /* 0x00F6A108: je 0xf6ac29 */
L_00F6A10E:
    ebx = MEM32(ebp + 0x234); /* 0x00F6A10E: mov ebx, dword ptr [ebp + 0x234] */
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00F6A114: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    /* cmp ebx, ecx */ /* 0x00F6A116: cmp ebx, ecx */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    TERRAIN_STORE(0x34, ecx); /* 0x00F6A118: mov dword ptr [esp + 0x34], ecx */
    if (CMP_LE(_flag_a, _flag_b)) goto L_00F6A14D; /* 0x00F6A11C: jle 0xf6a14d */
L_00F6A11E:
    edi = edi; /* 0x00F6A11E: mov edi, edi */
L_00F6A120:
    eax = esi; /* 0x00F6A120: mov eax, esi */
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A122: cdq  */
    { int64_t _dividend = ((int64_t)(int32_t)edx << 32) | eax; int32_t _dv = (int32_t)ebx; /* 0x00F6A123: idiv ebx */
      if (_dv && !(_dv == -1 && _dividend == INT64_MIN)) { eax = (uint32_t)((int32_t)(_dividend / _dv)); edx = (uint32_t)((int32_t)(_dividend % _dv)); }
      else { eax = 0; edx = 0; } }
    /* test edx, edx */ /* 0x00F6A125: test edx, edx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edx);
    _cf = 0;
    _flag_k = FK_TEST;
    if ((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) == 0u || (((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) != 0u)) goto L_00F6A12E; /* 0x00F6A127: jle 0xf6a12e */
L_00F6A129:
    _flag_a = (uint32_t)(TERRAIN_READ(0x34)); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    TERRAIN_STORE(0x34, TERRAIN_READ(0x34) + 1); /* 0x00F6A129: add dword ptr [esp + 0x34], 1 */
    _flag_k = FK_ADD;
L_00F6A12E:
    eax = edi; /* 0x00F6A12E: mov eax, edi */
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A130: cdq  */
    { int64_t _dividend = ((int64_t)(int32_t)edx << 32) | eax; int32_t _dv = (int32_t)ebx; /* 0x00F6A131: idiv ebx */
      if (_dv && !(_dv == -1 && _dividend == INT64_MIN)) { eax = (uint32_t)((int32_t)(_dividend / _dv)); edx = (uint32_t)((int32_t)(_dividend % _dv)); }
      else { eax = 0; edx = 0; } }
    /* test edx, edx */ /* 0x00F6A133: test edx, edx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edx);
    _cf = 0;
    _flag_k = FK_TEST;
    if ((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) == 0u || (((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) != 0u)) goto L_00F6A13A; /* 0x00F6A135: jle 0xf6a13a */
L_00F6A137:
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + 1; /* 0x00F6A137: add ecx, 1 */
    _flag_k = FK_ADD;
L_00F6A13A:
    eax = ebx; /* 0x00F6A13A: mov eax, ebx */
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A13C: cdq  */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - edx; /* 0x00F6A13D: sub eax, edx */
    _flag_k = FK_CMP;
    if (1u) _cf = (((eax) >> 0) & 1u); /* 0x00F6A13F: sar eax, 1 */
    if (1u) { _flag_a = recomp_flags_pack(((uint32_t)((int32_t)eax >> 1u)), _cf, 0, 0); _flag_b = 0; _flag_k = FK_EFLAGS; }
    eax = (uint32_t)((int32_t)eax >> 1u);
    ebx = eax; /* 0x00F6A141: mov ebx, eax */
    /* test ebx, ebx */ /* 0x00F6A143: test ebx, ebx */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(ebx);
    _cf = 0;
    _flag_k = FK_TEST;
    TERRAIN_BACKEDGE();
    if ((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) != 0u && (((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A120; /* 0x00F6A145: jg 0xf6a120 */
L_00F6A147:
    /* cmp TERRAIN_READ(0x34), ecx */ /* 0x00F6A147: cmp dword ptr [esp + 0x34], ecx */
    _flag_a = (uint32_t)(TERRAIN_READ(0x34)); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A153; /* 0x00F6A14B: jl 0xf6a153 */
L_00F6A14D:
    ebx = TERRAIN_READ(0x34); /* 0x00F6A14D: mov ebx, dword ptr [esp + 0x34] */
    goto L_00F6A155; /* 0x00F6A151: jmp 0xf6a155 */
L_00F6A153:
    ebx = ecx; /* 0x00F6A153: mov ebx, ecx */
L_00F6A155:
    /* test ebx, ebx */ /* 0x00F6A155: test ebx, ebx */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(ebx);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A17D; /* 0x00F6A157: jge 0xf6a17d */
L_00F6A159:
    PUSH32(esp, 0x01A91154u); /* 0x00F6A159: push 0x1a91154 */
    PUSH32(esp, 0x493u); /* 0x00F6A15E: push 0x493 */
    PUSH32(esp, 0x01A91158u); /* 0x00F6A163: push 0x1a91158 */
    PUSH32(esp, 0x01A91174u); /* 0x00F6A168: push 0x1a91174 */
    TERRAIN_PUBLISH(); RECOMP_CALL(sub_00B55380); TERRAIN_RELOAD(); /* 0x00F6A16D: call 0xb55380 */
    RECOMP_FLAGS_IN();
    _xmm[3].u64[0] = MEM32(0x173D5B8); _xmm[3].u64[1] = 0; /* 0x00F6A172: movss xmm3, dword ptr [0x173d5b8] */
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x10u);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 0x10u; /* 0x00F6A17A: add esp, 0x10 */
    _flag_k = FK_ADD;
L_00F6A17D:
    /* cmp ebx, 4 */ /* 0x00F6A17D: cmp ebx, 4 */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(4);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_LE(_flag_a, _flag_b)) goto L_00F6A1A6; /* 0x00F6A180: jle 0xf6a1a6 */
L_00F6A182:
    PUSH32(esp, 0x01A911B4u); /* 0x00F6A182: push 0x1a911b4 */
    PUSH32(esp, 0x494u); /* 0x00F6A187: push 0x494 */
    PUSH32(esp, 0x01A911B8u); /* 0x00F6A18C: push 0x1a911b8 */
    PUSH32(esp, 0x01A911D4u); /* 0x00F6A191: push 0x1a911d4 */
    TERRAIN_PUBLISH(); RECOMP_CALL(sub_00B55380); TERRAIN_RELOAD(); /* 0x00F6A196: call 0xb55380 */
    RECOMP_FLAGS_IN();
    _xmm[3].u64[0] = MEM32(0x173D5B8); _xmm[3].u64[1] = 0; /* 0x00F6A19B: movss xmm3, dword ptr [0x173d5b8] */
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x10u);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 0x10u; /* 0x00F6A1A3: add esp, 0x10 */
    _flag_k = FK_ADD;
L_00F6A1A6:
    /* test ebx, ebx */ /* 0x00F6A1A6: test ebx, ebx */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(ebx);
    _cf = 0;
    _flag_k = FK_TEST;
    edx = TERRAIN_READ(0x20); /* 0x00F6A1A8: mov edx, dword ptr [esp + 0x20] */
    MEM8(edx + 0xC) = (uint8_t)(LO8(ebx)); /* 0x00F6A1AC: mov byte ptr [edx + 0xc], bl */
    if (TEST_NZ(_flag_a, _flag_b)) goto L_00F6A215; /* 0x00F6A1AF: jne 0xf6a215 */
L_00F6A1B1:
    /* test esi, esi */ /* 0x00F6A1B1: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    eax = MEM32(ebp + 0x268); /* 0x00F6A1B3: mov eax, dword ptr [ebp + 0x268] */
    ecx = eax + (-0x1); /* 0x00F6A1B9: lea ecx, [eax - 1] */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A1C2; /* 0x00F6A1BC: jge 0xf6a1c2 */
L_00F6A1BE:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    esi = 0; /* 0x00F6A1BE: xor esi, esi */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A1C8; /* 0x00F6A1C0: jmp 0xf6a1c8 */
L_00F6A1C2:
    /* cmp esi, ecx */ /* 0x00F6A1C2: cmp esi, ecx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A1C8; /* 0x00F6A1C4: jl 0xf6a1c8 */
L_00F6A1C6:
    esi = ecx; /* 0x00F6A1C6: mov esi, ecx */
L_00F6A1C8:
    ecx = MEM32(ebp + 0x26C); /* 0x00F6A1C8: mov ecx, dword ptr [ebp + 0x26c] */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    ecx = ecx - 1; /* 0x00F6A1CE: sub ecx, 1 */
    _flag_k = FK_CMP;
    /* test edi, edi */ /* 0x00F6A1D1: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A1D9; /* 0x00F6A1D3: jge 0xf6a1d9 */
L_00F6A1D5:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edi = 0; /* 0x00F6A1D5: xor edi, edi */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A1DF; /* 0x00F6A1D7: jmp 0xf6a1df */
L_00F6A1D9:
    /* cmp edi, ecx */ /* 0x00F6A1D9: cmp edi, ecx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A1DF; /* 0x00F6A1DB: jl 0xf6a1df */
L_00F6A1DD:
    edi = ecx; /* 0x00F6A1DD: mov edi, ecx */
L_00F6A1DF:
    edx = TERRAIN_READ(0x28); /* 0x00F6A1DF: mov edx, dword ptr [esp + 0x28] */
    eax = (uint32_t)((int32_t)eax * (int32_t)edi); /* 0x00F6A1E3: imul eax, edi */
    ecx = MEM32(ebp + 0x1B4); /* 0x00F6A1E6: mov ecx, dword ptr [ebp + 0x1b4] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(esi);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + esi; /* 0x00F6A1EC: add eax, esi */
    _flag_k = FK_ADD;
    /* cmp MEM8(edx + 0x38), 3 */ /* 0x00F6A1EE: cmp byte ptr [edx + 0x38], 3 */
    _flag_a = (uint32_t)(MEM8(edx + 0x38)) << 24; _flag_b = (uint32_t)(3) << 24;
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_NARROW(FK_CMP, 24);
    eax = (uint32_t)MEM16(ecx + eax * 2); /* 0x00F6A1F2: movzx eax, word ptr [ecx + eax*2] */
    if (CMP_NE(_flag_a, _flag_b)) goto L_00F6AC1F; /* 0x00F6A1F6: jne 0xf6ac1f */
L_00F6A1FC:
    ecx = TERRAIN_READ(0x20); /* 0x00F6A1FC: mov ecx, dword ptr [esp + 0x20] */
    edx = (uint32_t)MEM16(ecx + 0x8); /* 0x00F6A200: movzx edx, word ptr [ecx + 8] */
    MEM16(ecx + 0x10) = (uint16_t)(LO16(edx)); /* 0x00F6A204: mov word ptr [ecx + 0x10], dx */
    edx = (uint32_t)MEM16(ecx + 0xA); /* 0x00F6A208: movzx edx, word ptr [ecx + 0xa] */
    MEM16(ecx + 0x12) = (uint16_t)(LO16(edx)); /* 0x00F6A20C: mov word ptr [ecx + 0x12], dx */
    goto L_00F6AC1F; /* 0x00F6A210: jmp 0xf6ac1f */
L_00F6A215:
    ecx = TERRAIN_READ(0x80); /* 0x00F6A215: mov ecx, dword ptr [esp + 0x80] */
    eax = ecx; /* 0x00F6A21C: mov eax, ecx */
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A21E: cdq  */
    { int64_t _dividend = ((int64_t)(int32_t)edx << 32) | eax; int32_t _dv = (int32_t)ebx; /* 0x00F6A21F: idiv ebx */
      if (_dv && !(_dv == -1 && _dividend == INT64_MIN)) { eax = (uint32_t)((int32_t)(_dividend / _dv)); edx = (uint32_t)((int32_t)(_dividend % _dv)); }
      else { eax = 0; edx = 0; } }
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ebx = ebx + ebx; /* 0x00F6A221: add ebx, ebx */
    _flag_k = FK_ADD;
    TERRAIN_STORE(0x24, eax); /* 0x00F6A223: mov dword ptr [esp + 0x24], eax */
    eax = ecx; /* 0x00F6A227: mov eax, ecx */
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A229: cdq  */
    { int64_t _dividend = ((int64_t)(int32_t)edx << 32) | eax; int32_t _dv = (int32_t)ebx; /* 0x00F6A22A: idiv ebx */
      if (_dv && !(_dv == -1 && _dividend == INT64_MIN)) { eax = (uint32_t)((int32_t)(_dividend / _dv)); edx = (uint32_t)((int32_t)(_dividend % _dv)); }
      else { eax = 0; edx = 0; } }
    ebx = TERRAIN_READ(0x24); /* 0x00F6A22C: mov ebx, dword ptr [esp + 0x24] */
    ecx = eax; /* 0x00F6A230: mov ecx, eax */
    eax = esi; /* 0x00F6A232: mov eax, esi */
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A234: cdq  */
    { int64_t _dividend = ((int64_t)(int32_t)edx << 32) | eax; int32_t _dv = (int32_t)ebx; /* 0x00F6A235: idiv ebx */
      if (_dv && !(_dv == -1 && _dividend == INT64_MIN)) { eax = (uint32_t)((int32_t)(_dividend / _dv)); edx = (uint32_t)((int32_t)(_dividend % _dv)); }
      else { eax = 0; edx = 0; } }
    eax = edi; /* 0x00F6A237: mov eax, edi */
    TERRAIN_STORE(0x34, ecx); /* 0x00F6A239: mov dword ptr [esp + 0x34], ecx */
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(edx);
    _cf = (edx) != 0;
    edx = (uint32_t)(-(int32_t)edx); /* 0x00F6A23D: neg edx */
    _flag_k = FK_CMP;
    { uint32_t _sa = edx, _sb = edx, _sc = (uint32_t)CMP_B(_flag_a, _flag_b); /* 0x00F6A23F: sbb edx, edx */
      edx = _sc ? 0xFFFFFFFFu : 0;
      _flag_a = recomp_flags_sbb(_sa, _sb, _sc); _flag_b = 0;
      _flag_k = FK_EFLAGS; _cf = _flag_a & 1u; }
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(edx);
    _cf = (edx) != 0;
    edx = (uint32_t)(-(int32_t)edx); /* 0x00F6A241: neg edx */
    _flag_k = FK_CMP;
    TERRAIN_STORE(0x44, edx); /* 0x00F6A243: mov dword ptr [esp + 0x44], edx */
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A247: cdq  */
    { int64_t _dividend = ((int64_t)(int32_t)edx << 32) | eax; int32_t _dv = (int32_t)ebx; /* 0x00F6A248: idiv ebx */
      if (_dv && !(_dv == -1 && _dividend == INT64_MIN)) { eax = (uint32_t)((int32_t)(_dividend / _dv)); edx = (uint32_t)((int32_t)(_dividend % _dv)); }
      else { eax = 0; edx = 0; } }
    eax = edi; /* 0x00F6A24A: mov eax, edi */
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(edx);
    _cf = (edx) != 0;
    edx = (uint32_t)(-(int32_t)edx); /* 0x00F6A24C: neg edx */
    _flag_k = FK_CMP;
    { uint32_t _sa = edx, _sb = edx, _sc = (uint32_t)CMP_B(_flag_a, _flag_b); /* 0x00F6A24E: sbb edx, edx */
      edx = _sc ? 0xFFFFFFFFu : 0;
      _flag_a = recomp_flags_sbb(_sa, _sb, _sc); _flag_b = 0;
      _flag_k = FK_EFLAGS; _cf = _flag_a & 1u; }
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(edx);
    _cf = (edx) != 0;
    edx = (uint32_t)(-(int32_t)edx); /* 0x00F6A250: neg edx */
    _flag_k = FK_CMP;
    /* cmp TERRAIN_READ(0x44), 0 */ /* 0x00F6A252: cmp dword ptr [esp + 0x44], 0 */
    _flag_a = (uint32_t)(TERRAIN_READ(0x44)); _flag_b = (uint32_t)(0);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    TERRAIN_STORE(0x38, edx); /* 0x00F6A257: mov dword ptr [esp + 0x38], edx */
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00F6A3C4; /* 0x00F6A25B: je 0xf6a3c4 */
L_00F6A261:
    /* cmp TERRAIN_READ(0x38), 0 */ /* 0x00F6A261: cmp dword ptr [esp + 0x38], 0 */
    _flag_a = (uint32_t)(TERRAIN_READ(0x38)); _flag_b = (uint32_t)(0);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    ebx = MEM32(ebp + 0x268); /* 0x00F6A266: mov ebx, dword ptr [ebp + 0x268] */
    TERRAIN_STORE(0x1C, ebx); /* 0x00F6A26C: mov dword ptr [esp + 0x1c], ebx */
    ebx = ebx + (-0x1); /* 0x00F6A270: lea ebx, [ebx - 1] */
    edx = esi; /* 0x00F6A273: mov edx, esi */
    TERRAIN_STORE(0x18, ebx); /* 0x00F6A275: mov dword ptr [esp + 0x18], ebx */
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00F6A324; /* 0x00F6A279: je 0xf6a324 */
L_00F6A27F:
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - ecx; /* 0x00F6A27F: sub eax, ecx */
    _flag_k = FK_CMP;
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    edx = edx - ecx; /* 0x00F6A281: sub edx, ecx */
    _flag_k = FK_CMP;
    TERRAIN_STORE(0x30, edx); /* 0x00F6A283: mov dword ptr [esp + 0x30], edx */
    if (/* sub result */ CMP_NS(_flag_a, _flag_b)) goto L_00F6A293; /* 0x00F6A287: jns 0xf6a293 */
L_00F6A289:
    TERRAIN_STORE(0x30, 0); /* 0x00F6A289: mov dword ptr [esp + 0x30], 0 */
    goto L_00F6A29B; /* 0x00F6A291: jmp 0xf6a29b */
L_00F6A293:
    /* cmp edx, ebx */ /* 0x00F6A293: cmp edx, ebx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A29B; /* 0x00F6A295: jl 0xf6a29b */
L_00F6A297:
    TERRAIN_STORE(0x30, ebx); /* 0x00F6A297: mov dword ptr [esp + 0x30], ebx */
L_00F6A29B:
    edx = MEM32(ebp + 0x26C); /* 0x00F6A29B: mov edx, dword ptr [ebp + 0x26c] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + 0xFFFFFFFFu; /* 0x00F6A2A1: add edx, -1 */
    _flag_k = FK_ADD;
    /* test eax, eax */ /* 0x00F6A2A4: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    TERRAIN_STORE(0x14, edx); /* 0x00F6A2A6: mov dword ptr [esp + 0x14], edx */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A2B0; /* 0x00F6A2AA: jge 0xf6a2b0 */
L_00F6A2AC:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A2AC: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A2B6; /* 0x00F6A2AE: jmp 0xf6a2b6 */
L_00F6A2B0:
    /* cmp eax, edx */ /* 0x00F6A2B0: cmp eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A2B6; /* 0x00F6A2B2: jl 0xf6a2b6 */
L_00F6A2B4:
    eax = edx; /* 0x00F6A2B4: mov eax, edx */
L_00F6A2B6:
    edx = MEM32(ebp + 0x268); /* 0x00F6A2B6: mov edx, dword ptr [ebp + 0x268] */
    ebx = MEM32(ebp + 0x1B4); /* 0x00F6A2BC: mov ebx, dword ptr [ebp + 0x1b4] */
    eax = (uint32_t)((int32_t)eax * (int32_t)edx); /* 0x00F6A2C2: imul eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x30));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x30); /* 0x00F6A2C5: add eax, dword ptr [esp + 0x30] */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + 0xFFFFFFFFu; /* 0x00F6A2C9: add edx, -1 */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(ebx + eax * 2); /* 0x00F6A2CC: movzx eax, word ptr [ebx + eax*2] */
    TERRAIN_STORE(0x30, eax); /* 0x00F6A2D0: mov dword ptr [esp + 0x30], eax */
    eax = ecx + edi; /* 0x00F6A2D4: lea eax, [ecx + edi] */
    TERRAIN_STORE(0x68, eax); /* 0x00F6A2D7: mov dword ptr [esp + 0x68], eax */
    eax = ecx + esi; /* 0x00F6A2DB: lea eax, [ecx + esi] */
    /* test eax, eax */ /* 0x00F6A2DE: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A2E6; /* 0x00F6A2E0: jge 0xf6a2e6 */
L_00F6A2E2:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A2E2: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A2EC; /* 0x00F6A2E4: jmp 0xf6a2ec */
L_00F6A2E6:
    /* cmp eax, edx */ /* 0x00F6A2E6: cmp eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A2EC; /* 0x00F6A2E8: jl 0xf6a2ec */
L_00F6A2EA:
    eax = edx; /* 0x00F6A2EA: mov eax, edx */
L_00F6A2EC:
    ecx = TERRAIN_READ(0x68); /* 0x00F6A2EC: mov ecx, dword ptr [esp + 0x68] */
    /* test ecx, ecx */ /* 0x00F6A2F0: test ecx, ecx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ecx);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A308; /* 0x00F6A2F2: jge 0xf6a308 */
L_00F6A2F4:
    edx = TERRAIN_READ(0x1C); /* 0x00F6A2F4: mov edx, dword ptr [esp + 0x1c] */
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00F6A2F8: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    edx = (uint32_t)((int32_t)edx * (int32_t)ecx); /* 0x00F6A2FA: imul edx, ecx */
    ecx = TERRAIN_READ(0x34); /* 0x00F6A2FD: mov ecx, dword ptr [esp + 0x34] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + eax; /* 0x00F6A301: add edx, eax */
    _flag_k = FK_ADD;
    goto L_00F6A4FD; /* 0x00F6A303: jmp 0xf6a4fd */
L_00F6A308:
    edx = TERRAIN_READ(0x14); /* 0x00F6A308: mov edx, dword ptr [esp + 0x14] */
    /* cmp ecx, edx */ /* 0x00F6A30C: cmp ecx, edx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A312; /* 0x00F6A30E: jl 0xf6a312 */
L_00F6A310:
    ecx = edx; /* 0x00F6A310: mov ecx, edx */
L_00F6A312:
    edx = TERRAIN_READ(0x1C); /* 0x00F6A312: mov edx, dword ptr [esp + 0x1c] */
    edx = (uint32_t)((int32_t)edx * (int32_t)ecx); /* 0x00F6A316: imul edx, ecx */
    ecx = TERRAIN_READ(0x34); /* 0x00F6A319: mov ecx, dword ptr [esp + 0x34] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + eax; /* 0x00F6A31D: add edx, eax */
    _flag_k = FK_ADD;
    goto L_00F6A4FD; /* 0x00F6A31F: jmp 0xf6a4fd */
L_00F6A324:
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    edx = edx - ecx; /* 0x00F6A324: sub edx, ecx */
    _flag_k = FK_CMP;
    TERRAIN_STORE(0x30, edx); /* 0x00F6A326: mov dword ptr [esp + 0x30], edx */
    if (/* sub result */ CMP_NS(_flag_a, _flag_b)) goto L_00F6A336; /* 0x00F6A32A: jns 0xf6a336 */
L_00F6A32C:
    TERRAIN_STORE(0x30, 0); /* 0x00F6A32C: mov dword ptr [esp + 0x30], 0 */
    goto L_00F6A33E; /* 0x00F6A334: jmp 0xf6a33e */
L_00F6A336:
    /* cmp edx, ebx */ /* 0x00F6A336: cmp edx, ebx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A33E; /* 0x00F6A338: jl 0xf6a33e */
L_00F6A33A:
    TERRAIN_STORE(0x30, ebx); /* 0x00F6A33A: mov dword ptr [esp + 0x30], ebx */
L_00F6A33E:
    edx = MEM32(ebp + 0x26C); /* 0x00F6A33E: mov edx, dword ptr [ebp + 0x26c] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + 0xFFFFFFFFu; /* 0x00F6A344: add edx, -1 */
    _flag_k = FK_ADD;
    /* test edi, edi */ /* 0x00F6A347: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    TERRAIN_STORE(0x14, edx); /* 0x00F6A349: mov dword ptr [esp + 0x14], edx */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A353; /* 0x00F6A34D: jge 0xf6a353 */
L_00F6A34F:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A34F: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A359; /* 0x00F6A351: jmp 0xf6a359 */
L_00F6A353:
    /* cmp edi, edx */ /* 0x00F6A353: cmp edi, edx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A359; /* 0x00F6A355: jl 0xf6a359 */
L_00F6A357:
    eax = edx; /* 0x00F6A357: mov eax, edx */
L_00F6A359:
    edx = MEM32(ebp + 0x268); /* 0x00F6A359: mov edx, dword ptr [ebp + 0x268] */
    ebx = MEM32(ebp + 0x1B4); /* 0x00F6A35F: mov ebx, dword ptr [ebp + 0x1b4] */
    eax = (uint32_t)((int32_t)eax * (int32_t)edx); /* 0x00F6A365: imul eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x30));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x30); /* 0x00F6A368: add eax, dword ptr [esp + 0x30] */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + 0xFFFFFFFFu; /* 0x00F6A36C: add edx, -1 */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(ebx + eax * 2); /* 0x00F6A36F: movzx eax, word ptr [ebx + eax*2] */
    TERRAIN_STORE(0x30, eax); /* 0x00F6A373: mov dword ptr [esp + 0x30], eax */
    eax = ecx + esi; /* 0x00F6A377: lea eax, [ecx + esi] */
    /* test eax, eax */ /* 0x00F6A37A: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    TERRAIN_STORE(0x2C, edi); /* 0x00F6A37C: mov dword ptr [esp + 0x2c], edi */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A386; /* 0x00F6A380: jge 0xf6a386 */
L_00F6A382:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A382: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A38C; /* 0x00F6A384: jmp 0xf6a38c */
L_00F6A386:
    /* cmp eax, edx */ /* 0x00F6A386: cmp eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A38C; /* 0x00F6A388: jl 0xf6a38c */
L_00F6A38A:
    eax = edx; /* 0x00F6A38A: mov eax, edx */
L_00F6A38C:
    /* test edi, edi */ /* 0x00F6A38C: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A3A8; /* 0x00F6A38E: jge 0xf6a3a8 */
L_00F6A390:
    edx = TERRAIN_READ(0x1C); /* 0x00F6A390: mov edx, dword ptr [esp + 0x1c] */
    TERRAIN_STORE(0x2C, 0); /* 0x00F6A394: mov dword ptr [esp + 0x2c], 0 */
    edx = (uint32_t)((int32_t)edx * (int32_t)TERRAIN_READ(0x2C)); /* 0x00F6A39C: imul edx, dword ptr [esp + 0x2c] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + eax; /* 0x00F6A3A1: add edx, eax */
    _flag_k = FK_ADD;
    goto L_00F6A4FD; /* 0x00F6A3A3: jmp 0xf6a4fd */
L_00F6A3A8:
    edx = TERRAIN_READ(0x14); /* 0x00F6A3A8: mov edx, dword ptr [esp + 0x14] */
    /* cmp edi, edx */ /* 0x00F6A3AC: cmp edi, edx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A3B4; /* 0x00F6A3AE: jl 0xf6a3b4 */
L_00F6A3B0:
    TERRAIN_STORE(0x2C, edx); /* 0x00F6A3B0: mov dword ptr [esp + 0x2c], edx */
L_00F6A3B4:
    edx = TERRAIN_READ(0x1C); /* 0x00F6A3B4: mov edx, dword ptr [esp + 0x1c] */
    edx = (uint32_t)((int32_t)edx * (int32_t)TERRAIN_READ(0x2C)); /* 0x00F6A3B8: imul edx, dword ptr [esp + 0x2c] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + eax; /* 0x00F6A3BD: add edx, eax */
    _flag_k = FK_ADD;
    goto L_00F6A4FD; /* 0x00F6A3BF: jmp 0xf6a4fd */
L_00F6A3C4:
    edx = MEM32(ebp + 0x268); /* 0x00F6A3C4: mov edx, dword ptr [ebp + 0x268] */
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ebx = 0; /* 0x00F6A3CA: xor ebx, ebx */
    _cf = 0;
    _flag_k = FK_TEST;
    TERRAIN_STORE(0x1C, edx); /* 0x00F6A3CC: mov dword ptr [esp + 0x1c], edx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + 0xFFFFFFFFu; /* 0x00F6A3D0: add edx, -1 */
    _flag_k = FK_ADD;
    /* cmp TERRAIN_READ(0x38), ebx */ /* 0x00F6A3D3: cmp dword ptr [esp + 0x38], ebx */
    _flag_a = (uint32_t)(TERRAIN_READ(0x38)); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    TERRAIN_STORE(0x30, esi); /* 0x00F6A3D7: mov dword ptr [esp + 0x30], esi */
    TERRAIN_STORE(0x18, edx); /* 0x00F6A3DB: mov dword ptr [esp + 0x18], edx */
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00F6A475; /* 0x00F6A3DF: je 0xf6a475 */
L_00F6A3E5:
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - ecx; /* 0x00F6A3E5: sub eax, ecx */
    _flag_k = FK_CMP;
    /* cmp esi, ebx */ /* 0x00F6A3E7: cmp esi, ebx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_GE(_flag_a, _flag_b)) goto L_00F6A3F1; /* 0x00F6A3E9: jge 0xf6a3f1 */
L_00F6A3EB:
    TERRAIN_STORE(0x30, ebx); /* 0x00F6A3EB: mov dword ptr [esp + 0x30], ebx */
    goto L_00F6A3F9; /* 0x00F6A3EF: jmp 0xf6a3f9 */
L_00F6A3F1:
    /* cmp esi, edx */ /* 0x00F6A3F1: cmp esi, edx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A3F9; /* 0x00F6A3F3: jl 0xf6a3f9 */
L_00F6A3F5:
    TERRAIN_STORE(0x30, edx); /* 0x00F6A3F5: mov dword ptr [esp + 0x30], edx */
L_00F6A3F9:
    edx = MEM32(ebp + 0x26C); /* 0x00F6A3F9: mov edx, dword ptr [ebp + 0x26c] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + 0xFFFFFFFFu; /* 0x00F6A3FF: add edx, -1 */
    _flag_k = FK_ADD;
    /* cmp eax, ebx */ /* 0x00F6A402: cmp eax, ebx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    TERRAIN_STORE(0x14, edx); /* 0x00F6A404: mov dword ptr [esp + 0x14], edx */
    if (CMP_GE(_flag_a, _flag_b)) goto L_00F6A40E; /* 0x00F6A408: jge 0xf6a40e */
L_00F6A40A:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A40A: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A414; /* 0x00F6A40C: jmp 0xf6a414 */
L_00F6A40E:
    /* cmp eax, edx */ /* 0x00F6A40E: cmp eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A414; /* 0x00F6A410: jl 0xf6a414 */
L_00F6A412:
    eax = edx; /* 0x00F6A412: mov eax, edx */
L_00F6A414:
    edx = MEM32(ebp + 0x268); /* 0x00F6A414: mov edx, dword ptr [ebp + 0x268] */
    ebx = MEM32(ebp + 0x1B4); /* 0x00F6A41A: mov ebx, dword ptr [ebp + 0x1b4] */
    eax = (uint32_t)((int32_t)eax * (int32_t)edx); /* 0x00F6A420: imul eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x30));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x30); /* 0x00F6A423: add eax, dword ptr [esp + 0x30] */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + 0xFFFFFFFFu; /* 0x00F6A427: add edx, -1 */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00F6A42A: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    eax = (uint32_t)MEM16(ebx + eax * 2); /* 0x00F6A42C: movzx eax, word ptr [ebx + eax*2] */
    TERRAIN_STORE(0x30, eax); /* 0x00F6A430: mov dword ptr [esp + 0x30], eax */
    eax = ecx + edi; /* 0x00F6A434: lea eax, [ecx + edi] */
    TERRAIN_STORE(0x68, eax); /* 0x00F6A437: mov dword ptr [esp + 0x68], eax */
    TERRAIN_STORE(0x2C, esi); /* 0x00F6A43B: mov dword ptr [esp + 0x2c], esi */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A44B; /* 0x00F6A43F: jge 0xf6a44b */
L_00F6A441:
    TERRAIN_STORE(0x2C, 0); /* 0x00F6A441: mov dword ptr [esp + 0x2c], 0 */
    goto L_00F6A453; /* 0x00F6A449: jmp 0xf6a453 */
L_00F6A44B:
    /* cmp esi, edx */ /* 0x00F6A44B: cmp esi, edx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A453; /* 0x00F6A44D: jl 0xf6a453 */
L_00F6A44F:
    TERRAIN_STORE(0x2C, edx); /* 0x00F6A44F: mov dword ptr [esp + 0x2c], edx */
L_00F6A453:
    eax = TERRAIN_READ(0x68); /* 0x00F6A453: mov eax, dword ptr [esp + 0x68] */
    /* test eax, eax */ /* 0x00F6A457: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A462; /* 0x00F6A459: jge 0xf6a462 */
L_00F6A45B:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A45B: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A4F2; /* 0x00F6A45D: jmp 0xf6a4f2 */
L_00F6A462:
    edx = TERRAIN_READ(0x14); /* 0x00F6A462: mov edx, dword ptr [esp + 0x14] */
    /* cmp eax, edx */ /* 0x00F6A466: cmp eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A4F2; /* 0x00F6A468: jl 0xf6a4f2 */
L_00F6A46E:
    eax = edx; /* 0x00F6A46E: mov eax, edx */
    goto L_00F6A4F2; /* 0x00F6A470: jmp 0xf6a4f2 */
L_00F6A475:
    /* cmp esi, ebx */ /* 0x00F6A475: cmp esi, ebx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_GE(_flag_a, _flag_b)) goto L_00F6A47F; /* 0x00F6A477: jge 0xf6a47f */
L_00F6A479:
    TERRAIN_STORE(0x30, ebx); /* 0x00F6A479: mov dword ptr [esp + 0x30], ebx */
    goto L_00F6A487; /* 0x00F6A47D: jmp 0xf6a487 */
L_00F6A47F:
    /* cmp esi, edx */ /* 0x00F6A47F: cmp esi, edx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A487; /* 0x00F6A481: jl 0xf6a487 */
L_00F6A483:
    TERRAIN_STORE(0x30, edx); /* 0x00F6A483: mov dword ptr [esp + 0x30], edx */
L_00F6A487:
    edx = MEM32(ebp + 0x26C); /* 0x00F6A487: mov edx, dword ptr [ebp + 0x26c] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + 0xFFFFFFFFu; /* 0x00F6A48D: add edx, -1 */
    _flag_k = FK_ADD;
    /* cmp edi, ebx */ /* 0x00F6A490: cmp edi, ebx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    TERRAIN_STORE(0x14, edx); /* 0x00F6A492: mov dword ptr [esp + 0x14], edx */
    if (CMP_GE(_flag_a, _flag_b)) goto L_00F6A49C; /* 0x00F6A496: jge 0xf6a49c */
L_00F6A498:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A498: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A4A2; /* 0x00F6A49A: jmp 0xf6a4a2 */
L_00F6A49C:
    /* cmp edi, edx */ /* 0x00F6A49C: cmp edi, edx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A4A2; /* 0x00F6A49E: jl 0xf6a4a2 */
L_00F6A4A0:
    eax = edx; /* 0x00F6A4A0: mov eax, edx */
L_00F6A4A2:
    edx = MEM32(ebp + 0x268); /* 0x00F6A4A2: mov edx, dword ptr [ebp + 0x268] */
    ebx = MEM32(ebp + 0x1B4); /* 0x00F6A4A8: mov ebx, dword ptr [ebp + 0x1b4] */
    eax = (uint32_t)((int32_t)eax * (int32_t)edx); /* 0x00F6A4AE: imul eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x30));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x30); /* 0x00F6A4B1: add eax, dword ptr [esp + 0x30] */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + 0xFFFFFFFFu; /* 0x00F6A4B5: add edx, -1 */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00F6A4B8: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    eax = (uint32_t)MEM16(ebx + eax * 2); /* 0x00F6A4BA: movzx eax, word ptr [ebx + eax*2] */
    TERRAIN_STORE(0x30, eax); /* 0x00F6A4BE: mov dword ptr [esp + 0x30], eax */
    TERRAIN_STORE(0x68, edi); /* 0x00F6A4C2: mov dword ptr [esp + 0x68], edi */
    TERRAIN_STORE(0x2C, esi); /* 0x00F6A4C6: mov dword ptr [esp + 0x2c], esi */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A4D6; /* 0x00F6A4CA: jge 0xf6a4d6 */
L_00F6A4CC:
    TERRAIN_STORE(0x2C, 0); /* 0x00F6A4CC: mov dword ptr [esp + 0x2c], 0 */
    goto L_00F6A4DE; /* 0x00F6A4D4: jmp 0xf6a4de */
L_00F6A4D6:
    /* cmp esi, edx */ /* 0x00F6A4D6: cmp esi, edx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A4DE; /* 0x00F6A4D8: jl 0xf6a4de */
L_00F6A4DA:
    TERRAIN_STORE(0x2C, edx); /* 0x00F6A4DA: mov dword ptr [esp + 0x2c], edx */
L_00F6A4DE:
    /* test edi, edi */ /* 0x00F6A4DE: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A4E6; /* 0x00F6A4E0: jge 0xf6a4e6 */
L_00F6A4E2:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A4E2: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A4F2; /* 0x00F6A4E4: jmp 0xf6a4f2 */
L_00F6A4E6:
    eax = TERRAIN_READ(0x14); /* 0x00F6A4E6: mov eax, dword ptr [esp + 0x14] */
    /* cmp edi, eax */ /* 0x00F6A4EA: cmp edi, eax */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_GE(_flag_a, _flag_b)) goto L_00F6A4F2; /* 0x00F6A4EC: jge 0xf6a4f2 */
L_00F6A4EE:
    eax = TERRAIN_READ(0x68); /* 0x00F6A4EE: mov eax, dword ptr [esp + 0x68] */
L_00F6A4F2:
    edx = TERRAIN_READ(0x1C); /* 0x00F6A4F2: mov edx, dword ptr [esp + 0x1c] */
    edx = (uint32_t)((int32_t)edx * (int32_t)eax); /* 0x00F6A4F6: imul edx, eax */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(TERRAIN_READ(0x2C));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + TERRAIN_READ(0x2C); /* 0x00F6A4F9: add edx, dword ptr [esp + 0x2c] */
    _flag_k = FK_ADD;
L_00F6A4FD:
    eax = (uint32_t)MEM16(ebx + edx * 2); /* 0x00F6A4FD: movzx eax, word ptr [ebx + edx*2] */
    edx = (uint32_t)(uint16_t)TERRAIN_READ(0x30); /* 0x00F6A501: movzx edx, word ptr [esp + 0x30] */
    eax = (uint32_t)LO16(eax); /* 0x00F6A506: movzx eax, ax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + edx; /* 0x00F6A509: add eax, edx */
    _flag_k = FK_ADD;
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A50B: cdq  */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - edx; /* 0x00F6A50C: sub eax, edx */
    _flag_k = FK_CMP;
    edx = TERRAIN_READ(0x28); /* 0x00F6A50E: mov edx, dword ptr [esp + 0x28] */
    if (1u) _cf = (((eax) >> 0) & 1u); /* 0x00F6A512: sar eax, 1 */
    if (1u) { _flag_a = recomp_flags_pack(((uint32_t)((int32_t)eax >> 1u)), _cf, 0, 0); _flag_b = 0; _flag_k = FK_EFLAGS; }
    eax = (uint32_t)((int32_t)eax >> 1u);
    /* cmp MEM8(edx + 0x38), 3 */ /* 0x00F6A514: cmp byte ptr [edx + 0x38], 3 */
    _flag_a = (uint32_t)(MEM8(edx + 0x38)) << 24; _flag_b = (uint32_t)(3) << 24;
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_NARROW(FK_CMP, 24);
    eax = (uint32_t)LO16(eax); /* 0x00F6A518: movzx eax, ax */
    TERRAIN_STORE(0x68, eax); /* 0x00F6A51B: mov dword ptr [esp + 0x68], eax */
    if (CMP_NE(_flag_a, _flag_b)) goto L_00F6AC1B; /* 0x00F6A51F: jne 0xf6ac1b */
L_00F6A525:
    /* cmp TERRAIN_READ(0x44), 0 */ /* 0x00F6A525: cmp dword ptr [esp + 0x44], 0 */
    _flag_a = (uint32_t)(TERRAIN_READ(0x44)); _flag_b = (uint32_t)(0);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00F6A8FD; /* 0x00F6A52A: je 0xf6a8fd */
L_00F6A530:
    /* cmp TERRAIN_READ(0x38), 0 */ /* 0x00F6A530: cmp dword ptr [esp + 0x38], 0 */
    _flag_a = (uint32_t)(TERRAIN_READ(0x38)); _flag_b = (uint32_t)(0);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00F6A773; /* 0x00F6A535: je 0xf6a773 */
L_00F6A53B:
    eax = TERRAIN_READ(0x34); /* 0x00F6A53B: mov eax, dword ptr [esp + 0x34] */
    ecx = edi; /* 0x00F6A53F: mov ecx, edi */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    ecx = ecx - eax; /* 0x00F6A541: sub ecx, eax */
    _flag_k = FK_CMP;
    ebx = esi; /* 0x00F6A543: mov ebx, esi */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    ebx = ebx - eax; /* 0x00F6A545: sub ebx, eax */
    _flag_k = FK_CMP;
    TERRAIN_STORE(0x2C, ecx); /* 0x00F6A547: mov dword ptr [esp + 0x2c], ecx */
    TERRAIN_STORE(0x38, ebx); /* 0x00F6A54B: mov dword ptr [esp + 0x38], ebx */
    TERRAIN_STORE(0x24, ebx); /* 0x00F6A54F: mov dword ptr [esp + 0x24], ebx */
    if (/* sub result */ CMP_NS(_flag_a, _flag_b)) goto L_00F6A55F; /* 0x00F6A553: jns 0xf6a55f */
L_00F6A555:
    TERRAIN_STORE(0x24, 0); /* 0x00F6A555: mov dword ptr [esp + 0x24], 0 */
    goto L_00F6A56D; /* 0x00F6A55D: jmp 0xf6a56d */
L_00F6A55F:
    edx = TERRAIN_READ(0x18); /* 0x00F6A55F: mov edx, dword ptr [esp + 0x18] */
    /* cmp TERRAIN_READ(0x24), edx */ /* 0x00F6A563: cmp dword ptr [esp + 0x24], edx */
    _flag_a = (uint32_t)(TERRAIN_READ(0x24)); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A56D; /* 0x00F6A567: jl 0xf6a56d */
L_00F6A569:
    TERRAIN_STORE(0x24, edx); /* 0x00F6A569: mov dword ptr [esp + 0x24], edx */
L_00F6A56D:
    /* test ecx, ecx */ /* 0x00F6A56D: test ecx, ecx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ecx);
    _cf = 0;
    _flag_k = FK_TEST;
    edx = TERRAIN_READ(0x14); /* 0x00F6A56F: mov edx, dword ptr [esp + 0x14] */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A579; /* 0x00F6A573: jge 0xf6a579 */
L_00F6A575:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00F6A575: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A57F; /* 0x00F6A577: jmp 0xf6a57f */
L_00F6A579:
    /* cmp ecx, edx */ /* 0x00F6A579: cmp ecx, edx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A57F; /* 0x00F6A57B: jl 0xf6a57f */
L_00F6A57D:
    ecx = edx; /* 0x00F6A57D: mov ecx, edx */
L_00F6A57F:
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + edi; /* 0x00F6A57F: add eax, edi */
    _flag_k = FK_ADD;
    /* test ebx, ebx */ /* 0x00F6A581: test ebx, ebx */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(ebx);
    _cf = 0;
    _flag_k = FK_TEST;
    TERRAIN_STORE(0x30, eax); /* 0x00F6A583: mov dword ptr [esp + 0x30], eax */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A58D; /* 0x00F6A587: jge 0xf6a58d */
L_00F6A589:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ebx = 0; /* 0x00F6A589: xor ebx, ebx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A597; /* 0x00F6A58B: jmp 0xf6a597 */
L_00F6A58D:
    edi = TERRAIN_READ(0x18); /* 0x00F6A58D: mov edi, dword ptr [esp + 0x18] */
    /* cmp ebx, edi */ /* 0x00F6A591: cmp ebx, edi */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A597; /* 0x00F6A593: jl 0xf6a597 */
L_00F6A595:
    ebx = edi; /* 0x00F6A595: mov ebx, edi */
L_00F6A597:
    /* test eax, eax */ /* 0x00F6A597: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A59F; /* 0x00F6A599: jge 0xf6a59f */
L_00F6A59B:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A59B: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A5A5; /* 0x00F6A59D: jmp 0xf6a5a5 */
L_00F6A59F:
    /* cmp eax, edx */ /* 0x00F6A59F: cmp eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A5A5; /* 0x00F6A5A1: jl 0xf6a5a5 */
L_00F6A5A3:
    eax = edx; /* 0x00F6A5A3: mov eax, edx */
L_00F6A5A5:
    edi = MEM32(ebp + 0x268); /* 0x00F6A5A5: mov edi, dword ptr [ebp + 0x268] */
    edx = MEM32(ebp + 0x1B4); /* 0x00F6A5AB: mov edx, dword ptr [ebp + 0x1b4] */
    eax = (uint32_t)((int32_t)eax * (int32_t)edi); /* 0x00F6A5B1: imul eax, edi */
    ecx = (uint32_t)((int32_t)ecx * (int32_t)edi); /* 0x00F6A5B4: imul ecx, edi */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(TERRAIN_READ(0x24));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + TERRAIN_READ(0x24); /* 0x00F6A5B7: add ecx, dword ptr [esp + 0x24] */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + ebx; /* 0x00F6A5BB: add eax, ebx */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(edx + eax * 2); /* 0x00F6A5BD: movzx eax, word ptr [edx + eax*2] */
    ecx = (uint32_t)MEM16(edx + ecx * 2); /* 0x00F6A5C1: movzx ecx, word ptr [edx + ecx*2] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + ecx; /* 0x00F6A5C5: add eax, ecx */
    _flag_k = FK_ADD;
    ecx = TERRAIN_READ(0x2C); /* 0x00F6A5C7: mov ecx, dword ptr [esp + 0x2c] */
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A5CB: cdq  */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - edx; /* 0x00F6A5CC: sub eax, edx */
    _flag_k = FK_CMP;
    edx = TERRAIN_READ(0x34); /* 0x00F6A5CE: mov edx, dword ptr [esp + 0x34] */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esi = esi + edx; /* 0x00F6A5D2: add esi, edx */
    _flag_k = FK_ADD;
    if (1u) _cf = (((eax) >> 0) & 1u); /* 0x00F6A5D4: sar eax, 1 */
    if (1u) { _flag_a = recomp_flags_pack(((uint32_t)((int32_t)eax >> 1u)), _cf, 0, 0); _flag_b = 0; _flag_k = FK_EFLAGS; }
    eax = (uint32_t)((int32_t)eax >> 1u);
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edi = edi + 0xFFFFFFFFu; /* 0x00F6A5D6: add edi, -1 */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00F6A5D9: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    _xmm[5].f32[0] = (float)(int32_t)(eax); /* 0x00F6A5DB: cvtsi2ss xmm5, eax */
    TERRAIN_STORE(0x1C, esi); /* 0x00F6A5DF: mov dword ptr [esp + 0x1c], esi */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A5E9; /* 0x00F6A5E3: jge 0xf6a5e9 */
L_00F6A5E5:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    esi = 0; /* 0x00F6A5E5: xor esi, esi */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A5EF; /* 0x00F6A5E7: jmp 0xf6a5ef */
L_00F6A5E9:
    /* cmp esi, edi */ /* 0x00F6A5E9: cmp esi, edi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A5EF; /* 0x00F6A5EB: jl 0xf6a5ef */
L_00F6A5ED:
    esi = edi; /* 0x00F6A5ED: mov esi, edi */
L_00F6A5EF:
    /* test ecx, ecx */ /* 0x00F6A5EF: test ecx, ecx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ecx);
    _cf = 0;
    _flag_k = FK_TEST;
    edi = TERRAIN_READ(0x14); /* 0x00F6A5F1: mov edi, dword ptr [esp + 0x14] */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A5FB; /* 0x00F6A5F5: jge 0xf6a5fb */
L_00F6A5F7:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00F6A5F7: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A601; /* 0x00F6A5F9: jmp 0xf6a601 */
L_00F6A5FB:
    /* cmp ecx, edi */ /* 0x00F6A5FB: cmp ecx, edi */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A601; /* 0x00F6A5FD: jl 0xf6a601 */
L_00F6A5FF:
    ecx = edi; /* 0x00F6A5FF: mov ecx, edi */
L_00F6A601:
    edx = TERRAIN_READ(0x1C); /* 0x00F6A601: mov edx, dword ptr [esp + 0x1c] */
    /* test edx, edx */ /* 0x00F6A605: test edx, edx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edx);
    _cf = 0;
    _flag_k = FK_TEST;
    eax = TERRAIN_READ(0x30); /* 0x00F6A607: mov eax, dword ptr [esp + 0x30] */
    TERRAIN_STORE(0x24, edx); /* 0x00F6A60B: mov dword ptr [esp + 0x24], edx */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A61B; /* 0x00F6A60F: jge 0xf6a61b */
L_00F6A611:
    TERRAIN_STORE(0x24, 0); /* 0x00F6A611: mov dword ptr [esp + 0x24], 0 */
    goto L_00F6A627; /* 0x00F6A619: jmp 0xf6a627 */
L_00F6A61B:
    ebx = TERRAIN_READ(0x18); /* 0x00F6A61B: mov ebx, dword ptr [esp + 0x18] */
    /* cmp edx, ebx */ /* 0x00F6A61F: cmp edx, ebx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A627; /* 0x00F6A621: jl 0xf6a627 */
L_00F6A623:
    TERRAIN_STORE(0x24, ebx); /* 0x00F6A623: mov dword ptr [esp + 0x24], ebx */
L_00F6A627:
    /* test eax, eax */ /* 0x00F6A627: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A62F; /* 0x00F6A629: jge 0xf6a62f */
L_00F6A62B:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A62B: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A635; /* 0x00F6A62D: jmp 0xf6a635 */
L_00F6A62F:
    /* cmp eax, edi */ /* 0x00F6A62F: cmp eax, edi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A635; /* 0x00F6A631: jl 0xf6a635 */
L_00F6A633:
    eax = edi; /* 0x00F6A633: mov eax, edi */
L_00F6A635:
    edi = MEM32(ebp + 0x268); /* 0x00F6A635: mov edi, dword ptr [ebp + 0x268] */
    edx = MEM32(ebp + 0x1B4); /* 0x00F6A63B: mov edx, dword ptr [ebp + 0x1b4] */
    eax = (uint32_t)((int32_t)eax * (int32_t)edi); /* 0x00F6A641: imul eax, edi */
    ecx = (uint32_t)((int32_t)ecx * (int32_t)edi); /* 0x00F6A644: imul ecx, edi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x24));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x24); /* 0x00F6A647: add eax, dword ptr [esp + 0x24] */
    _flag_k = FK_ADD;
    ebx = TERRAIN_READ(0x38); /* 0x00F6A64B: mov ebx, dword ptr [esp + 0x38] */
    eax = (uint32_t)MEM16(edx + eax * 2); /* 0x00F6A64F: movzx eax, word ptr [edx + eax*2] */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(esi);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + esi; /* 0x00F6A653: add ecx, esi */
    _flag_k = FK_ADD;
    ecx = (uint32_t)MEM16(edx + ecx * 2); /* 0x00F6A655: movzx ecx, word ptr [edx + ecx*2] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + ecx; /* 0x00F6A659: add eax, ecx */
    _flag_k = FK_ADD;
    ecx = TERRAIN_READ(0x2C); /* 0x00F6A65B: mov ecx, dword ptr [esp + 0x2c] */
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A65F: cdq  */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - edx; /* 0x00F6A660: sub eax, edx */
    _flag_k = FK_CMP;
    if (1u) _cf = (((eax) >> 0) & 1u); /* 0x00F6A662: sar eax, 1 */
    if (1u) { _flag_a = recomp_flags_pack(((uint32_t)((int32_t)eax >> 1u)), _cf, 0, 0); _flag_b = 0; _flag_k = FK_EFLAGS; }
    eax = (uint32_t)((int32_t)eax >> 1u);
    esi = ebx; /* 0x00F6A664: mov esi, ebx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edi = edi + 0xFFFFFFFFu; /* 0x00F6A666: add edi, -1 */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00F6A669: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    _xmm[1].f32[0] = (float)(int32_t)(eax); /* 0x00F6A66B: cvtsi2ss xmm1, eax */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A675; /* 0x00F6A66F: jge 0xf6a675 */
L_00F6A671:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    esi = 0; /* 0x00F6A671: xor esi, esi */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A67B; /* 0x00F6A673: jmp 0xf6a67b */
L_00F6A675:
    /* cmp esi, edi */ /* 0x00F6A675: cmp esi, edi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A67B; /* 0x00F6A677: jl 0xf6a67b */
L_00F6A679:
    esi = edi; /* 0x00F6A679: mov esi, edi */
L_00F6A67B:
    /* test ecx, ecx */ /* 0x00F6A67B: test ecx, ecx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ecx);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A683; /* 0x00F6A67D: jge 0xf6a683 */
L_00F6A67F:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00F6A67F: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A68D; /* 0x00F6A681: jmp 0xf6a68d */
L_00F6A683:
    eax = TERRAIN_READ(0x14); /* 0x00F6A683: mov eax, dword ptr [esp + 0x14] */
    /* cmp ecx, eax */ /* 0x00F6A687: cmp ecx, eax */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A68D; /* 0x00F6A689: jl 0xf6a68d */
L_00F6A68B:
    ecx = eax; /* 0x00F6A68B: mov ecx, eax */
L_00F6A68D:
    edx = TERRAIN_READ(0x1C); /* 0x00F6A68D: mov edx, dword ptr [esp + 0x1c] */
    /* test edx, edx */ /* 0x00F6A691: test edx, edx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edx);
    _cf = 0;
    _flag_k = FK_TEST;
    eax = TERRAIN_READ(0x2C); /* 0x00F6A693: mov eax, dword ptr [esp + 0x2c] */
    TERRAIN_STORE(0x38, edx); /* 0x00F6A697: mov dword ptr [esp + 0x38], edx */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A6A7; /* 0x00F6A69B: jge 0xf6a6a7 */
L_00F6A69D:
    TERRAIN_STORE(0x38, 0); /* 0x00F6A69D: mov dword ptr [esp + 0x38], 0 */
    goto L_00F6A6B3; /* 0x00F6A6A5: jmp 0xf6a6b3 */
L_00F6A6A7:
    edi = TERRAIN_READ(0x18); /* 0x00F6A6A7: mov edi, dword ptr [esp + 0x18] */
    /* cmp edx, edi */ /* 0x00F6A6AB: cmp edx, edi */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A6B3; /* 0x00F6A6AD: jl 0xf6a6b3 */
L_00F6A6AF:
    TERRAIN_STORE(0x38, edi); /* 0x00F6A6AF: mov dword ptr [esp + 0x38], edi */
L_00F6A6B3:
    /* test eax, eax */ /* 0x00F6A6B3: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A6BB; /* 0x00F6A6B5: jge 0xf6a6bb */
L_00F6A6B7:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A6B7: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A6C5; /* 0x00F6A6B9: jmp 0xf6a6c5 */
L_00F6A6BB:
    edx = TERRAIN_READ(0x14); /* 0x00F6A6BB: mov edx, dword ptr [esp + 0x14] */
    /* cmp eax, edx */ /* 0x00F6A6BF: cmp eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A6C5; /* 0x00F6A6C1: jl 0xf6a6c5 */
L_00F6A6C3:
    eax = edx; /* 0x00F6A6C3: mov eax, edx */
L_00F6A6C5:
    edi = MEM32(ebp + 0x268); /* 0x00F6A6C5: mov edi, dword ptr [ebp + 0x268] */
    edx = MEM32(ebp + 0x1B4); /* 0x00F6A6CB: mov edx, dword ptr [ebp + 0x1b4] */
    eax = (uint32_t)((int32_t)eax * (int32_t)edi); /* 0x00F6A6D1: imul eax, edi */
    ecx = (uint32_t)((int32_t)ecx * (int32_t)edi); /* 0x00F6A6D4: imul ecx, edi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x38));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x38); /* 0x00F6A6D7: add eax, dword ptr [esp + 0x38] */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(esi);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + esi; /* 0x00F6A6DB: add ecx, esi */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(edx + eax * 2); /* 0x00F6A6DD: movzx eax, word ptr [edx + eax*2] */
    edx = (uint32_t)MEM16(edx + ecx * 2); /* 0x00F6A6E1: movzx edx, word ptr [edx + ecx*2] */
    ecx = TERRAIN_READ(0x30); /* 0x00F6A6E5: mov ecx, dword ptr [esp + 0x30] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + edx; /* 0x00F6A6E9: add eax, edx */
    _flag_k = FK_ADD;
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A6EB: cdq  */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - edx; /* 0x00F6A6EC: sub eax, edx */
    _flag_k = FK_CMP;
    if (1u) _cf = (((eax) >> 0) & 1u); /* 0x00F6A6EE: sar eax, 1 */
    if (1u) { _flag_a = recomp_flags_pack(((uint32_t)((int32_t)eax >> 1u)), _cf, 0, 0); _flag_b = 0; _flag_k = FK_EFLAGS; }
    eax = (uint32_t)((int32_t)eax >> 1u);
    edx = ebx; /* 0x00F6A6F0: mov edx, ebx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edi = edi + 0xFFFFFFFFu; /* 0x00F6A6F2: add edi, -1 */
    _flag_k = FK_ADD;
    /* test edx, edx */ /* 0x00F6A6F5: test edx, edx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edx);
    _cf = 0;
    _flag_k = FK_TEST;
    _xmm[4].f32[0] = (float)(int32_t)(eax); /* 0x00F6A6F7: cvtsi2ss xmm4, eax */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A701; /* 0x00F6A6FB: jge 0xf6a701 */
L_00F6A6FD:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00F6A6FD: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A707; /* 0x00F6A6FF: jmp 0xf6a707 */
L_00F6A701:
    /* cmp edx, edi */ /* 0x00F6A701: cmp edx, edi */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A707; /* 0x00F6A703: jl 0xf6a707 */
L_00F6A705:
    edx = edi; /* 0x00F6A705: mov edx, edi */
L_00F6A707:
    /* test ecx, ecx */ /* 0x00F6A707: test ecx, ecx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ecx);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A70F; /* 0x00F6A709: jge 0xf6a70f */
L_00F6A70B:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00F6A70B: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A719; /* 0x00F6A70D: jmp 0xf6a719 */
L_00F6A70F:
    eax = TERRAIN_READ(0x14); /* 0x00F6A70F: mov eax, dword ptr [esp + 0x14] */
    /* cmp ecx, eax */ /* 0x00F6A713: cmp ecx, eax */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A719; /* 0x00F6A715: jl 0xf6a719 */
L_00F6A717:
    ecx = eax; /* 0x00F6A717: mov ecx, eax */
L_00F6A719:
    ebx = TERRAIN_READ(0x1C); /* 0x00F6A719: mov ebx, dword ptr [esp + 0x1c] */
    /* test ebx, ebx */ /* 0x00F6A71D: test ebx, ebx */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(ebx);
    _cf = 0;
    _flag_k = FK_TEST;
    eax = TERRAIN_READ(0x30); /* 0x00F6A71F: mov eax, dword ptr [esp + 0x30] */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A729; /* 0x00F6A723: jge 0xf6a729 */
L_00F6A725:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ebx = 0; /* 0x00F6A725: xor ebx, ebx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A733; /* 0x00F6A727: jmp 0xf6a733 */
L_00F6A729:
    esi = TERRAIN_READ(0x18); /* 0x00F6A729: mov esi, dword ptr [esp + 0x18] */
    /* cmp ebx, esi */ /* 0x00F6A72D: cmp ebx, esi */
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(esi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A733; /* 0x00F6A72F: jl 0xf6a733 */
L_00F6A731:
    ebx = esi; /* 0x00F6A731: mov ebx, esi */
L_00F6A733:
    /* test eax, eax */ /* 0x00F6A733: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A73B; /* 0x00F6A735: jge 0xf6a73b */
L_00F6A737:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A737: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A745; /* 0x00F6A739: jmp 0xf6a745 */
L_00F6A73B:
    esi = TERRAIN_READ(0x14); /* 0x00F6A73B: mov esi, dword ptr [esp + 0x14] */
    /* cmp eax, esi */ /* 0x00F6A73F: cmp eax, esi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(esi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A745; /* 0x00F6A741: jl 0xf6a745 */
L_00F6A743:
    eax = esi; /* 0x00F6A743: mov eax, esi */
L_00F6A745:
    esi = MEM32(ebp + 0x268); /* 0x00F6A745: mov esi, dword ptr [ebp + 0x268] */
    edi = MEM32(ebp + 0x1B4); /* 0x00F6A74B: mov edi, dword ptr [ebp + 0x1b4] */
    eax = (uint32_t)((int32_t)eax * (int32_t)esi); /* 0x00F6A751: imul eax, esi */
    ecx = (uint32_t)((int32_t)ecx * (int32_t)esi); /* 0x00F6A754: imul ecx, esi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + ebx; /* 0x00F6A757: add eax, ebx */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(edi + eax * 2); /* 0x00F6A759: movzx eax, word ptr [edi + eax*2] */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + edx; /* 0x00F6A75D: add ecx, edx */
    _flag_k = FK_ADD;
    ecx = (uint32_t)MEM16(edi + ecx * 2); /* 0x00F6A75F: movzx ecx, word ptr [edi + ecx*2] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + ecx; /* 0x00F6A763: add eax, ecx */
    _flag_k = FK_ADD;
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A765: cdq  */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - edx; /* 0x00F6A766: sub eax, edx */
    _flag_k = FK_CMP;
    if (1u) _cf = (((eax) >> 0) & 1u); /* 0x00F6A768: sar eax, 1 */
    if (1u) { _flag_a = recomp_flags_pack(((uint32_t)((int32_t)eax >> 1u)), _cf, 0, 0); _flag_b = 0; _flag_k = FK_EFLAGS; }
    eax = (uint32_t)((int32_t)eax >> 1u);
    _xmm[0].f32[0] = (float)(int32_t)(eax); /* 0x00F6A76A: cvtsi2ss xmm0, eax */
    goto L_00F6ABC1; /* 0x00F6A76E: jmp 0xf6abc1 */
L_00F6A773:
    edx = esi; /* 0x00F6A773: mov edx, esi */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    edx = edx - ecx; /* 0x00F6A775: sub edx, ecx */
    _flag_k = FK_CMP;
    eax = edi; /* 0x00F6A777: mov eax, edi */
    TERRAIN_STORE(0x38, edx); /* 0x00F6A779: mov dword ptr [esp + 0x38], edx */
    if (/* sub result */ CMP_NS(_flag_a, _flag_b)) goto L_00F6A783; /* 0x00F6A77D: jns 0xf6a783 */
L_00F6A77F:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00F6A77F: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A78D; /* 0x00F6A781: jmp 0xf6a78d */
L_00F6A783:
    ecx = TERRAIN_READ(0x18); /* 0x00F6A783: mov ecx, dword ptr [esp + 0x18] */
    /* cmp edx, ecx */ /* 0x00F6A787: cmp edx, ecx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A78D; /* 0x00F6A789: jl 0xf6a78d */
L_00F6A78B:
    edx = ecx; /* 0x00F6A78B: mov edx, ecx */
L_00F6A78D:
    /* test edi, edi */ /* 0x00F6A78D: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A795; /* 0x00F6A78F: jge 0xf6a795 */
L_00F6A791:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A791: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A79F; /* 0x00F6A793: jmp 0xf6a79f */
L_00F6A795:
    ecx = TERRAIN_READ(0x14); /* 0x00F6A795: mov ecx, dword ptr [esp + 0x14] */
    /* cmp edi, ecx */ /* 0x00F6A799: cmp edi, ecx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A79F; /* 0x00F6A79B: jl 0xf6a79f */
L_00F6A79D:
    eax = ecx; /* 0x00F6A79D: mov eax, ecx */
L_00F6A79F:
    ecx = MEM32(ebp + 0x268); /* 0x00F6A79F: mov ecx, dword ptr [ebp + 0x268] */
    eax = (uint32_t)((int32_t)eax * (int32_t)ecx); /* 0x00F6A7A5: imul eax, ecx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + edx; /* 0x00F6A7A8: add eax, edx */
    _flag_k = FK_ADD;
    edx = (uint32_t)MEM16(ebx + eax * 2); /* 0x00F6A7AA: movzx edx, word ptr [ebx + eax*2] */
    _xmm[5].f32[0] = (float)(int32_t)(edx); /* 0x00F6A7AE: cvtsi2ss xmm5, edx */
    edx = TERRAIN_READ(0x34); /* 0x00F6A7B2: mov edx, dword ptr [esp + 0x34] */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esi = esi + edx; /* 0x00F6A7B6: add esi, edx */
    _flag_k = FK_ADD;
    edx = esi; /* 0x00F6A7B8: mov edx, esi */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + 0xFFFFFFFFu; /* 0x00F6A7BA: add ecx, -1 */
    _flag_k = FK_ADD;
    /* test edx, edx */ /* 0x00F6A7BD: test edx, edx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edx);
    _cf = 0;
    _flag_k = FK_TEST;
    eax = edi; /* 0x00F6A7BF: mov eax, edi */
    TERRAIN_STORE(0x1C, esi); /* 0x00F6A7C1: mov dword ptr [esp + 0x1c], esi */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A7CB; /* 0x00F6A7C5: jge 0xf6a7cb */
L_00F6A7C7:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00F6A7C7: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A7D1; /* 0x00F6A7C9: jmp 0xf6a7d1 */
L_00F6A7CB:
    /* cmp edx, ecx */ /* 0x00F6A7CB: cmp edx, ecx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A7D1; /* 0x00F6A7CD: jl 0xf6a7d1 */
L_00F6A7CF:
    edx = ecx; /* 0x00F6A7CF: mov edx, ecx */
L_00F6A7D1:
    /* test edi, edi */ /* 0x00F6A7D1: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A7D9; /* 0x00F6A7D3: jge 0xf6a7d9 */
L_00F6A7D5:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A7D5: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A7E3; /* 0x00F6A7D7: jmp 0xf6a7e3 */
L_00F6A7D9:
    ecx = TERRAIN_READ(0x14); /* 0x00F6A7D9: mov ecx, dword ptr [esp + 0x14] */
    /* cmp edi, ecx */ /* 0x00F6A7DD: cmp edi, ecx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A7E3; /* 0x00F6A7DF: jl 0xf6a7e3 */
L_00F6A7E1:
    eax = ecx; /* 0x00F6A7E1: mov eax, ecx */
L_00F6A7E3:
    ecx = MEM32(ebp + 0x268); /* 0x00F6A7E3: mov ecx, dword ptr [ebp + 0x268] */
    eax = (uint32_t)((int32_t)eax * (int32_t)ecx); /* 0x00F6A7E9: imul eax, ecx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + edx; /* 0x00F6A7EC: add eax, edx */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(ebx + eax * 2); /* 0x00F6A7EE: movzx eax, word ptr [ebx + eax*2] */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + 0xFFFFFFFFu; /* 0x00F6A7F2: add ecx, -1 */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00F6A7F5: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    _xmm[1].f32[0] = (float)(int32_t)(eax); /* 0x00F6A7F7: cvtsi2ss xmm1, eax */
    edx = edi; /* 0x00F6A7FB: mov edx, edi */
    TERRAIN_STORE(0x30, esi); /* 0x00F6A7FD: mov dword ptr [esp + 0x30], esi */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A80D; /* 0x00F6A801: jge 0xf6a80d */
L_00F6A803:
    TERRAIN_STORE(0x30, 0); /* 0x00F6A803: mov dword ptr [esp + 0x30], 0 */
    goto L_00F6A815; /* 0x00F6A80B: jmp 0xf6a815 */
L_00F6A80D:
    /* cmp esi, ecx */ /* 0x00F6A80D: cmp esi, ecx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A815; /* 0x00F6A80F: jl 0xf6a815 */
L_00F6A811:
    TERRAIN_STORE(0x30, ecx); /* 0x00F6A811: mov dword ptr [esp + 0x30], ecx */
L_00F6A815:
    /* test edi, edi */ /* 0x00F6A815: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    ebx = TERRAIN_READ(0x14); /* 0x00F6A817: mov ebx, dword ptr [esp + 0x14] */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A821; /* 0x00F6A81B: jge 0xf6a821 */
L_00F6A81D:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00F6A81D: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A827; /* 0x00F6A81F: jmp 0xf6a827 */
L_00F6A821:
    /* cmp edi, ebx */ /* 0x00F6A821: cmp edi, ebx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A827; /* 0x00F6A823: jl 0xf6a827 */
L_00F6A825:
    edx = ebx; /* 0x00F6A825: mov edx, ebx */
L_00F6A827:
    ecx = TERRAIN_READ(0x38); /* 0x00F6A827: mov ecx, dword ptr [esp + 0x38] */
    eax = edi; /* 0x00F6A82B: mov eax, edi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x24));
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - TERRAIN_READ(0x24); /* 0x00F6A82D: sub eax, dword ptr [esp + 0x24] */
    _flag_k = FK_CMP;
    /* test ecx, ecx */ /* 0x00F6A831: test ecx, ecx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ecx);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A839; /* 0x00F6A833: jge 0xf6a839 */
L_00F6A835:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00F6A835: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A843; /* 0x00F6A837: jmp 0xf6a843 */
L_00F6A839:
    esi = TERRAIN_READ(0x18); /* 0x00F6A839: mov esi, dword ptr [esp + 0x18] */
    /* cmp ecx, esi */ /* 0x00F6A83D: cmp ecx, esi */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(esi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A843; /* 0x00F6A83F: jl 0xf6a843 */
L_00F6A841:
    ecx = esi; /* 0x00F6A841: mov ecx, esi */
L_00F6A843:
    /* test eax, eax */ /* 0x00F6A843: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A84B; /* 0x00F6A845: jge 0xf6a84b */
L_00F6A847:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A847: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A851; /* 0x00F6A849: jmp 0xf6a851 */
L_00F6A84B:
    /* cmp eax, ebx */ /* 0x00F6A84B: cmp eax, ebx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A851; /* 0x00F6A84D: jl 0xf6a851 */
L_00F6A84F:
    eax = ebx; /* 0x00F6A84F: mov eax, ebx */
L_00F6A851:
    ebx = MEM32(ebp + 0x268); /* 0x00F6A851: mov ebx, dword ptr [ebp + 0x268] */
    esi = MEM32(ebp + 0x1B4); /* 0x00F6A857: mov esi, dword ptr [ebp + 0x1b4] */
    eax = (uint32_t)((int32_t)eax * (int32_t)ebx); /* 0x00F6A85D: imul eax, ebx */
    edx = (uint32_t)((int32_t)edx * (int32_t)ebx); /* 0x00F6A860: imul edx, ebx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(TERRAIN_READ(0x30));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + TERRAIN_READ(0x30); /* 0x00F6A863: add edx, dword ptr [esp + 0x30] */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + ecx; /* 0x00F6A867: add eax, ecx */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(esi + eax * 2); /* 0x00F6A869: movzx eax, word ptr [esi + eax*2] */
    ecx = (uint32_t)MEM16(esi + edx * 2); /* 0x00F6A86D: movzx ecx, word ptr [esi + edx*2] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + ecx; /* 0x00F6A871: add eax, ecx */
    _flag_k = FK_ADD;
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A873: cdq  */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - edx; /* 0x00F6A874: sub eax, edx */
    _flag_k = FK_CMP;
    edx = TERRAIN_READ(0x38); /* 0x00F6A876: mov edx, dword ptr [esp + 0x38] */
    if (1u) _cf = (((eax) >> 0) & 1u); /* 0x00F6A87A: sar eax, 1 */
    if (1u) { _flag_a = recomp_flags_pack(((uint32_t)((int32_t)eax >> 1u)), _cf, 0, 0); _flag_b = 0; _flag_k = FK_EFLAGS; }
    eax = (uint32_t)((int32_t)eax >> 1u);
    _flag_a = (uint32_t)(ebx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ebx = ebx + 0xFFFFFFFFu; /* 0x00F6A87C: add ebx, -1 */
    _flag_k = FK_ADD;
    /* test edx, edx */ /* 0x00F6A87F: test edx, edx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edx);
    _cf = 0;
    _flag_k = FK_TEST;
    _xmm[4].f32[0] = (float)(int32_t)(eax); /* 0x00F6A881: cvtsi2ss xmm4, eax */
    ecx = edi; /* 0x00F6A885: mov ecx, edi */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A88D; /* 0x00F6A887: jge 0xf6a88d */
L_00F6A889:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00F6A889: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A893; /* 0x00F6A88B: jmp 0xf6a893 */
L_00F6A88D:
    /* cmp edx, ebx */ /* 0x00F6A88D: cmp edx, ebx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A893; /* 0x00F6A88F: jl 0xf6a893 */
L_00F6A891:
    edx = ebx; /* 0x00F6A891: mov edx, ebx */
L_00F6A893:
    /* test edi, edi */ /* 0x00F6A893: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    ebx = TERRAIN_READ(0x14); /* 0x00F6A895: mov ebx, dword ptr [esp + 0x14] */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A89F; /* 0x00F6A899: jge 0xf6a89f */
L_00F6A89B:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00F6A89B: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A8A5; /* 0x00F6A89D: jmp 0xf6a8a5 */
L_00F6A89F:
    /* cmp edi, ebx */ /* 0x00F6A89F: cmp edi, ebx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A8A5; /* 0x00F6A8A1: jl 0xf6a8a5 */
L_00F6A8A3:
    ecx = ebx; /* 0x00F6A8A3: mov ecx, ebx */
L_00F6A8A5:
    eax = TERRAIN_READ(0x24); /* 0x00F6A8A5: mov eax, dword ptr [esp + 0x24] */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edi = edi + eax; /* 0x00F6A8A9: add edi, eax */
    _flag_k = FK_ADD;
    eax = TERRAIN_READ(0x1C); /* 0x00F6A8AB: mov eax, dword ptr [esp + 0x1c] */
    /* test eax, eax */ /* 0x00F6A8AF: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A8B7; /* 0x00F6A8B1: jge 0xf6a8b7 */
L_00F6A8B3:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A8B3: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A8C1; /* 0x00F6A8B5: jmp 0xf6a8c1 */
L_00F6A8B7:
    esi = TERRAIN_READ(0x18); /* 0x00F6A8B7: mov esi, dword ptr [esp + 0x18] */
    /* cmp eax, esi */ /* 0x00F6A8BB: cmp eax, esi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(esi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A8C1; /* 0x00F6A8BD: jl 0xf6a8c1 */
L_00F6A8BF:
    eax = esi; /* 0x00F6A8BF: mov eax, esi */
L_00F6A8C1:
    /* test edi, edi */ /* 0x00F6A8C1: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A8C9; /* 0x00F6A8C3: jge 0xf6a8c9 */
L_00F6A8C5:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edi = 0; /* 0x00F6A8C5: xor edi, edi */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A8CF; /* 0x00F6A8C7: jmp 0xf6a8cf */
L_00F6A8C9:
    /* cmp edi, ebx */ /* 0x00F6A8C9: cmp edi, ebx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(ebx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A8CF; /* 0x00F6A8CB: jl 0xf6a8cf */
L_00F6A8CD:
    edi = ebx; /* 0x00F6A8CD: mov edi, ebx */
L_00F6A8CF:
    esi = MEM32(ebp + 0x268); /* 0x00F6A8CF: mov esi, dword ptr [ebp + 0x268] */
    ebx = MEM32(ebp + 0x1B4); /* 0x00F6A8D5: mov ebx, dword ptr [ebp + 0x1b4] */
    ecx = (uint32_t)((int32_t)ecx * (int32_t)esi); /* 0x00F6A8DB: imul ecx, esi */
    edi = (uint32_t)((int32_t)edi * (int32_t)esi); /* 0x00F6A8DE: imul edi, esi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edi = edi + eax; /* 0x00F6A8E1: add edi, eax */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(ebx + edi * 2); /* 0x00F6A8E3: movzx eax, word ptr [ebx + edi*2] */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + edx; /* 0x00F6A8E7: add ecx, edx */
    _flag_k = FK_ADD;
    ecx = (uint32_t)MEM16(ebx + ecx * 2); /* 0x00F6A8E9: movzx ecx, word ptr [ebx + ecx*2] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + ecx; /* 0x00F6A8ED: add eax, ecx */
    _flag_k = FK_ADD;
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A8EF: cdq  */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - edx; /* 0x00F6A8F0: sub eax, edx */
    _flag_k = FK_CMP;
    if (1u) _cf = (((eax) >> 0) & 1u); /* 0x00F6A8F2: sar eax, 1 */
    if (1u) { _flag_a = recomp_flags_pack(((uint32_t)((int32_t)eax >> 1u)), _cf, 0, 0); _flag_b = 0; _flag_k = FK_EFLAGS; }
    eax = (uint32_t)((int32_t)eax >> 1u);
    _xmm[0].f32[0] = (float)(int32_t)(eax); /* 0x00F6A8F4: cvtsi2ss xmm0, eax */
    goto L_00F6ABC1; /* 0x00F6A8F8: jmp 0xf6abc1 */
L_00F6A8FD:
    /* cmp TERRAIN_READ(0x38), 0 */ /* 0x00F6A8FD: cmp dword ptr [esp + 0x38], 0 */
    _flag_a = (uint32_t)(TERRAIN_READ(0x38)); _flag_b = (uint32_t)(0);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00F6AAB6; /* 0x00F6A902: je 0xf6aab6 */
L_00F6A908:
    edx = edi; /* 0x00F6A908: mov edx, edi */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    edx = edx - ecx; /* 0x00F6A90A: sub edx, ecx */
    _flag_k = FK_CMP;
    eax = esi; /* 0x00F6A90C: mov eax, esi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x24));
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - TERRAIN_READ(0x24); /* 0x00F6A90E: sub eax, dword ptr [esp + 0x24] */
    _flag_k = FK_CMP;
    TERRAIN_STORE(0x2C, edx); /* 0x00F6A912: mov dword ptr [esp + 0x2c], edx */
    TERRAIN_STORE(0x44, eax); /* 0x00F6A916: mov dword ptr [esp + 0x44], eax */
    if (/* sub result */ CMP_NS(_flag_a, _flag_b)) goto L_00F6A926; /* 0x00F6A91A: jns 0xf6a926 */
L_00F6A91C:
    TERRAIN_STORE(0x44, 0); /* 0x00F6A91C: mov dword ptr [esp + 0x44], 0 */
    goto L_00F6A932; /* 0x00F6A924: jmp 0xf6a932 */
L_00F6A926:
    ecx = TERRAIN_READ(0x18); /* 0x00F6A926: mov ecx, dword ptr [esp + 0x18] */
    /* cmp eax, ecx */ /* 0x00F6A92A: cmp eax, ecx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A932; /* 0x00F6A92C: jl 0xf6a932 */
L_00F6A92E:
    TERRAIN_STORE(0x44, ecx); /* 0x00F6A92E: mov dword ptr [esp + 0x44], ecx */
L_00F6A932:
    /* test edx, edx */ /* 0x00F6A932: test edx, edx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edx);
    _cf = 0;
    _flag_k = FK_TEST;
    ecx = TERRAIN_READ(0x14); /* 0x00F6A934: mov ecx, dword ptr [esp + 0x14] */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A93E; /* 0x00F6A938: jge 0xf6a93e */
L_00F6A93A:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00F6A93A: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A944; /* 0x00F6A93C: jmp 0xf6a944 */
L_00F6A93E:
    /* cmp edx, ecx */ /* 0x00F6A93E: cmp edx, ecx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A944; /* 0x00F6A940: jl 0xf6a944 */
L_00F6A942:
    edx = ecx; /* 0x00F6A942: mov edx, ecx */
L_00F6A944:
    eax = TERRAIN_READ(0x34); /* 0x00F6A944: mov eax, dword ptr [esp + 0x34] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + edi; /* 0x00F6A948: add eax, edi */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00F6A94A: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    TERRAIN_STORE(0x30, eax); /* 0x00F6A94C: mov dword ptr [esp + 0x30], eax */
    TERRAIN_STORE(0x38, esi); /* 0x00F6A950: mov dword ptr [esp + 0x38], esi */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A960; /* 0x00F6A954: jge 0xf6a960 */
L_00F6A956:
    TERRAIN_STORE(0x38, 0); /* 0x00F6A956: mov dword ptr [esp + 0x38], 0 */
    goto L_00F6A96C; /* 0x00F6A95E: jmp 0xf6a96c */
L_00F6A960:
    edi = TERRAIN_READ(0x18); /* 0x00F6A960: mov edi, dword ptr [esp + 0x18] */
    /* cmp esi, edi */ /* 0x00F6A964: cmp esi, edi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A96C; /* 0x00F6A966: jl 0xf6a96c */
L_00F6A968:
    TERRAIN_STORE(0x38, edi); /* 0x00F6A968: mov dword ptr [esp + 0x38], edi */
L_00F6A96C:
    /* test eax, eax */ /* 0x00F6A96C: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A974; /* 0x00F6A96E: jge 0xf6a974 */
L_00F6A970:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A970: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A97A; /* 0x00F6A972: jmp 0xf6a97a */
L_00F6A974:
    /* cmp eax, ecx */ /* 0x00F6A974: cmp eax, ecx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A97A; /* 0x00F6A976: jl 0xf6a97a */
L_00F6A978:
    eax = ecx; /* 0x00F6A978: mov eax, ecx */
L_00F6A97A:
    edi = MEM32(ebp + 0x268); /* 0x00F6A97A: mov edi, dword ptr [ebp + 0x268] */
    ecx = MEM32(ebp + 0x1B4); /* 0x00F6A980: mov ecx, dword ptr [ebp + 0x1b4] */
    eax = (uint32_t)((int32_t)eax * (int32_t)edi); /* 0x00F6A986: imul eax, edi */
    edx = (uint32_t)((int32_t)edx * (int32_t)edi); /* 0x00F6A989: imul edx, edi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x38));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x38); /* 0x00F6A98C: add eax, dword ptr [esp + 0x38] */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(TERRAIN_READ(0x44));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + TERRAIN_READ(0x44); /* 0x00F6A990: add edx, dword ptr [esp + 0x44] */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(ecx + eax * 2); /* 0x00F6A994: movzx eax, word ptr [ecx + eax*2] */
    ecx = (uint32_t)MEM16(ecx + edx * 2); /* 0x00F6A998: movzx ecx, word ptr [ecx + edx*2] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + ecx; /* 0x00F6A99C: add eax, ecx */
    _flag_k = FK_ADD;
    ecx = TERRAIN_READ(0x2C); /* 0x00F6A99E: mov ecx, dword ptr [esp + 0x2c] */
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6A9A2: cdq  */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - edx; /* 0x00F6A9A3: sub eax, edx */
    _flag_k = FK_CMP;
    if (1u) _cf = (((eax) >> 0) & 1u); /* 0x00F6A9A5: sar eax, 1 */
    if (1u) { _flag_a = recomp_flags_pack(((uint32_t)((int32_t)eax >> 1u)), _cf, 0, 0); _flag_b = 0; _flag_k = FK_EFLAGS; }
    eax = (uint32_t)((int32_t)eax >> 1u);
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00F6A9A7: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edi = edi + 0xFFFFFFFFu; /* 0x00F6A9A9: add edi, -1 */
    _flag_k = FK_ADD;
    /* cmp esi, edx */ /* 0x00F6A9AC: cmp esi, edx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    _xmm[5].f32[0] = (float)(int32_t)(eax); /* 0x00F6A9AE: cvtsi2ss xmm5, eax */
    TERRAIN_STORE(0x38, esi); /* 0x00F6A9B2: mov dword ptr [esp + 0x38], esi */
    if (CMP_GE(_flag_a, _flag_b)) goto L_00F6A9BE; /* 0x00F6A9B6: jge 0xf6a9be */
L_00F6A9B8:
    TERRAIN_STORE(0x38, edx); /* 0x00F6A9B8: mov dword ptr [esp + 0x38], edx */
    goto L_00F6A9C6; /* 0x00F6A9BC: jmp 0xf6a9c6 */
L_00F6A9BE:
    /* cmp esi, edi */ /* 0x00F6A9BE: cmp esi, edi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A9C6; /* 0x00F6A9C0: jl 0xf6a9c6 */
L_00F6A9C2:
    TERRAIN_STORE(0x38, edi); /* 0x00F6A9C2: mov dword ptr [esp + 0x38], edi */
L_00F6A9C6:
    /* cmp ecx, edx */ /* 0x00F6A9C6: cmp ecx, edx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_GE(_flag_a, _flag_b)) goto L_00F6A9CE; /* 0x00F6A9C8: jge 0xf6a9ce */
L_00F6A9CA:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    ecx = 0; /* 0x00F6A9CA: xor ecx, ecx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6A9D8; /* 0x00F6A9CC: jmp 0xf6a9d8 */
L_00F6A9CE:
    eax = TERRAIN_READ(0x14); /* 0x00F6A9CE: mov eax, dword ptr [esp + 0x14] */
    /* cmp ecx, eax */ /* 0x00F6A9D2: cmp ecx, eax */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A9D8; /* 0x00F6A9D4: jl 0xf6a9d8 */
L_00F6A9D6:
    ecx = eax; /* 0x00F6A9D6: mov ecx, eax */
L_00F6A9D8:
    edi = TERRAIN_READ(0x24); /* 0x00F6A9D8: mov edi, dword ptr [esp + 0x24] */
    eax = TERRAIN_READ(0x30); /* 0x00F6A9DC: mov eax, dword ptr [esp + 0x30] */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(esi);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edi = edi + esi; /* 0x00F6A9E0: add edi, esi */
    _flag_k = FK_ADD;
    /* cmp edi, edx */ /* 0x00F6A9E2: cmp edi, edx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    TERRAIN_STORE(0x44, edi); /* 0x00F6A9E4: mov dword ptr [esp + 0x44], edi */
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A9F2; /* 0x00F6A9E8: jl 0xf6a9f2 */
L_00F6A9EA:
    edx = TERRAIN_READ(0x18); /* 0x00F6A9EA: mov edx, dword ptr [esp + 0x18] */
    /* cmp edi, edx */ /* 0x00F6A9EE: cmp edi, edx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6A9F6; /* 0x00F6A9F0: jl 0xf6a9f6 */
L_00F6A9F2:
    TERRAIN_STORE(0x44, edx); /* 0x00F6A9F2: mov dword ptr [esp + 0x44], edx */
L_00F6A9F6:
    /* test eax, eax */ /* 0x00F6A9F6: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6A9FE; /* 0x00F6A9F8: jge 0xf6a9fe */
L_00F6A9FA:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6A9FA: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6AA08; /* 0x00F6A9FC: jmp 0xf6aa08 */
L_00F6A9FE:
    edx = TERRAIN_READ(0x14); /* 0x00F6A9FE: mov edx, dword ptr [esp + 0x14] */
    /* cmp eax, edx */ /* 0x00F6AA02: cmp eax, edx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6AA08; /* 0x00F6AA04: jl 0xf6aa08 */
L_00F6AA06:
    eax = edx; /* 0x00F6AA06: mov eax, edx */
L_00F6AA08:
    edi = MEM32(ebp + 0x268); /* 0x00F6AA08: mov edi, dword ptr [ebp + 0x268] */
    edx = MEM32(ebp + 0x1B4); /* 0x00F6AA0E: mov edx, dword ptr [ebp + 0x1b4] */
    eax = (uint32_t)((int32_t)eax * (int32_t)edi); /* 0x00F6AA14: imul eax, edi */
    ecx = (uint32_t)((int32_t)ecx * (int32_t)edi); /* 0x00F6AA17: imul ecx, edi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x44));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x44); /* 0x00F6AA1A: add eax, dword ptr [esp + 0x44] */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(TERRAIN_READ(0x38));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + TERRAIN_READ(0x38); /* 0x00F6AA1E: add ecx, dword ptr [esp + 0x38] */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(edx + eax * 2); /* 0x00F6AA22: movzx eax, word ptr [edx + eax*2] */
    edx = (uint32_t)MEM16(edx + ecx * 2); /* 0x00F6AA26: movzx edx, word ptr [edx + ecx*2] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + edx; /* 0x00F6AA2A: add eax, edx */
    _flag_k = FK_ADD;
    edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; /* 0x00F6AA2C: cdq  */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - edx; /* 0x00F6AA2D: sub eax, edx */
    _flag_k = FK_CMP;
    if (1u) _cf = (((eax) >> 0) & 1u); /* 0x00F6AA2F: sar eax, 1 */
    if (1u) { _flag_a = recomp_flags_pack(((uint32_t)((int32_t)eax >> 1u)), _cf, 0, 0); _flag_b = 0; _flag_k = FK_EFLAGS; }
    eax = (uint32_t)((int32_t)eax >> 1u);
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edi = edi + 0xFFFFFFFFu; /* 0x00F6AA31: add edi, -1 */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00F6AA34: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    _xmm[1].f32[0] = (float)(int32_t)(eax); /* 0x00F6AA36: cvtsi2ss xmm1, eax */
    eax = TERRAIN_READ(0x2C); /* 0x00F6AA3A: mov eax, dword ptr [esp + 0x2c] */
    edx = esi; /* 0x00F6AA3E: mov edx, esi */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6AA46; /* 0x00F6AA40: jge 0xf6aa46 */
L_00F6AA42:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00F6AA42: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6AA4C; /* 0x00F6AA44: jmp 0xf6aa4c */
L_00F6AA46:
    /* cmp esi, edi */ /* 0x00F6AA46: cmp esi, edi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6AA4C; /* 0x00F6AA48: jl 0xf6aa4c */
L_00F6AA4A:
    edx = edi; /* 0x00F6AA4A: mov edx, edi */
L_00F6AA4C:
    /* test eax, eax */ /* 0x00F6AA4C: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    edi = TERRAIN_READ(0x14); /* 0x00F6AA4E: mov edi, dword ptr [esp + 0x14] */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6AA58; /* 0x00F6AA52: jge 0xf6aa58 */
L_00F6AA54:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6AA54: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6AA5E; /* 0x00F6AA56: jmp 0xf6aa5e */
L_00F6AA58:
    /* cmp eax, edi */ /* 0x00F6AA58: cmp eax, edi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6AA5E; /* 0x00F6AA5A: jl 0xf6aa5e */
L_00F6AA5C:
    eax = edi; /* 0x00F6AA5C: mov eax, edi */
L_00F6AA5E:
    ecx = MEM32(ebp + 0x268); /* 0x00F6AA5E: mov ecx, dword ptr [ebp + 0x268] */
    eax = (uint32_t)((int32_t)eax * (int32_t)ecx); /* 0x00F6AA64: imul eax, ecx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + edx; /* 0x00F6AA67: add eax, edx */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(ebx + eax * 2); /* 0x00F6AA69: movzx eax, word ptr [ebx + eax*2] */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + 0xFFFFFFFFu; /* 0x00F6AA6D: add ecx, -1 */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00F6AA70: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    _xmm[4].f32[0] = (float)(int32_t)(eax); /* 0x00F6AA72: cvtsi2ss xmm4, eax */
    eax = TERRAIN_READ(0x30); /* 0x00F6AA76: mov eax, dword ptr [esp + 0x30] */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6AA80; /* 0x00F6AA7A: jge 0xf6aa80 */
L_00F6AA7C:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    esi = 0; /* 0x00F6AA7C: xor esi, esi */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6AA86; /* 0x00F6AA7E: jmp 0xf6aa86 */
L_00F6AA80:
    /* cmp esi, ecx */ /* 0x00F6AA80: cmp esi, ecx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6AA86; /* 0x00F6AA82: jl 0xf6aa86 */
L_00F6AA84:
    esi = ecx; /* 0x00F6AA84: mov esi, ecx */
L_00F6AA86:
    /* test eax, eax */ /* 0x00F6AA86: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6AA9E; /* 0x00F6AA88: jge 0xf6aa9e */
L_00F6AA8A:
    ecx = TERRAIN_READ(0x1C); /* 0x00F6AA8A: mov ecx, dword ptr [esp + 0x1c] */
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6AA8E: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    ecx = (uint32_t)((int32_t)ecx * (int32_t)eax); /* 0x00F6AA90: imul ecx, eax */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(esi);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + esi; /* 0x00F6AA93: add ecx, esi */
    _flag_k = FK_ADD;
    ecx = (uint32_t)MEM16(ebx + ecx * 2); /* 0x00F6AA95: movzx ecx, word ptr [ebx + ecx*2] */
    goto L_00F6ABBD; /* 0x00F6AA99: jmp 0xf6abbd */
L_00F6AA9E:
    /* cmp eax, edi */ /* 0x00F6AA9E: cmp eax, edi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edi);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6AAA4; /* 0x00F6AAA0: jl 0xf6aaa4 */
L_00F6AAA2:
    eax = edi; /* 0x00F6AAA2: mov eax, edi */
L_00F6AAA4:
    ecx = TERRAIN_READ(0x1C); /* 0x00F6AAA4: mov ecx, dword ptr [esp + 0x1c] */
    ecx = (uint32_t)((int32_t)ecx * (int32_t)eax); /* 0x00F6AAA8: imul ecx, eax */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(esi);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + esi; /* 0x00F6AAAB: add ecx, esi */
    _flag_k = FK_ADD;
    ecx = (uint32_t)MEM16(ebx + ecx * 2); /* 0x00F6AAAD: movzx ecx, word ptr [ebx + ecx*2] */
    goto L_00F6ABBD; /* 0x00F6AAB1: jmp 0xf6abbd */
L_00F6AAB6:
    ecx = esi; /* 0x00F6AAB6: mov ecx, esi */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(TERRAIN_READ(0x24));
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    ecx = ecx - TERRAIN_READ(0x24); /* 0x00F6AAB8: sub ecx, dword ptr [esp + 0x24] */
    _flag_k = FK_CMP;
    eax = edi; /* 0x00F6AABC: mov eax, edi */
    TERRAIN_STORE(0x44, ecx); /* 0x00F6AABE: mov dword ptr [esp + 0x44], ecx */
    if (/* sub result */ CMP_NS(_flag_a, _flag_b)) goto L_00F6AACE; /* 0x00F6AAC2: jns 0xf6aace */
L_00F6AAC4:
    TERRAIN_STORE(0x44, 0); /* 0x00F6AAC4: mov dword ptr [esp + 0x44], 0 */
    goto L_00F6AADA; /* 0x00F6AACC: jmp 0xf6aada */
L_00F6AACE:
    edx = TERRAIN_READ(0x18); /* 0x00F6AACE: mov edx, dword ptr [esp + 0x18] */
    /* cmp ecx, edx */ /* 0x00F6AAD2: cmp ecx, edx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6AADA; /* 0x00F6AAD4: jl 0xf6aada */
L_00F6AAD6:
    TERRAIN_STORE(0x44, edx); /* 0x00F6AAD6: mov dword ptr [esp + 0x44], edx */
L_00F6AADA:
    /* test edi, edi */ /* 0x00F6AADA: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6AAE2; /* 0x00F6AADC: jge 0xf6aae2 */
L_00F6AADE:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6AADE: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6AAEC; /* 0x00F6AAE0: jmp 0xf6aaec */
L_00F6AAE2:
    ecx = TERRAIN_READ(0x14); /* 0x00F6AAE2: mov ecx, dword ptr [esp + 0x14] */
    /* cmp edi, ecx */ /* 0x00F6AAE6: cmp edi, ecx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6AAEC; /* 0x00F6AAE8: jl 0xf6aaec */
L_00F6AAEA:
    eax = ecx; /* 0x00F6AAEA: mov eax, ecx */
L_00F6AAEC:
    ecx = MEM32(ebp + 0x268); /* 0x00F6AAEC: mov ecx, dword ptr [ebp + 0x268] */
    eax = (uint32_t)((int32_t)eax * (int32_t)ecx); /* 0x00F6AAF2: imul eax, ecx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x44));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x44); /* 0x00F6AAF5: add eax, dword ptr [esp + 0x44] */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + 0xFFFFFFFFu; /* 0x00F6AAF9: add ecx, -1 */
    _flag_k = FK_ADD;
    edx = (uint32_t)MEM16(ebx + eax * 2); /* 0x00F6AAFC: movzx edx, word ptr [ebx + eax*2] */
    _xmm[5].f32[0] = (float)(int32_t)(edx); /* 0x00F6AB00: cvtsi2ss xmm5, edx */
    edx = TERRAIN_READ(0x24); /* 0x00F6AB04: mov edx, dword ptr [esp + 0x24] */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(esi);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edx = edx + esi; /* 0x00F6AB08: add edx, esi */
    _flag_k = FK_ADD;
    /* test edx, edx */ /* 0x00F6AB0A: test edx, edx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(edx);
    _cf = 0;
    _flag_k = FK_TEST;
    eax = edi; /* 0x00F6AB0C: mov eax, edi */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6AB14; /* 0x00F6AB0E: jge 0xf6ab14 */
L_00F6AB10:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edx = 0; /* 0x00F6AB10: xor edx, edx */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6AB1A; /* 0x00F6AB12: jmp 0xf6ab1a */
L_00F6AB14:
    /* cmp edx, ecx */ /* 0x00F6AB14: cmp edx, ecx */
    _flag_a = (uint32_t)(edx); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6AB1A; /* 0x00F6AB16: jl 0xf6ab1a */
L_00F6AB18:
    edx = ecx; /* 0x00F6AB18: mov edx, ecx */
L_00F6AB1A:
    /* test edi, edi */ /* 0x00F6AB1A: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6AB22; /* 0x00F6AB1C: jge 0xf6ab22 */
L_00F6AB1E:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6AB1E: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6AB2C; /* 0x00F6AB20: jmp 0xf6ab2c */
L_00F6AB22:
    ecx = TERRAIN_READ(0x14); /* 0x00F6AB22: mov ecx, dword ptr [esp + 0x14] */
    /* cmp edi, ecx */ /* 0x00F6AB26: cmp edi, ecx */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6AB2C; /* 0x00F6AB28: jl 0xf6ab2c */
L_00F6AB2A:
    eax = ecx; /* 0x00F6AB2A: mov eax, ecx */
L_00F6AB2C:
    ecx = MEM32(ebp + 0x268); /* 0x00F6AB2C: mov ecx, dword ptr [ebp + 0x268] */
    eax = (uint32_t)((int32_t)eax * (int32_t)ecx); /* 0x00F6AB32: imul eax, ecx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + edx; /* 0x00F6AB35: add eax, edx */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(ebx + eax * 2); /* 0x00F6AB37: movzx eax, word ptr [ebx + eax*2] */
    edx = TERRAIN_READ(0x24); /* 0x00F6AB3B: mov edx, dword ptr [esp + 0x24] */
    _xmm[1].f32[0] = (float)(int32_t)(eax); /* 0x00F6AB3F: cvtsi2ss xmm1, eax */
    eax = edi; /* 0x00F6AB43: mov eax, edi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    eax = eax - edx; /* 0x00F6AB45: sub eax, edx */
    _flag_k = FK_CMP;
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + 0xFFFFFFFFu; /* 0x00F6AB47: add ecx, -1 */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00F6AB4A: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    TERRAIN_STORE(0x44, esi); /* 0x00F6AB4C: mov dword ptr [esp + 0x44], esi */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6AB5C; /* 0x00F6AB50: jge 0xf6ab5c */
L_00F6AB52:
    TERRAIN_STORE(0x44, 0); /* 0x00F6AB52: mov dword ptr [esp + 0x44], 0 */
    goto L_00F6AB64; /* 0x00F6AB5A: jmp 0xf6ab64 */
L_00F6AB5C:
    /* cmp esi, ecx */ /* 0x00F6AB5C: cmp esi, ecx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6AB64; /* 0x00F6AB5E: jl 0xf6ab64 */
L_00F6AB60:
    TERRAIN_STORE(0x44, ecx); /* 0x00F6AB60: mov dword ptr [esp + 0x44], ecx */
L_00F6AB64:
    /* test eax, eax */ /* 0x00F6AB64: test eax, eax */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(eax);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6AB6C; /* 0x00F6AB66: jge 0xf6ab6c */
L_00F6AB68:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    eax = 0; /* 0x00F6AB68: xor eax, eax */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6AB76; /* 0x00F6AB6A: jmp 0xf6ab76 */
L_00F6AB6C:
    ecx = TERRAIN_READ(0x14); /* 0x00F6AB6C: mov ecx, dword ptr [esp + 0x14] */
    /* cmp eax, ecx */ /* 0x00F6AB70: cmp eax, ecx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6AB76; /* 0x00F6AB72: jl 0xf6ab76 */
L_00F6AB74:
    eax = ecx; /* 0x00F6AB74: mov eax, ecx */
L_00F6AB76:
    ecx = MEM32(ebp + 0x268); /* 0x00F6AB76: mov ecx, dword ptr [ebp + 0x268] */
    eax = (uint32_t)((int32_t)eax * (int32_t)ecx); /* 0x00F6AB7C: imul eax, ecx */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(TERRAIN_READ(0x44));
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + TERRAIN_READ(0x44); /* 0x00F6AB7F: add eax, dword ptr [esp + 0x44] */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    edi = edi + edx; /* 0x00F6AB83: add edi, edx */
    _flag_k = FK_ADD;
    eax = (uint32_t)MEM16(ebx + eax * 2); /* 0x00F6AB85: movzx eax, word ptr [ebx + eax*2] */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(0xFFFFFFFFu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + 0xFFFFFFFFu; /* 0x00F6AB89: add ecx, -1 */
    _flag_k = FK_ADD;
    /* test esi, esi */ /* 0x00F6AB8C: test esi, esi */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(esi);
    _cf = 0;
    _flag_k = FK_TEST;
    _xmm[4].f32[0] = (float)(int32_t)(eax); /* 0x00F6AB8E: cvtsi2ss xmm4, eax */
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6AB98; /* 0x00F6AB92: jge 0xf6ab98 */
L_00F6AB94:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    esi = 0; /* 0x00F6AB94: xor esi, esi */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6AB9E; /* 0x00F6AB96: jmp 0xf6ab9e */
L_00F6AB98:
    /* cmp esi, ecx */ /* 0x00F6AB98: cmp esi, ecx */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(ecx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6AB9E; /* 0x00F6AB9A: jl 0xf6ab9e */
L_00F6AB9C:
    esi = ecx; /* 0x00F6AB9C: mov esi, ecx */
L_00F6AB9E:
    /* test edi, edi */ /* 0x00F6AB9E: test edi, edi */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(edi);
    _cf = 0;
    _flag_k = FK_TEST;
    if (((((uint32_t)(_flag_a) & (uint32_t)(_flag_b)) & 0x80000000u) == 0u)) goto L_00F6ABA6; /* 0x00F6ABA0: jge 0xf6aba6 */
L_00F6ABA2:
    _flag_a = (uint32_t)(0); _flag_b = (uint32_t)(0);
    edi = 0; /* 0x00F6ABA2: xor edi, edi */
    _cf = 0;
    _flag_k = FK_TEST;
    goto L_00F6ABB0; /* 0x00F6ABA4: jmp 0xf6abb0 */
L_00F6ABA6:
    eax = TERRAIN_READ(0x14); /* 0x00F6ABA6: mov eax, dword ptr [esp + 0x14] */
    /* cmp edi, eax */ /* 0x00F6ABAA: cmp edi, eax */
    _flag_a = (uint32_t)(edi); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_L(_flag_a, _flag_b)) goto L_00F6ABB0; /* 0x00F6ABAC: jl 0xf6abb0 */
L_00F6ABAE:
    edi = eax; /* 0x00F6ABAE: mov edi, eax */
L_00F6ABB0:
    eax = TERRAIN_READ(0x1C); /* 0x00F6ABB0: mov eax, dword ptr [esp + 0x1c] */
    eax = (uint32_t)((int32_t)eax * (int32_t)edi); /* 0x00F6ABB4: imul eax, edi */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(esi);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    eax = eax + esi; /* 0x00F6ABB7: add eax, esi */
    _flag_k = FK_ADD;
    ecx = (uint32_t)MEM16(ebx + eax * 2); /* 0x00F6ABB9: movzx ecx, word ptr [ebx + eax*2] */
L_00F6ABBD:
    _xmm[0].f32[0] = (float)(int32_t)(ecx); /* 0x00F6ABBD: cvtsi2ss xmm0, ecx */
L_00F6ABC1:
    _xmm[2].f32[0] = (float)(int32_t)TERRAIN_READ(0x34);
    {
        float slopes[2];
        terrain_slopes(_xmm[1].f32[0], _xmm[5].f32[0], _xmm[0].f32[0], _xmm[4].f32[0],
            _xmm[2].f32[0], sse_f32(TERRAIN_READ(0x60)), sse_f32(TERRAIN_READ(0x64)),
            _xmm[3].f32[0], checking, slopes);
        _xmm[1].f32[0] = slopes[0]; _xmm[0].f32[0] = slopes[1];
    }
    TERRAIN_STORE(0x84, _xmm[1].u32[0]);
    eax = (uint32_t)sse_cvt_i32((double)sse_f32(TERRAIN_READ(0x84)), 1);
    ecx = TERRAIN_READ(0x20);
    MEM16(ecx + 0x10) = (uint16_t)LO16(eax);
    TERRAIN_STORE(0x88, _xmm[0].u32[0]);
    eax = (uint32_t)sse_cvt_i32((double)sse_f32(TERRAIN_READ(0x88)), 1);
    MEM16(ecx + 0x12) = (uint16_t)LO16(eax);
L_00F6AC1B:
    eax = TERRAIN_READ(0x68); /* 0x00F6AC1B: mov eax, dword ptr [esp + 0x68] */
L_00F6AC1F:
    ecx = TERRAIN_READ(0x20); /* 0x00F6AC1F: mov ecx, dword ptr [esp + 0x20] */
    MEM8(ecx + 0xE) = (uint8_t)(LO8(eax)); /* 0x00F6AC23: mov byte ptr [ecx + 0xe], al */
    MEM8(ecx + 0xF) = (uint8_t)(HI8(eax)); /* 0x00F6AC26: mov byte ptr [ecx + 0xf], ah */
L_00F6AC29:
    edx = TERRAIN_READ(0x48); /* 0x00F6AC29: mov edx, dword ptr [esp + 0x48] */
    _flag_a = (uint32_t)(TERRAIN_READ(0x20)); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    TERRAIN_STORE(0x20, TERRAIN_READ(0x20) + edx); /* 0x00F6AC2D: add dword ptr [esp + 0x20], edx */
    _flag_k = FK_ADD;
    ecx = TERRAIN_READ(0x50); /* 0x00F6AC31: mov ecx, dword ptr [esp + 0x50] */
    edx = TERRAIN_READ(0x4C); /* 0x00F6AC35: mov edx, dword ptr [esp + 0x4c] */
    ebx = MEM32(esp + 0xA4); /* 0x00F6AC39: mov ebx, dword ptr [esp + 0xa4] */
    eax = 1; /* 0x00F6AC40: mov eax, 1 */
    _flag_a = (uint32_t)(TERRAIN_READ(0x5C)); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    TERRAIN_STORE(0x5C, TERRAIN_READ(0x5C) + eax); /* 0x00F6AC45: add dword ptr [esp + 0x5c], eax */
    _flag_k = FK_ADD;
    _flag_a = (uint32_t)(TERRAIN_READ(0x3C)); _flag_b = (uint32_t)(eax);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    TERRAIN_STORE(0x3C, TERRAIN_READ(0x3C) + eax); /* 0x00F6AC49: add dword ptr [esp + 0x3c], eax */
    _flag_k = FK_ADD;
    TERRAIN_BACKEDGE();
    goto L_00F69E95; /* 0x00F6AC4D: jmp 0xf69e95 */
L_00F6AC52:
    _flag_a = (uint32_t)(TERRAIN_READ(0x40)); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    TERRAIN_STORE(0x40, TERRAIN_READ(0x40) + 1); /* 0x00F6AC52: add dword ptr [esp + 0x40], 1 */
    _flag_k = FK_ADD;
    esi = TERRAIN_READ(0x54); /* 0x00F6AC57: mov esi, dword ptr [esp + 0x54] */
    TERRAIN_BACKEDGE();
    goto L_00F69E76; /* 0x00F6AC5B: jmp 0xf69e76 */
L_00F6AC60:
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    ecx = ecx + 1; /* 0x00F6AC60: add ecx, 1 */
    _flag_k = FK_ADD;
    /* cmp ecx, edx */ /* 0x00F6AC63: cmp ecx, edx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(edx);
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    TERRAIN_STORE(0x50, ecx); /* 0x00F6AC65: mov dword ptr [esp + 0x50], ecx */
    TERRAIN_BACKEDGE();
    if (CMP_LE(_flag_a, _flag_b)) goto L_00F69E6E; /* 0x00F6AC69: jle 0xf69e6e */
L_00F6AC6F:
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(1);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esi = esi + 1; /* 0x00F6AC6F: add esi, 1 */
    _flag_k = FK_ADD;
    /* cmp esi, TERRAIN_READ(0x58) */ /* 0x00F6AC72: cmp esi, dword ptr [esp + 0x58] */
    _flag_a = (uint32_t)(esi); _flag_b = (uint32_t)(TERRAIN_READ(0x58));
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    TERRAIN_STORE(0x54, esi); /* 0x00F6AC76: mov dword ptr [esp + 0x54], esi */
    TERRAIN_BACKEDGE();
    if (CMP_LE(_flag_a, _flag_b)) goto L_00F69E60; /* 0x00F6AC7A: jle 0xf69e60 */
L_00F6AC80:
    TERRAIN_PUBLISH();
    edi = MEM32(esp + 0x28); /* 0x00F6AC80: mov edi, dword ptr [esp + 0x28] */
    eax = MEM32(esp + 0x5C); /* 0x00F6AC84: mov eax, dword ptr [esp + 0x5c] */
    /* cmp eax, MEM32(edi + 0x30) */ /* 0x00F6AC88: cmp eax, dword ptr [edi + 0x30] */
    _flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(MEM32(edi + 0x30));
    _cf = (uint32_t)CMP_B(_flag_a, _flag_b);
    _flag_k = FK_CMP;
    if (CMP_EQ(_flag_a, _flag_b)) goto L_00F6ACA9; /* 0x00F6AC8B: je 0xf6aca9 */
L_00F6AC8D:
    PUSH32(esp, 0x01A91220u); /* 0x00F6AC8D: push 0x1a91220 */
    PUSH32(esp, 0x50Cu); /* 0x00F6AC92: push 0x50c */
    PUSH32(esp, 0x01A91224u); /* 0x00F6AC97: push 0x1a91224 */
    PUSH32(esp, 0x01A91240u); /* 0x00F6AC9C: push 0x1a91240 */
    RECOMP_CALL(sub_00B55380); /* 0x00F6ACA1: call 0xb55380 */
    RECOMP_FLAGS_IN();
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x10u);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 0x10u; /* 0x00F6ACA6: add esp, 0x10 */
    _flag_k = FK_ADD;
L_00F6ACA9:
    ecx = MEM32(0x1DEB3E8); /* 0x00F6ACA9: mov ecx, dword ptr [0x1deb3e8] */
    /* test ecx, ecx */ /* 0x00F6ACAF: test ecx, ecx */
    _flag_a = (uint32_t)(ecx); _flag_b = (uint32_t)(ecx);
    _cf = 0;
    _flag_k = FK_TEST;
    esi = MEM32(edi + 0x14); /* 0x00F6ACB1: mov esi, dword ptr [edi + 0x14] */
    if (TEST_NZ(_flag_a, _flag_b)) goto L_00F6ACD5; /* 0x00F6ACB4: jne 0xf6acd5 */
L_00F6ACB6:
    PUSH32(esp, 0x0173421Cu); /* 0x00F6ACB6: push 0x173421c */
    PUSH32(esp, 0x7Cu); /* 0x00F6ACBB: push 0x7c */
    PUSH32(esp, 0x01734390u); /* 0x00F6ACBD: push 0x1734390 */
    PUSH32(esp, 0x01734384u); /* 0x00F6ACC2: push 0x1734384 */
    RECOMP_CALL(sub_00B55380); /* 0x00F6ACC7: call 0xb55380 */
    RECOMP_FLAGS_IN();
    ecx = MEM32(0x1DEB3E8); /* 0x00F6ACCC: mov ecx, dword ptr [0x1deb3e8] */
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x10u);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 0x10u; /* 0x00F6ACD2: add esp, 0x10 */
    _flag_k = FK_ADD;
L_00F6ACD5:
    edx = MEM32(ecx); /* 0x00F6ACD5: mov edx, dword ptr [ecx] */
    eax = MEM32(edx + 0x3C); /* 0x00F6ACD7: mov eax, dword ptr [edx + 0x3c] */
    PUSH32(esp, esi); /* 0x00F6ACDA: push esi */
    RECOMP_ICALL(eax); /* 0x00F6ACDB: call eax */
    RECOMP_FLAGS_IN();
    ecx = esp + 0x8C; /* 0x00F6ACDD: lea ecx, [esp + 0x8c] */
    MEM32(edi + 0x2C) = ebx; /* 0x00F6ACE4: mov dword ptr [edi + 0x2c], ebx */
    MEM32(edi + 0x34) = 0; /* 0x00F6ACE7: mov dword ptr [edi + 0x34], 0 */
    MEM32(esp + 0x9C) = 0xFFFFFFFFu; /* 0x00F6ACEE: mov dword ptr [esp + 0x9c], 0xffffffff */
    RECOMP_CALL(sub_00405190); /* 0x00F6ACF9: call 0x405190 */
    RECOMP_FLAGS_IN();
    eax = 1; /* 0x00F6ACFE: mov eax, 1 */
    ecx = MEM32(esp + 0x94); /* 0x00F6AD03: mov ecx, dword ptr [esp + 0x94] */
    MEM32(FS_BASE + (0)) = ecx; /* 0x00F6AD0A: mov dword ptr fs:[0], ecx */
    ecx = POP32_VAL(esp); /* 0x00F6AD11: pop ecx */
    edi = POP32_VAL(esp); /* 0x00F6AD12: pop edi */
    esi = POP32_VAL(esp); /* 0x00F6AD13: pop esi */
    ebp = POP32_VAL(esp); /* 0x00F6AD14: pop ebp */
    ebx = POP32_VAL(esp); /* 0x00F6AD15: pop ebx */
    _flag_a = (uint32_t)(esp); _flag_b = (uint32_t)(0x8Cu);
    _cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);
    esp = esp + 0x8Cu; /* 0x00F6AD16: add esp, 0x8c */
    _flag_k = FK_ADD;
    RECOMP_FLAGS_OUT(); esp += 8; { RECOMP_REGS_OUT(); return; } /* 0x00F6AD1C: ret 4 */
    RECOMP_REGS_OUT();
}
/* END PINNED TERRAIN BODY */
#pragma clang diagnostic pop

static __attribute__((cold, noinline)) void terrain_checked_run(void) { terrain_body(1); }
static void guest_terrain(void)
{
    const int mode = void_guest_hot_terrain_mode();
    if (mode == 0) sub_00F69C90();
    else if (mode == 1) terrain_body(0);
    else terrain_checked_run();
}

void void_guest_terrain_init(void)
{
    void_dispatch_add(0x00F69C90u, void_guest_hot_terrain_mode() ? guest_terrain : sub_00F69C90);
}
