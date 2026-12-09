"""Build and verify port14. Run through run_rh14_locked.py to own the relay lock."""
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
import zipfile

root = Path(__file__).resolve().parents[1]
relay = root / 'build/relay-20261202'
files = ('postfx.c','rhi_postfx.inc','rhi_up.inc','rhi_viewport.inc','rhi_ui.inc','d3d9_gl.c','rhi_vk_present.inc','rhi_vk_program.inc','loading.c','rhi_native.inc','rhi_commands.h','rhi_trace.inc','rhi_copy.inc')
units = ('d3d9_gl', 'd3d9_device', 'rhi_vulkan', 'loading', 'd3d9_resource', 'postfx')
python = [sys.executable, '-X', 'utf8', '-B']
report = {}


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def run(command, log):
    started = datetime.now(timezone.utc)
    start = time.monotonic()
    with log.open('wb') as stream:
        result = subprocess.run(command, cwd=root, stdout=stream, stderr=subprocess.STDOUT)
    seconds = time.monotonic() - start
    print(f'{log.name}: exit {result.returncode} ({seconds:.3f}s)', flush=True)
    return {'start_utc': started.isoformat(), 'end_utc': datetime.now(timezone.utc).isoformat(),
            'seconds': seconds, 'exit': result.returncode, 'log': log.name, 'command': command}


def strict_compile():
    receipt = json.loads((root / 'build/android/libut3.json').read_text())
    ndk = Path(os.environ['ANDROID_NDK_HOME'])
    assert ndk.name == '27.2.12479018'
    clang = ndk / 'toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe'
    out = relay / 'M18-obj'
    out.mkdir(exist_ok=True)
    flags = receipt['cflags'] + ['-std=gnu11', '-Wall', '-Wextra', '-Werror',
        '-Wno-unused-function', '-Wno-unused-variable', '-Wno-missing-field-initializers',
        '-Iandroid/launcher/native']
    for unit in units:
        log = out / (unit + '.log')
        result = run([str(clang), *flags, *(['-DRHI_UI_UPLOAD_OBSERVER'] if unit == 'd3d9_resource' else []), '-c', f'android/host/{unit}.c',
                      '-o', str(out / (unit + '.o'))], log)
        if result['exit']:
            print(log.read_text(errors='replace'), flush=True)
            raise SystemExit(result['exit'])
    report['ndk_strict'] = {'exit': 0, 'units': list(units), 'logs': 'M18-obj/*.log'}


def native_build():
    command = python + ['tools/build_android.py', '--shared', '--jobs', '6']
    attempts = report['native_attempts'] = []
    for attempt in (1, 2):
        log = relay / ('port14-native-build.log' if attempt == 1 else 'port14-native-build-retry.log')
        result = run(command, log)
        result['attempt'] = attempt
        attempts.append(result)
        if not result['exit']:
            return result
        content = log.read_text(encoding='utf-8', errors='replace')
        errors = re.findall(r'([^/\\\s:]+\.(?:c|h|inc)):\d+:\d+: (?:fatal )?error:', content)
        if attempt == 2 or not errors or any(name in files for name in errors):
            raise SystemExit(result['exit'])
        time.sleep(300)


def package():
    result = run(python + ['tools/build_apk.py', '--library', 'build/android/libut3.so',
                           '--output', 'build/apk/ut3.apk'], relay / 'port14-apk-build.log')
    if result['exit']:
        raise SystemExit(result['exit'])
    return result


def verify_outputs():
    assert sha(root / 'tools/build_android.py') == report['builder_sha256']
    assert report['source_sha256'] == {name: sha(root / 'android/host' / name) for name in files}
    outputs = report['outputs'] = []
    (relay / 'apk').mkdir(exist_ok=True)
    for source, target in (('build/android/libut3.so', 'apk/libut3-port14.so'),
                           ('build/apk/ut3.apk', 'apk/ut3-port14.apk')):
        copied = relay / target
        shutil.copyfile(root / source, copied)
        digest = sha(copied)
        assert digest == sha(root / source)
        outputs.append({'source': source, 'path': target, 'bytes': copied.stat().st_size, 'sha256': digest})
    native = json.loads((root / 'build/android/libut3.json').read_text())
    apk = json.loads((root / 'build/apk/ut3.json').read_text())
    assert outputs[0]['sha256'] == native['sha256'] == apk['library_sha256']
    assert outputs[1]['sha256'] == apk['sha256']
    assert native['native_dependencies'] == apk['native_dependencies']
    for name, digest in apk['native_dependencies'].items():
        assert sha(root / name) == digest, name
    with zipfile.ZipFile(relay / outputs[1]['path']) as archive:
        with archive.open('lib/arm64-v8a/libut3.so') as library:
            packed = hashlib.file_digest(library, 'sha256').hexdigest()
    assert packed == apk['packaged_library_sha256']
    report['verification'] = {'copy_hashes': 'PASS', 'apk_receipt': 'PASS',
        'native_dependency_hashes': 'PASS', 'packaged_library_sha256': packed}
    print('Copied/source, receipt, dependency and packed library hashes: PASS', flush=True)
    snap = relay / 'snap-M18'
    snap.mkdir(exist_ok=True)
    for name in files:
        shutil.copy2(root / 'android/host' / name, snap / name)
        assert sha(snap / name) == report['source_sha256'][name]


def clean_host_objects():
    objroot = (root / 'build/android/obj').resolve()
    assert objroot.is_relative_to((root / 'build').resolve())
    removed = []
    for directory in (objroot / 'android', objroot / 'reference'):
        assert directory.resolve().is_relative_to(objroot) and not directory.is_junction()
        for path in directory.rglob('*'):
            assert not path.is_junction(), path
            if path.is_file() and path.suffix in ('.o', '.json'):
                assert path.resolve().is_relative_to(objroot)
                path.unlink(); removed.append(str(path.relative_to(root)))
    for suffix in ('.o', '.json'):
        path = objroot / 'build/android/native_sweep' / ('physx_kernels_native' + suffix)
        assert path.resolve().is_relative_to(objroot)
        if path.is_file(): path.unlink(); removed.append(str(path.relative_to(root)))
    report['host_clean'] = {'files': removed, 'generated_cache_deleted': False}
    print(f'Cleaned {len(removed)} host/dependency object and stamp files; retained generated cache', flush=True)

report['builder_sha256'] = sha(root / 'tools/build_android.py')
report['source_sha256'] = {name: sha(root / 'android/host' / name) for name in files}
strict_compile()
if '--strict-only' not in sys.argv:
    clean_host_objects()
    report['native_build'] = native_build()
    report['apk_build'] = package()
    verify_outputs()
    (relay / 'artifacts-port14.json').write_text(json.dumps(report, indent=2) + '\n')
