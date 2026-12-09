"""Exercise the production RH10 creation hooks with the lifted guest ABI."""

import argparse
import os
from pathlib import Path
import signal
import subprocess
import tempfile


def main():
    here = Path(__file__).resolve().parent
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--host", type=Path, default=here.parent / "android/host")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="ut3-fx8-") as directory:
        executable = Path(directory) / "test_rhi_fx8"
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=gnu11", "-O2",
             "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
             "-ffunction-sections", "-Wl,--gc-sections",
             "-I", str(args.host.resolve()), str(here / "test_rhi_fx8.c"),
             "-o", str(executable)],
            check=True,
        )
        failed = 0
        for mode in range(3):
            for kind in ("vb", "ib16", "ib32"):
                for dynamic in (0, 1):
                    for initial in (0, 1):
                        result = subprocess.run(
                            [str(executable), str(mode), kind, str(dynamic), str(initial)],
                            capture_output=True, text=True, timeout=5,
                        )
                        status = "PASS"
                        if result.returncode:
                            failed += 1
                            status = (signal.Signals(-result.returncode).name
                                      if result.returncode < 0 else str(result.returncode))
                        print(f"mode={mode} {kind} dynamic={dynamic} initial={initial} {status}")
                        if result.stderr:
                            print(result.stderr.strip())
    print(f"{36 - failed}/36 passed")
    return bool(failed)


if __name__ == "__main__":
    raise SystemExit(main())
