"""Shared build capture; build_hooks2.ps1 owns the atomic relay lock."""
from pathlib import Path
import subprocess
import sys
import time

root = Path(__file__).resolve().parents[1]
for attempt in range(2):
    log = root / f'build/relay-20261202/HOOKS2-build-{attempt}.log'
    with log.open('wb') as stream:
        result = subprocess.run([sys.executable, '-X', 'utf8', '-B',
            'tools/build_android.py', '--shared', '--jobs', '6'], cwd=root,
            stdout=stream, stderr=subprocess.STDOUT)
    print(f'Full shared build attempt {attempt + 1}: exit {result.returncode}', flush=True)
    if not result.returncode:
        break
    if not attempt:
        for remaining in range(300, 0, -30):
            print(f'Build retry in {remaining} seconds', flush=True)
            time.sleep(30)
raise SystemExit(result.returncode)
