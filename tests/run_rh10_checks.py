"""Run the complete RH10 host regression gate, retaining per-suite results."""
from pathlib import Path
import json
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
out = root / "build/relay-20261202"
tests = sorted((root / "tests").glob("test_rhi_*.py"))
tests += [root / "tests" / name for name in ("test_render_wakeups.py", "test_vk_retain_depth.py")]
receipt = out / "RH10-suites.json"
results = {}
if len(sys.argv) > 1:
    requested = set(sys.argv[1:])
    assert requested <= {test.stem for test in tests}, requested
    tests = [test for test in tests if test.stem in requested]
    results = json.loads(receipt.read_text()) if receipt.exists() else {}
for test in tests:
    result = subprocess.run([sys.executable, "-X", "utf8", "-B", str(test)], cwd=root,
                            capture_output=True, text=True, errors="replace")
    (out / f"RH10-{test.stem}.log").write_text(result.stdout + result.stderr)
    results[test.stem] = result.returncode
    print(f"{test.stem}: {result.returncode}", flush=True)
    if result.returncode:
        print((result.stdout + result.stderr)[-5000:], flush=True)
receipt.write_text(json.dumps(results, indent=2) + "\n")
raise SystemExit(int(any(results.values())))
