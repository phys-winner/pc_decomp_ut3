"""Compare the native octree midpoint block with its lifted original on ARM64."""
import argparse
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import uuid

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from build_android import SDK, native_octree_midpoints


def block(source, name):
    start = source.index("\nL_0115924A:")
    end = source.index("    if (TEST_Z", source.index("\nL_0115926F:", start))
    code = source[start:end]
    # Model the separate branch that bypasses the reload when a node has no actors.
    code = "    if (!reload) goto L_01159265;\n" + code
    original_check = re.search(r"    if \(CMP_EQ.*goto L_011597A3;[^\n]*", code)[0]
    code = code.replace(original_check, "    if (CMP_EQ(_flag_a, _flag_b)) goto done;")
    return """
static void %s(struct state *s, int reload)
{
    uint32_t eax = s->eax, edi = s->edi, esi = 0x180, ebp = 0x200, esp = 0;
    uint32_t _flag_a = s->a, _flag_b = s->b, _flag_k = s->k, _cf = s->cf;
    xmm_t *_xmm = s->xmm;
%s
done:
    s->eax = eax; s->edi = edi;
    s->a = _flag_a; s->b = _flag_b; s->k = _flag_k; s->cf = _cf;
}
""" % (name, code)


PREAMBLE = r"""
#include "recomp_types.h"
#include <stdio.h>

struct state {
    uint32_t stack[256], half, eax, edi, a, b, k, cf;
    xmm_t xmm[8];
};
#undef MEM32
#undef GPTR
#define GPTR(addr) ((void *)(s->stack + (addr) / 4u))
#define MEM32(addr) (*(volatile uint32_t *)((addr) == 0x173D5B8 ? &s->half : GPTR(addr)))
"""

CHECK = r"""
static uint32_t random_bits(void)
{
    static uint32_t bits = 0xAED76569;
    bits ^= bits << 13;
    bits ^= bits >> 17;
    bits ^= bits << 5;
    return bits;
}

int main(void)
{
    const uint32_t special[] = {
        0, 0x80000000, 1, 0x80000001, 0x007FFFFF, 0x00800000,
        0x7F7FFFFF, 0xFF7FFFFF, 0x7F800000, 0xFF800000,
        0x7FC01234, 0xFFC05678, 0x7F801234, 0xFF805678,
    };
    for (unsigned i = 0; i < 100000; ++i) {
        struct state a, b;
        memset(&a, 0, sizeof a);
        for (size_t off = 0; off + 4 <= sizeof a; off += 4) {
            uint32_t bits = random_bits();
            memcpy((char *)&a + off, &bits, 4);
        }
        a.half = 0x3F000000;
        a.stack[0x18C / 4] = i % 5 ? 1 : 0;
        if (i & 2) {
            for (unsigned axis = 0; axis < 6; ++axis)
                a.stack[0xB8 / 4 + axis] = special[random_bits() % (sizeof special / sizeof special[0])];
        }
        memcpy(&b, &a, sizeof b);
        lifted(&a, i & 1);
        native(&b, i & 1);
        if (memcmp(&a, &b, sizeof a)) {
            fprintf(stderr, "midpoint mismatch at case %u\n", i);
            return 1;
        }
    }
    puts("PASS 100000 ARM64 octree midpoint state comparisons");
    return 0;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial", required=True)
    args = parser.parse_args()
    source = (ROOT / "generated/ut3/functions_0523.c").read_text(encoding="utf-8")
    rewritten = native_octree_midpoints(source)
    ndk = SDK / "ndk/27.2.12479018/toolchains/llvm/prebuilt/windows-x86_64/bin"
    adb = [str(SDK / "platform-tools/adb.exe"), "-s", args.serial]
    with tempfile.TemporaryDirectory() as temp:
        program = Path(temp) / "midpoints.c"
        executable = Path(temp) / "midpoints"
        program.write_text(PREAMBLE + block(source, "lifted") + block(rewritten, "native") + CHECK)
        subprocess.run([ndk / "clang.exe", "--target=aarch64-linux-android29", "-O2", "-fno-strict-aliasing",
                        "-ffp-contract=off", "-Iandroid/runtime", program, "-o", executable], cwd=ROOT, check=True)
        remote = "/data/local/tmp/ut3-midpoints-" + uuid.uuid4().hex[:12]
        try:
            subprocess.run([*adb, "push", executable, remote], check=True)
            subprocess.run([*adb, "shell", "chmod", "700", remote], check=True)
            subprocess.run([*adb, "shell", remote], check=True)
        finally:
            subprocess.run([*adb, "shell", "rm", "-f", remote], check=False)


if __name__ == "__main__":
    main()
