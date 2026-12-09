"""Compile private RH16 TUs with the retained RH12 flags; no builder or lock."""
from pathlib import Path
import json, os, subprocess
root=Path(__file__).resolve().parents[1]
live=root if (root/'build/android/libut3.json').is_file() else root.parents[2]
receipt=json.loads((live/'build/android/libut3.json').read_text())
ndk=Path(os.environ['ANDROID_NDK_HOME'])
assert ndk.name=='27.2.12479018'
out=root/'build/relay-20261202/M16-obj';out.mkdir(parents=True,exist_ok=True)
flags=[]
for f in receipt['cflags']:
    if f.startswith('-I'):
        rel=f[2:]
        if 'generated' in rel: f='-I'+str(root/'generated')
        elif rel=='android/host': f='-I'+str(root/rel)
        else: f='-I'+str(live/rel)
    flags.append(f)
flags+=['-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-Wno-missing-field-initializers','-I'+str(live/'android/launcher/native')]
for unit in ('d3d9_gl','d3d9_device','rhi_vulkan','loading','d3d9_resource'):
    r=subprocess.run([str(ndk/'toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe'),*flags,*(['-DRHI_UI_UPLOAD_OBSERVER'] if unit=='d3d9_resource' else []),'-MMD','-MF',str(out/(unit+'.d')),'-c',str(root/f'android/host/{unit}.c'),'-o',str(out/(unit+'.o'))],cwd=root,capture_output=True,text=True)
    (out/(unit+'.log')).write_text(r.stdout+r.stderr)
    print(unit,r.returncode,flush=True)
    if r.returncode: print(r.stderr);raise SystemExit(r.returncode)
