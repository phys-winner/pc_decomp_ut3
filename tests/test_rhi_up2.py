"""Compare current generic UP packing with optimized indexed submission."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / "android/host"
TESTS = ROOT / "tests"


def cc(args):
    flags = ["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
             "-Wno-unused-function", "-Wno-unused-variable", "-Wno-missing-field-initializers",
             "-fno-strict-aliasing", "-fwrapv", "-I" + str(HOST), "-I" + str(TESTS)]
    subprocess.run([*flags, *args], check=True)


def main():
    new_inc = (HOST / "rhi_up.inc").as_posix()
    with tempfile.TemporaryDirectory(prefix="ut3-up2-eq-") as temp:
        temp = Path(temp)
        old_o, new_o, drv_o = temp / "old.o", temp / "new.o", temp / "drv.o"
        binary = temp / "eq"
        # The reference uses the current generic validator and checked packer,
        # bypassing indexed retention. Both sides include the same repo source.
        cc(["-DUP2_COUNT=1", "-DUP2_REFERENCE=1", "-DUP2_PFX=up2_old_", "-DUP2_SIDE=0",
            '-DUP2_INC="' + new_inc + '"', "-c", str(TESTS / "up2_side.c"), "-o", str(old_o)])
        cc(["-DUP2_COUNT=1", "-DUP2_PFX=up2_new_", "-DUP2_SIDE=1",
            '-DUP2_INC="' + new_inc + '"', "-c", str(TESTS / "up2_side.c"), "-o", str(new_o)])
        cc(["-c", str(TESTS / "up2_drive.c"), "-o", str(drv_o)])
        subprocess.run(["cc", "-O2", str(old_o), str(new_o), str(drv_o), "-o", str(binary), "-lm"], check=True)
        subprocess.run([str(binary)], check=True, timeout=120)


class UP2Tests(unittest.TestCase):
    def test_generic_and_optimized_producers(self):
        if os.name == "nt" and not shutil.which("cc"):
            # Run the host C harness with the Linux toolchain on Windows.
            subprocess.run(["wsl", "--cd", str(ROOT), "python3", "-m", "unittest",
                            "tests.test_rhi_up2", "-v"], check=True, timeout=180)
        else:
            main()


if __name__ == "__main__":
    unittest.main()
