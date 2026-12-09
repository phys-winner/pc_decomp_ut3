"""Run the requested RH14 regression set with per-suite logs."""
from pathlib import Path
import subprocess
import sys
root = Path(__file__).resolve().parents[1]
out = root / 'build/relay-20261202'
failures = []
for test in sorted((root / 'tests').glob('test_rhi_*.py')) + [root / 'tests/test_render_wakeups.py', root / 'tests/test_vk_retain_depth.py']:
    result = subprocess.run([sys.executable, '-B', str(test)], cwd=root, capture_output=True, text=True)
    (out / ('RH14-' + test.stem + '.log')).write_text(result.stdout + result.stderr)
    print(f'{test.stem}: exit {result.returncode}', flush=True)
    if result.returncode:
        failures.append(test.name)
        print((result.stdout + result.stderr)[-10000:], flush=True)
print('Failures:', ', '.join(failures) or 'none', flush=True)
raise SystemExit(bool(failures))
