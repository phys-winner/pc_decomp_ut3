"""Prove reviewed RH18 failures against the normalized merged baseline and fixes.

Run with WSL Python; no private WIP is modified. Cases 2/17 verify deliberately
retained subview behavior and valid half-texel coverage on both versions.
"""
import json
import os
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
relay = root / 'build/relay-20261202'
cases = [(n, 'postfx') for n in (1, 11, 12, 13, 14, 15, 16, 17, 2, 4, 41, 42, 43, 44, 45, 46, 51)]
cases += [(3, 'up'), (5, 'up')]
results = []
for case, fixture in cases:
    for before in (True, False):
        env = dict(os.environ, M18_CASE=str(case))
        if before:
            env['M18_BEFORE'] = '1'
        else:
            env.pop('M18_BEFORE', None)
        p = subprocess.run([sys.executable, '-B', f'tests/test_rhi_{fixture}.py'],
                           cwd=root, env=env, capture_output=True, text=True, timeout=120)
        log = f'M18-regression-{case}-{"before" if before else "fixed"}.log'
        (relay / log).write_text(p.stdout + p.stderr)
        expected_failure = before and case not in (2, 17)
        results.append(dict(case=case, fixture=fixture, stage='before' if before else 'fixed',
                            exit=p.returncode, log=log, expected_failure=expected_failure))
        (relay / 'M18-regressions.json').write_text(json.dumps(results, indent=2) + '\n')
        if expected_failure:
            assert p.returncode and ('Assertion' in p.stderr or 'SIGABRT' in p.stderr), p.stderr
        else:
            assert not p.returncode, p.stdout + p.stderr
        print(f'{case} {"before" if before else "fixed"}: {"expected FAIL" if expected_failure else "PASS"}', flush=True)
print('PASS: M18 before/fixed behavioral regressions')
