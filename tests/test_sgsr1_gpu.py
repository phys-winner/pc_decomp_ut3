"""Builds test_sgsr1_gpu.c with the NDK and runs it on the device named by UT3_TEST_ANDROID."""
from pathlib import Path
import os, subprocess, sys
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
OUT = ROOT / 'build/sgsr1-test'
OUT.mkdir(parents=True, exist_ok=True)
ndk = Path(os.environ.get('ANDROID_NDK_HOME') or Path(os.environ['LOCALAPPDATA']) / 'Android/Sdk/ndk/27.2.12479018')
clang = next((ndk / 'toolchains/llvm/prebuilt').glob('*/bin/clang*'))
clang = clang.with_name('clang.exe' if os.name == 'nt' else 'clang')
mojo = ROOT / 'reference/mojoshader'
sources = [ROOT / 'tests/test_sgsr1_gpu.c'] + [mojo / name for name in (
    'mojoshader.c', 'mojoshader_common.c', 'profiles/mojoshader_profile_common.c', 'profiles/mojoshader_profile_glsl.c',
    'profiles/mojoshader_profile_d3d.c', 'profiles/mojoshader_profile_bytecode.c', 'profiles/mojoshader_profile_spirv.c')]
binary = OUT / 'test_sgsr1_gpu'
subprocess.run([str(clang), '--target=aarch64-linux-android29', '-O2', '-w', '-DMOJOSHADER_FLIP_RENDERTARGET',
    '-DMOJOSHADER_DEPTH_CLIPPING', '-DMOJOSHADER_VK_ALPHA_TEST',
    *(f'-DSUPPORT_PROFILE_{name}=0' for name in ('HLSL', 'ARB1', 'ARB1_NV', 'METAL', 'GLSPIRV', 'GLSL120')), '-DSUPPORT_PROFILE_SPIRV=1', '-I' + str(mojo), '-I' + str(ROOT / 'android/runtime'), *map(str, sources),
    '-lEGL', '-lGLESv3', '-lm', '-o', str(binary)], check=True)
device = os.environ.get('UT3_TEST_ANDROID')
if not device:
    raise SystemExit('built ' + str(binary) + '; set UT3_TEST_ANDROID to run it')
remote = '/data/local/tmp/ut3-sgsr1'
adb = ['adb', '-s', device]
for path in (binary, ROOT / 'reference/sgsr1/sgsr1_shader_mobile_edge_direction.frag'):
    subprocess.run([*adb, 'push', str(path), remote + '-' + path.name], check=True, stdout=subprocess.DEVNULL)
dump = 'SGSR_DUMP=1 ' if os.environ.get('SGSR_DUMP') else ''
result = subprocess.run([*adb, 'shell', f'chmod 755 {remote}-{binary.name}; {dump}{remote}-{binary.name} '
    f'{remote}-sgsr1_shader_mobile_edge_direction.frag; s=$?; rm -f {remote}-*; exit $s'])
raise SystemExit(result.returncode)
