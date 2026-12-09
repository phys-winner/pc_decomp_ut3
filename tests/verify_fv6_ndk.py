"""Compile FV6's GLES translation unit with NDK 27.2 and strict warnings.

Run under build/relay-20261202/build.lock; uses the integrated build flags.
"""
from pathlib import Path
import json
import os
import subprocess

ROOT = Path(__file__).resolve().parents[1]
receipt = json.loads((ROOT / "build/android/libut3.json").read_text())
ndk = Path(os.environ["ANDROID_NDK_HOME"])
assert ndk.name == "27.2.12479018", ndk
compiler = ndk / "toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe"
out = ROOT / "build/relay-20261202/FV6-obj"
out.mkdir(exist_ok=True)
flags = receipt["cflags"] + ["-std=gnu11", "-Wall", "-Wextra", "-Werror",
                             "-Wno-unused-function", "-Wno-unused-variable"]
result = subprocess.run([str(compiler), *flags, "-c", "android/host/d3d9_gl.c",
                         "-o", str(out / "d3d9_gl.o")], cwd=ROOT, capture_output=True, text=True)
(out / "d3d9_gl.log").write_text(result.stdout + result.stderr)
print(f"NDK 27.2 d3d9_gl -Wall -Wextra -Werror: exit {result.returncode}", flush=True)
if result.returncode:
    print(result.stdout + result.stderr, flush=True)
raise SystemExit(result.returncode)
