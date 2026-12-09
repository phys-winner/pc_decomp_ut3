"""Run the HOOKS2 host gate and retain per-suite outputs and exit codes."""
from pathlib import Path
import json
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
out = root / 'build/relay-20261202'
receipt = out / 'HOOKS2-suites.json'
tests = sorted((root / 'tests').glob('test_rhi_*.py')) + [root / 'tests/test_render_wakeups.py']
results = {}
if len(sys.argv) > 1:
    requested = set(sys.argv[1:])
    assert requested <= {test.stem for test in tests}
    tests = [test for test in tests if test.stem in requested]
    results = json.loads(receipt.read_text()) if receipt.exists() else {}
for test in tests:
    result = subprocess.run([sys.executable, '-X', 'utf8', '-B', str(test)],
        cwd=root, capture_output=True, text=True, errors='replace')
    (out / f'HOOKS2-{test.stem}.log').write_text(result.stdout + result.stderr)
    results[test.stem] = result.returncode
    receipt.write_text(json.dumps(results, indent=2) + '\n')
    print(f'{test.stem}: {result.returncode}', flush=True)
    if result.returncode:
        print((result.stdout + result.stderr)[-4500:], flush=True)
raise SystemExit(int(any(results.values())))
