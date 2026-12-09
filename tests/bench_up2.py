"""Median-of-9 -O2 microbench of UP submit and query lookup. Not part of the host suite."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BASE = ROOT.parent / "wipUP2-base"
HOST = ROOT / "android/host"
TESTS = ROOT / "tests"


def run(cmd, timeout):
    subprocess.run(cmd, check=True, timeout=timeout)


def main():
    if hasattr(os, "sched_getaffinity"):
        cpu = min(os.sched_getaffinity(0))
        os.sched_setaffinity(0, {cpu})
        print(f"pinned cpu {cpu}", flush=True)
    old_inc = (BASE / "android/host/rhi_up.inc").as_posix()
    new_inc = (HOST / "rhi_up.inc").as_posix()
    flags = ["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
             "-Wno-unused-function", "-Wno-unused-variable", "-Wno-missing-field-initializers",
             "-fno-strict-aliasing", "-fwrapv"]
    with tempfile.TemporaryDirectory(prefix="ut3-up2-bench-") as temp:
        temp = Path(temp)
        def compile_side(pfx, side, inc, out):
            run([*flags, "-I" + str(HOST), "-I" + str(TESTS),
                 "-DUP2_COUNT=0", "-DUP2_PFX=" + pfx, "-DUP2_SIDE=" + str(side),
                 '-DUP2_INC="' + inc + '"', "-c", str(TESTS / "up2_side.c"), "-o", str(out)], 120)
        compile_side("up2_old_", 0, old_inc, temp / "old.o")
        compile_side("up2_new_", 1, new_inc, temp / "new.o")
        run([*flags, "-I" + str(HOST), "-I" + str(TESTS), "-c", str(TESTS / "up2_drive.c"),
             "-o", str(temp / "drv.o")], 120)
        binary = temp / "bench"
        run(["cc", "-O2", str(temp / "old.o"), str(temp / "new.o"), str(temp / "drv.o"),
             "-o", str(binary), "-lm"], 60)
        run([str(binary), "bench"], 180)
        for label, host in (("old", BASE / "android/host"), ("new", HOST)):
            qbin = temp / ("q" + label)
            run([*flags, "-pthread", "-I" + str(host), str(TESTS / "bench_up2_query.c"),
                 str(host / "rhi_context.c"), "-o", str(qbin)], 180)
            print("QUERY tree " + label, flush=True)
            run([str(qbin)], 180)


if __name__ == "__main__":
    main()
