"""Strictly compile RH19's changed TUs; no builder, build lock or APK."""
from pathlib import Path
import json, os, subprocess

root = Path(__file__).resolve().parents[1]
live = None
for cand in Path(__file__).resolve().parents:
    if (cand / 'build/android/libut3.json').is_file() and (cand / 'generated/ut3').is_dir():
        live = cand
        break
if live is None:
    raise SystemExit('libut3.json receipt not found')
receipt = json.loads((live / 'build/android/libut3.json').read_text())
ndk = Path(os.environ['ANDROID_NDK_HOME'])
assert ndk.name == '27.2.12479018'
out = root / 'verify/rh19-ndk'
out.mkdir(parents=True, exist_ok=True)
flags = []
for flag in receipt['cflags']:
    if flag.startswith('-I'):
        rel = flag[2:]
        if 'generated' in rel or 'generated' in flag:
            flag = '-I' + str(live / 'generated')
        elif rel == 'android/host':
            flag = '-I' + str(root / rel)
        else:
            flag = '-I' + str(live / rel)
    flags.append(flag)
flags += ['-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
          '-Wno-unused-variable', '-Wno-missing-field-initializers',
          '-I' + str(live / 'android/launcher/native')]
for unit in ('features', 'd3d9_device'):
    result = subprocess.run([str(ndk / 'toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe'),
                             *flags, '-c', str(root / f'android/host/{unit}.c'),
                             '-o', str(out / (unit + '.o'))], capture_output=True, text=True, cwd=root)
    (out / (unit + '.log')).write_text(result.stdout + result.stderr)
    print(unit, result.returncode, flush=True)
    if result.returncode:
        print(result.stderr)
        raise SystemExit(result.returncode)
