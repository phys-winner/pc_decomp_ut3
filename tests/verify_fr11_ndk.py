"""NDK 27.2 strict production TUs and complete composed integration; run under lock."""
from pathlib import Path
import json
import os
import shutil
import subprocess
import tempfile

ROOT=Path(__file__).resolve().parents[1]
receipt=json.loads((ROOT/'build/android/libut3.json').read_text())
ndk=Path(os.environ['ANDROID_NDK_HOME'])
assert ndk.name=='27.2.12479018'
compiler=ndk/'toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe'
out=ROOT/'build/relay-20261202/FR11-obj'
out.mkdir(exist_ok=True)
flags=receipt['cflags']+['-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-Wno-missing-field-initializers','-Iandroid/launcher/native','-Iandroid/host']

def compile(source,label):
    result=subprocess.run([str(compiler),*flags,'-c',str(source),'-o',str(out/(label+'.o'))],cwd=ROOT,capture_output=True,text=True)
    (out/(label+'.log')).write_text(result.stdout+result.stderr)
    print(f'NDK 27.2 {label} -Wall -Wextra -Werror: exit {result.returncode}',flush=True)
    if result.returncode:
        print(result.stdout+result.stderr,flush=True)
        raise SystemExit(result.returncode)

for unit in ('d3d9_shader','rhi_vulkan'):
    compile(ROOT/f'android/host/{unit}.c',unit)
with tempfile.TemporaryDirectory(prefix='fr11-ndk-') as name:
    scratch=Path(name)
    host=scratch/'android/host'
    shutil.copytree(ROOT/'android/host',host)
    for patch_name in ('rh10_integration.patch','rh11_integration.patch'):
        patch=ROOT/'tests'/patch_name
        subprocess.run(['git','apply','--check',str(patch)],cwd=scratch,check=True)
        subprocess.run(['git','apply',str(patch)],cwd=scratch,check=True)
    overlay=scratch/'overlay'
    overlay.mkdir()
    for filename in ('d3d9_device.c','rhi_native.inc','rhi_trace.inc'):
        shutil.copyfile(host/filename,overlay/filename)
    compile(overlay/'d3d9_device.c','device-rh10-rh11-integration')
