"""Run the requested final FR8 host gate with separate relay logs."""
from pathlib import Path
import json
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
out = root / "build/relay-20261202"
tests = sorted((root / "tests").glob("test_rhi_*.py"))
tests.append(root / "tests/test_render_wakeups.py")
results = {}
for test in tests:
    result = subprocess.run([sys.executable, "-X", "utf8", "-B", str(test)], cwd=root,
                            capture_output=True, text=True, errors="replace")
    (out / f"FR8-suite-{test.stem}.log").write_text(result.stdout + result.stderr)
    results[test.stem] = result.returncode
    print(f"{test.stem}: {result.returncode}", flush=True)
    if result.returncode:
        print((result.stdout + result.stderr)[-5000:], flush=True)
(out / "FR8-suites.json").write_text(json.dumps(results, indent=2) + "\n")
raise SystemExit(int(any(results.values())))
