"""Compile changed production translation units; caller owns the build lock."""
from pathlib import Path
import json
import os
import subprocess
root = Path(__file__).resolve().parents[1]
receipt = json.loads((root / 'build/android/libut3.json').read_text())
ndk = Path(os.environ['ANDROID_NDK_HOME'])
assert ndk.name == '27.2.12479018'
compiler = ndk / 'toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe'
out = root / 'build/relay-20261202/RH12-obj'
out.mkdir(exist_ok=True)
flags = receipt['cflags'] + ['-std=gnu11', '-Wall', '-Wextra', '-Werror',
    '-Wno-unused-function', '-Wno-unused-variable', '-Wno-missing-field-initializers',
    '-Iandroid/launcher/native']
for unit in ('d3d9_resource', 'd3d9_device', 'rhi_vulkan'):
    result = subprocess.run([str(compiler), *flags, '-c', f'android/host/{unit}.c',
        '-o', str(out / (unit + '.o'))], cwd=root, capture_output=True, text=True)
    (out / (unit + '.log')).write_text(result.stdout + result.stderr)
    print(f'NDK 27.2 {unit} -Wall -Wextra -Werror: exit {result.returncode}', flush=True)
    if result.returncode:
        print(result.stdout + result.stderr)
        raise SystemExit(result.returncode)
