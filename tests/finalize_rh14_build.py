"""Final production verification; run only through run_rh14_locked.py."""
from pathlib import Path
import subprocess
import sys
root = Path(__file__).resolve().parents[1]
assert (root / 'build/relay-20261202/build.lock').is_dir()
subprocess.run([sys.executable, '-X', 'utf8', '-B', 'tests/verify_rh14_ndk.py'], cwd=root, check=True)
subprocess.run([sys.executable, '-X', 'utf8', '-B', 'tools/build_android.py', '--shared', '--jobs', '6'], cwd=root, check=True)
print('RH14 final strict compile and shared build: PASS', flush=True)
