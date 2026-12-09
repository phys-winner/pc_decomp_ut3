"""Run verification/build under the relay directory lock, releasing on failure."""
from pathlib import Path
import os
import subprocess
import sys
import time
root = Path(__file__).resolve().parents[1]
lock = root / 'build/relay-20261202/build.lock'
assert lock.resolve().parent == (root / 'build/relay-20261202').resolve()
deadline = time.monotonic() + 3600
while True:
    acquired = subprocess.run(['pwsh', '-NoProfile', '-Command',
        "New-Item -ItemType Directory build/relay-20261202/build.lock -ErrorAction Stop | Out-Null"],
        cwd=root, capture_output=True)
    if acquired.returncode == 0:
        break
    if not lock.exists():
        raise RuntimeError(acquired.stderr.decode('utf-8', errors='replace'))
    if time.time() - lock.stat().st_mtime > 5400:
        lock.rmdir()  # empty directory only; never recursively removes data
    elif time.monotonic() >= deadline:
        raise TimeoutError('RH14 build lock timed out')
    else:
        time.sleep(30)

try:
    env = dict(os.environ)
    env['ANDROID_NDK_HOME'] = str(Path(env['LOCALAPPDATA']) / 'Android/Sdk/ndk/27.2.12479018')
    env.setdefault('JAVA_HOME', 'C:/Portable/jdk-24.0.1')
    result = subprocess.run([sys.executable, '-X', 'utf8', '-B', *sys.argv[1:]], cwd=root, env=env)
    raise SystemExit(result.returncode)
finally:
    lock.rmdir()
