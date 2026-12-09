"""Compare terrain native execution with the complete canonical lifted body."""
from pathlib import Path
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import tempfile
import sys

import test_render_bitarray_native as host_fixture
from terrain_specialization import specialize

ROOT = Path(__file__).resolve().parents[1]


def extract(address):
    for path in (ROOT / "generated/ut3").glob("functions_*.c"):
        match = re.search(r"void sub_" + address + r"\(void\) \{.*?\n\}", path.read_text(), re.S)
        if match:
            return match[0]
    raise AssertionError(address)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--arm64", action="store_true", help="Run the compiled NDK ARM64/NEON fixture in Unicorn")
    args = parser.parse_args()
    original, height = extract("00F69C90"), extract("00DC81B0")
    native_path = ROOT / "android/host/guest_terrain.c"
    native = native_path.read_text()
    pinned = native.split("/* BEGIN PINNED TERRAIN BODY */\n")[1].split("\n/* END PINNED TERRAIN BODY */")[0]
    assert pinned == specialize(original), "Native body differs outside audited transformations"
    hot = (ROOT / "android/host/guest_hot.c").read_text()
    mode = hot[hot.index("static int hot_switch("):hot.index("static __attribute__((cold, noinline)) recomp_func_t hot_check")]
    # Apply the same retained protocol/x87 plans as build_android.py. The old
    # fixture called only raw generated C and missed the device's dead flags.
    sys.path.insert(0, str(ROOT / "tools"))
    from protocol_transform import Protocol, apply_protocol
    from x87_locals import Plan, apply_x87
    from build_android import host_overrides, WRAPS, NATIVE_CALL_CONTRACT
    protocol = Protocol(ROOT / "build/call-protocol-v2/summary.json")
    assert "sub_00DC81B0" not in protocol.flags_out
    production_height = apply_x87(apply_protocol((height + "\n").encode(), protocol, "ut3"),
        Plan(ROOT / "build/call-protocol-v2/x87-v3.json")).decode()
    assert "RECOMP_EXIT_P(0x17u)" in production_height
    assert "RECOMP_FLAGS_OUT();" not in production_height
    host_sources = sorted(p for p in (ROOT / "android/host").glob("*.c") if p.name != "d3d9_dxvk.c")
    production_protocol = Protocol(ROOT / "build/call-protocol-v2/summary.json",
        full=(set(WRAPS) | host_overrides(host_sources)) - NATIVE_CALL_CONTRACT,
        warm={"sub_00F69C90"}, masked_native=NATIVE_CALL_CONTRACT)
    production_terrain = apply_x87(apply_protocol((original + "\n").encode(), production_protocol, "ut3"),
        Plan(ROOT / "build/call-protocol-v2/x87-v3.json")).decode()
    assert "void_guest_terrain_init();" in hot
    core = (ROOT / "android/host/core.c").read_text()
    with tempfile.TemporaryDirectory(prefix="ut3-guest-terrain-") as temporary:
        work = Path(temporary)
        host_fixture.OUT = work
        prefix = '#define RECOMP_GENERATED_CODE\n#define RECOMP_LOCAL_REGS\n#include "host.h"\n'
        declarations = "\n".join("void " + x + "(void);" for x in set(re.findall(r"RECOMP_CALL\((sub_[0-9A-F]+)\)", original)))
        (work / "oracle.c").write_text(prefix + declarations + "\nvoid oracle_height(void);\n" + original.replace("void sub_00F69C90", "void oracle_terrain", 1).replace("RECOMP_CALL(sub_00DC81B0)", "RECOMP_CALL(oracle_height)") + "\n" + height.replace("void sub_00DC81B0", "void oracle_height", 1)
            + "\n" + production_height.replace("void sub_00DC81B0", "void production_height", 1)
            + "\n" + production_terrain.replace("void sub_00F69C90", "void production_terrain", 1))
        # Corrupt only the prediction in a separately selected negative case;
        # the production source contains no fault-injection branch.
        instrumented = "static int fixture_drift;\n" + native.replace("    terrain_height_native(canonical_flags);",
            "    terrain_height_native(canonical_flags); if (fixture_drift) g_eax ^= 1u;", 1)
        (work / "native.c").write_text(instrumented + "\nunsigned long long fixture_checks(void) { return terrain_checked; }\n"
            "unsigned long long fixture_mismatches(void) { return terrain_mismatches; }\n"
            "void fixture_set_drift(int value) { fixture_drift = value; }\n")
        with (work / "native.c").open("a") as fixture:
            fixture.write("void fixture_height_native(void) { terrain_height_native(NULL); }\n"
                "void fixture_height_checked(void) { terrain_height_checked(); }\n"
                "void fixture_slopes(const float *v, float *out) { terrain_slopes(v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],1,out); }\n")
        (work / "native_mode.inc").write_text((ROOT / "android/host/native_mode.inc").read_text())
        registers = core[core.index("VOID_HIDDEN uint32_t g_eax"):core.index("/* --------------------------------------------------------------- logging */")]
        (work / "context.c").write_text('#include "host.h"\n#include "native_mode.inc"\n' + registers +
            '\nstatic int hot_mode = -1, hot_literal, hot_hud, hot_terrain;\nint void_guest_hot_icache;\n'
            + mode + '\nvoid fixture_reset_mode(void) { hot_mode = -1; }\n')
        sources = [work / "oracle.c", work / "native.c", work / "context.c", ROOT / "tests/test_guest_terrain.c"]
        commands, binary, env = host_fixture.host_build(sources)
        if args.arm64:
            include = work / "arm-host"
            include.mkdir()
            (include / "host.h").write_text((work / "host/host.h").read_text())
            (include / "recomp_types.h").write_text((ROOT / "android/runtime/recomp_types.h").read_text())
            (include / "windows.h").write_text('''#pragma once
#include <sys/mman.h>
#include <time.h>
typedef struct { int64_t QuadPart; } LARGE_INTEGER;
#define MEM_RESERVE 0
#define MEM_COMMIT 0
#define PAGE_READWRITE 0
static inline void *VirtualAlloc(void *p, size_t n, int a, int b) {
    (void)a; (void)b;
    return mmap(p,n,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED,-1,0);
}
static inline void QueryPerformanceCounter(LARGE_INTEGER *p) {
    struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
    p->QuadPart=(int64_t)t.tv_sec*1000000000+t.tv_nsec;
}
#define _putenv_s(name,value) setenv(name,value,1)
''')
            ndk = Path(os.environ.get("ANDROID_NDK_HOME", Path(os.environ["LOCALAPPDATA"]) / "Android/Sdk/ndk/27.2.12479018"))
            clang = ndk / "toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe"
            binary = work / "test-terrain-arm64"
            fixture = work / "fixture.c"
            fixture.write_text((ROOT / "tests/test_guest_terrain.c").read_text()
                .replace("for(unsigned n=0;n<1620;++n) run_case(n);", "for(unsigned n=0;n<162;++n) run_case(n*37u%1620u);")
                .replace("    time_patches();", "    /* Emulator checks omit the host timing loop. */"))
            sources[-1] = fixture
            commands = [[str(clang), "--target=aarch64-linux-android26", "-O2", "-static", "-fwrapv",
                "-fno-strict-aliasing", "-ffp-contract=off", "-DRECOMP_X87_WINDOW", "-I" + str(include),
                *map(str, sources), "-o", str(binary), "-lm"]]
            env = None
        for command in commands:
            built = subprocess.run(command, env=env, cwd=work, capture_output=True, text=True)
            assert built.returncode == 0, built.stdout + built.stderr
        run = [str(binary)]
        if args.arm64:
            shutil.copyfile(binary, ROOT / "build/relay-20261202/guest2-terrain-arm64")
            from terrain_arm64_runner import run as run_arm64
            result = run_arm64(binary)
        else:
            ran = subprocess.run(run, cwd=work, capture_output=True, text=True, timeout=300)
            assert ran.returncode == 0, f"exit {ran.returncode}: {ran.stdout} {ran.stderr}"
            result = ran.stdout
        print(result, end="")
        report = {"status": "PASS", "result": result, "target": "NDK ARM64 under Unicorn" if args.arm64 else "Windows x64", "device": False,
            "commands": commands,
            "binary_sha256": hashlib.sha256(binary.read_bytes()).hexdigest(),
            "oracle_sha256": hashlib.sha256((original + "\n" + height).encode()).hexdigest(),
            "limitations": "RHI lock/unlock, timer and actor lookup are deterministic callbacks; height helper and terrain oracle are canonical lifted C. Timings are synthetic, not device performance.",
            "sha256": {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest()
                for p in (native_path, ROOT / "android/host/guest_hot.c", Path(__file__), ROOT / "tests/test_guest_terrain.c",
                          ROOT / "tests/terrain_specialization.py", ROOT / "tests/terrain_arm64_runner.py")}}
        suffix = "-arm64" if args.arm64 else ""
        (ROOT / f"build/relay-20261202/guest2-terrain-test{suffix}.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    main()
