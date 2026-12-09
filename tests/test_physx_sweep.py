"""Compare all three sweep modes with an independent, freshly extracted lifted kernel on x64."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import pefile
import test_render_bitarray_native as host_fixture

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from build_android import DEFAULT_CALL_PROTOCOL, native_physx_sweep
from protocol_transform import Protocol, apply_protocol
from x87_slots import transform_file


def main():
    source = (ROOT / "generated/physxcore/functions_0056.c").read_text()
    original = re.search(r"void sub_1E1E5840\(void\) \{.*?\n\}", source, re.S)[0]
    with tempfile.TemporaryDirectory(prefix="ut3-physx-sweep-") as directory:
        work = Path(directory)
        with pefile.PE(str(ROOT / "generated/input/PhysXCore.dll"), fast_load=True) as image:
            rva = 0x1E2757E0 - image.OPTIONAL_HEADER.ImageBase
            assert not (image.get_section_by_rva(rva).Characteristics & 0x80000000)
            (work / "bit-table.bin").write_bytes(image.get_data(rva, 32 * 4))
        host_fixture.OUT = work
        prefix = ('#define RECOMP_GENERATED_CODE\n#define RECOMP_LOCAL_REGS\n'
                  '#include "recomp_types.h"\nvoid sub_1E213BC0(void);\n')
        oracle = work / "original.c"
        oracle.write_text(prefix + original.replace("void sub_1E1E5840", "void oracle_sweep", 1))
        body, rewritten, _ = transform_file(original + "\n", "physxcore")
        assert rewritten == 1
        protocol = Protocol(DEFAULT_CALL_PROTOCOL, full={"sub_1E1E5840"})
        body = apply_protocol(body.encode(), protocol, "physxcore").decode()
        exact = work / "exact.c"
        exact.write_text(prefix + body.replace("void sub_1E1E5840", "void __real_sub_1E1E5840", 1))
        specialized = work / "sweep.c"
        template = (ROOT / "android/host/physx_kernels_native.c").read_text(encoding="utf-8-sig")
        specialized.write_text(prefix + template.replace('#include "physx_sweep_body.inc"', native_physx_sweep(body))
            + "\nunsigned long long fixture_checks(void) { return sweep_checked; }"
            + "\nunsigned long long fixture_mismatches(void) { return sweep_mismatches; }\n")
        core = (ROOT / "android/host/core.c").read_text()
        context = work / "context.c"
        context.write_text('#include "host.h"\n' + core[core.index("VOID_HIDDEN uint32_t g_eax"):
            core.index("/* --------------------------------------------------------------- logging */")])
        sources = [oracle, exact, specialized, context, ROOT / "tests/test_physx_sweep.c"]
        commands, binary, env = host_fixture.host_build(sources)
        for command in commands:
            subprocess.run(command, env=env, cwd=work, check=True)
        subprocess.run([str(binary), *sys.argv[1:]], cwd=work, check=True)


if __name__ == "__main__":
    main()
