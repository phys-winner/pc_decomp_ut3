"""Run FGLES's host gate and preserve each RHI suite's output."""
from pathlib import Path
import json
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
out = root / "build/relay-20261202"
results = {}
for test in sorted((root / "tests").glob("test_rhi_*.py")):
    result = subprocess.run([sys.executable, "-X", "utf8", "-B", str(test)], cwd=root,
                            capture_output=True, text=True, errors="replace")
    (out / f"FGLES-suite-{test.stem}.log").write_text(result.stdout + result.stderr)
    results[test.stem] = result.returncode
    print(f"{test.stem}: {result.returncode}", flush=True)
    if result.returncode:
        print((result.stdout + result.stderr)[-3000:], flush=True)
(out / "FGLES-suites.json").write_text(json.dumps(results, indent=2) + "\n")
raise SystemExit(int(any(results.values())))
