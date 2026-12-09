"""Run the port10 verification matrix plus the current RHI suites for port14."""
import json
from pathlib import Path
import subprocess
import sys
import time

root = Path(__file__).resolve().parents[1]
relay = root / 'build/relay-20261202'
tests = sorted((root / 'tests').glob('test_rhi_*.py'))
tests += [root / 'tests' / f'test_{name}.py' for name in ('render_wakeups', 'vk_retain_depth',
    'bink_audio_buffering', 'guest_hot', 'guest_terrain', 'physx_sweep')]
selected = set(sys.argv[1:])
existing = json.loads((relay / 'port14-suites.json').read_text()) if selected else []
if selected:
    tests = [test for test in tests if test.stem in selected]
results = []
for test in tests:
    row = {'suite': test.stem, 'attempts': []}
    mode = 'WSL'
    for attempt in (1, 2):
        command = (['wsl', '--cd', '/mnt/e/static_recompilation/ut3', '--exec', 'python3', '-B', f'tests/{test.name}']
                   if mode == 'WSL' else [sys.executable, '-X', 'utf8', '-B', str(test)])
        start = time.monotonic()
        p = subprocess.run(command, cwd=root, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        content = p.stdout.decode('utf-8', errors='replace').replace('\x00', '')
        log = f'port14-{test.stem}-{mode.lower()}-{attempt}.log'
        (relay / log).write_text(content, encoding='utf-8')
        outcome = {'mode': mode, 'exit': p.returncode, 'seconds': time.monotonic()-start, 'log': log}
        row['attempts'].append(outcome)
        if p.returncode == 0:
            break
        outcome.update(first_error_lines=content.splitlines()[:20], last_error_lines=content.splitlines()[-12:])
        if attempt == 2:
            break
        if test.stem == 'test_render_wakeups' and 'TimeoutExpired' in content:
            continue
        if any(s in content for s in ('FileNotFoundError', 'WinError', 'host_environment', 'Windows',
                                      'Failed to attach disk', 'WSL_E_')):
            mode = 'Windows'
            continue
        break
    row.update(status='PASS' if p.returncode == 0 else 'FAIL', mode=outcome['mode'])
    results.append(row)
    (relay / 'port14-suites.json').write_text(json.dumps(([row for row in existing if row['suite'] not in selected] + results) if selected else results, indent=2) + '\n', encoding='utf-8')
    print(f'{test.stem}: {row["status"]} / {row["mode"]}', flush=True)
raise SystemExit(any(row['status'] != 'PASS' for row in results))
