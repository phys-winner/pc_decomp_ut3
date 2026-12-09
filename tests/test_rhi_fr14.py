"""Six independently failing VR14 regressions, with frozen-production checks."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]

def run(before=False):
    with tempfile.TemporaryDirectory(prefix='ut3-fr14-') as name:
        host = Path(name) / 'host'
        shutil.copytree(ROOT / 'android/host', host)
        if before:
            for source in (ROOT / 'build/relay-20261202/snap-RH14').iterdir():
                shutil.copyfile(source, host / source.name)
        env = dict(os.environ, FR14_HOST=str(host), FR14_REGRESSIONS='1')
        env.pop('FR14_EXPECT_FAILURE', None)
        if before:
            env['FR14_EXPECT_FAILURE'] = '1'
        subprocess.run([sys.executable, '-B', str(ROOT / 'tests/test_rhi_targets.py')], env=env, check=True)
        env['FR14_BIND_COUNTERS'] = '1'
        result = subprocess.run([sys.executable, '-B', str(ROOT / 'tests/test_rhi_fv5.py')],
                                env=env, capture_output=True, text=True)
        if before:
            assert result.returncode and 'Assertion' in result.stderr and '!mode_reads && !target_counter_calls' in result.stderr, result.stdout + result.stderr
            print('FR14 finding 5 real GLES binder: frozen assertion EXPECTED FAIL', flush=True)
        else:
            if result.returncode:
                print(result.stdout + result.stderr)
            result.check_returncode()
            print('FR14 finding 5 real GLES binder: PASS', flush=True)

if os.environ.get('FR14_VERIFY_BEFORE'):
    run(True)
run()
