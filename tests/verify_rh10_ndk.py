"""Compile RH10 translation units with the integrated receipt flags and -Werror.

Run inside the relay build lock, before the integrated Android build.
"""
from pathlib import Path
import json
import os
import subprocess
import tempfile
from rh10_integration import candidate_sources

ROOT = Path(__file__).resolve().parents[1]
receipt = json.loads((ROOT / 'build/android/libut3.json').read_text())
ndk = Path(os.environ.get('ANDROID_NDK_HOME',
                         str(Path(os.environ['LOCALAPPDATA']) / 'Android/Sdk/ndk/27.2.12479018')))
compiler = ndk / 'toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe'
out = ROOT / ('build/relay-20261202/' + os.environ.get('RHI_VERIFY_LABEL', 'RH10') + '-obj')
out.mkdir(exist_ok=True)
for name in ['rhi_context', 'd3d9_resource', 'rhi_vulkan']:
    flags = receipt['cflags'] + ['-std=gnu11', '-Wall', '-Wextra', '-Werror',
                                 '-Wno-unused-function', '-Wno-unused-variable', '-Wno-missing-field-initializers', '-Iandroid/launcher/native']
    command = [str(compiler), *flags, '-c', f'android/host/{name}.c', '-o', str(out / (name + '.o'))]
    result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
    (out / (name + '.log')).write_text(result.stdout + result.stderr)
    print(f'{name}: exit {result.returncode}', flush=True)
    if result.returncode:
        print(result.stdout + result.stderr, flush=True)
        raise SystemExit(result.returncode)

# Compile the complete proposed device/trace/native hookup without touching
# concurrently owned production files. This is a compile gate, not activation.
with tempfile.TemporaryDirectory(prefix="rh10-hooks-") as temp:
    temp = Path(temp)
    for path, contents in candidate_sources().items():
        (temp / path.name).write_text(contents)
    flags = receipt['cflags'] + ['-std=gnu11', '-Wall', '-Wextra', '-Werror',
        '-Wno-unused-function', '-Wno-unused-variable', '-Iandroid/host']
    command = [str(compiler), *flags, '-c', str(temp / 'd3d9_device.c'),
               '-o', str(out / 'device-integration.o')]
    result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True)
    (out / 'device-integration.log').write_text(result.stdout + result.stderr)
    print(f'proposed device integration: exit {result.returncode}', flush=True)
    if result.returncode:
        print(result.stdout + result.stderr, flush=True)
        raise SystemExit(result.returncode)
