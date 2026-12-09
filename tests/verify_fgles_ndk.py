"""Strict NDK 27.2 compilation; caller holds the shared relay build lock."""
from pathlib import Path
import json
import os
import subprocess

root = Path(__file__).resolve().parents[1]
receipt = json.loads((root / "build/android/libut3.json").read_text())
ndk = Path(os.environ["ANDROID_NDK_HOME"])
assert ndk.name == "27.2.12479018", ndk
compiler = ndk / "toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe"
out = root / "build/relay-20261202/FGLES-obj"
out.mkdir(exist_ok=True)
flags = receipt["cflags"] + ["-std=gnu11", "-Wall", "-Wextra", "-Werror",
                             "-Wno-unused-function", "-Wno-unused-variable", "-Iandroid/launcher/native"]
result = subprocess.run([str(compiler), *flags, "-c", "android/host/d3d9_gl.c",
                         "-o", str(out / "d3d9_gl.o")], cwd=root, capture_output=True, text=True)
(out / "d3d9_gl.log").write_text(result.stdout + result.stderr)
print(f"NDK 27.2 d3d9_gl -Wall -Wextra -Werror: exit {result.returncode}", flush=True)
if result.returncode:
    print(result.stdout + result.stderr, flush=True)
raise SystemExit(result.returncode)
