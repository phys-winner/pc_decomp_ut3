"""Compile FV7b's Vulkan translation unit under the relay build lock."""
from pathlib import Path
import json
import os
import subprocess

ROOT = Path(__file__).resolve().parents[1]
receipt = json.loads((ROOT / "build/android/libut3.json").read_text())
ndk = Path(os.environ["ANDROID_NDK_HOME"])
assert ndk.name == "27.2.12479018", ndk
compiler = ndk / "toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe"
out = ROOT / "build/relay-20261202/FV7b-obj"
out.mkdir(exist_ok=True)
flags = receipt["cflags"] + ["-std=gnu11", "-Wall", "-Wextra", "-Werror",
                             "-Wno-unused-function", "-Wno-unused-variable",
                             "-Wno-missing-field-initializers", "-Iandroid/launcher/native"]
result = subprocess.run([str(compiler), *flags, "-c", "android/host/rhi_vulkan.c",
                         "-o", str(out / "rhi_vulkan.o")], cwd=ROOT, capture_output=True, text=True)
(out / "rhi_vulkan.log").write_text(result.stdout + result.stderr)
print(f"NDK 27.2 rhi_vulkan -Wall -Wextra -Werror: exit {result.returncode}", flush=True)
if result.returncode:
    print(result.stdout + result.stderr, flush=True)
raise SystemExit(result.returncode)
