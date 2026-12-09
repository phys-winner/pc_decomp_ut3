"""Audited transformation used to pin guest_terrain.c to the canonical body.

This is a test utility, not a build-time generated-source rewrite.
"""
import re


def specialize(original):
    body = original.replace("void sub_00F69C90(void) {", """static inline __attribute__((always_inline)) void terrain_body(int checking) {
    uint32_t frame[0x78 / 4], frame_va;""", 1)
    boundary = "    RECOMP_FLAGS_IN();\n    ecx = MEM32(esp + 0x28); /* 0x00F69DE5:"
    assert body.count(boundary) == 1
    head, loop = body.split(boundary)
    loop = "    ecx = MEM32(esp + 0x28); /* 0x00F69DE5:" + loop
    loop, tail = loop.split("\nL_00F6AC80:\n")
    # No address of these 30 private words escapes. The only stack-relative
    # read between argument pushes is +0x24 at F69F42, i.e. frame slot +0x20.
    assert not re.search(r"lea .*\[esp", loop)
    assert re.findall(r"RECOMP_CALL\(([^)]+)\)", loop) == ["sub_00DC81B0", "sub_00B55380", "sub_00B55380"]
    loop = loop.replace("MEM32(esp + 0x24); /* 0x00F69F42:", "TERRAIN_READ(0x20); /* 0x00F69F42:")
    slot = r"MEM32\(esp \+ (0x[0-9A-F]+)\)"

    def store(match):
        off, value = match.groups()
        if 0x14 <= int(off, 16) <= 0x88:
            return f"TERRAIN_STORE({off}, {value});"
        return match[0]

    loop = re.sub(slot + r" = ([^;]+);", store, loop)
    loop = re.sub(slot, lambda m: f"TERRAIN_READ({m[1]})" if 0x14 <= int(m[1], 16) <= 0x88 else m[0], loop)
    assert re.findall(r"MEM16\(esp \+ ([^)]+)\)", loop) == ["0x6C", "0x30"]
    loop = re.sub(r"MEM16\(esp \+ (0x[0-9A-F]+)\)", r"(uint16_t)TERRAIN_READ(\1)", loop)
    loop = re.sub(r"(?m)^(    )(RECOMP_CALL\([^\n]+?;)", r"\1TERRAIN_PUBLISH(); \2 TERRAIN_RELOAD();", loop)
    loop = loop.replace("TERRAIN_PUBLISH(); RECOMP_CALL(sub_00DC81B0); TERRAIN_RELOAD();", "TERRAIN_HEIGHT_CALL();")
    loop = loop.replace("    RECOMP_BACKEDGE();", "    TERRAIN_BACKEDGE();")
    # Fuse only the two independent derivative lanes; preserve every guest
    # register, scratch store and integer packing operation at these boundaries.
    start = loop.index("    { float _s = _xmm[3].f32[0];", loop.index("L_00F6A097:"))
    end = loop.index("\n    ecx = TERRAIN_READ(0x28); /* 0x00F6A100:", start)
    loop = loop[:start] + """    {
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
    }""" + loop[end:]
    start = loop.index("    _xmm[2].f32[0]", loop.index("L_00F6ABC1:"))
    end = loop.index("\nL_00F6AC1B:", start)
    loop = loop[:start] + """    _xmm[2].f32[0] = (float)(int32_t)TERRAIN_READ(0x34);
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
    MEM16(ecx + 0x12) = (uint16_t)LO16(eax);""" + loop[end:]
    return (head + "    RECOMP_FLAGS_IN();\n    frame_va = esp + 0x14u; TERRAIN_RELOAD();\n" + loop +
            "\nL_00F6AC80:\n    TERRAIN_PUBLISH();\n" + tail)
