"""Compile LOOK translation units with the integrated receipt flags and -Werror.

Run inside the relay build lock, before the integrated Android build.
"""
from pathlib import Path
import json
import os
import subprocess

ROOT = Path(__file__).resolve().parents[1]
receipt = json.loads((ROOT / 'build/android/libut3.json').read_text())
ndk = Path(os.environ.get('ANDROID_NDK_HOME',
                         str(Path(os.environ['LOCALAPPDATA']) / 'Android/Sdk/ndk/27.2.12479018')))
compiler = ndk / 'toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe'
out = ROOT / 'build/relay-20261202/LOOK-obj'
out.mkdir(exist_ok=True)
for name in ['rhi_context', 'd3d9_device', 'd3d9_shader', 'query_native']:
    flags = receipt['cflags'] + ['-std=gnu11', '-Wall', '-Wextra', '-Werror',
                                 '-Wno-unused-function', '-Wno-unused-variable']
    command = [str(compiler), *flags, '-c', f'android/host/{name}.c', '-o', str(out / (name + '.o'))]
    result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
    (out / (name + '.log')).write_text(result.stdout + result.stderr)
    print(f'{name}: exit {result.returncode}', flush=True)
    if result.returncode:
        print(result.stdout + result.stderr, flush=True)
        raise SystemExit(result.returncode)
