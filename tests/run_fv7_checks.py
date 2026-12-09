"""Run FV7's required host suites and retain per-suite verification logs."""
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
relay = ROOT / "build/relay-20261202"
for name in ("test_rhi_vk_direct", "test_vk_retain_depth", "test_rhi_vk_present", "test_rhi_fv4",
             "test_rhi_fv4b", "test_rhi_fv5", "test_rhi_fv7", "test_rhi_constants", "test_rhi_draws"):
    result = subprocess.run([sys.executable, "-B", str(ROOT / "tests" / (name + ".py"))],
                            cwd=ROOT, text=True, capture_output=True)
    (relay / ("FV7-" + name + ".log")).write_text(result.stdout + result.stderr)
    print(f"{name}: exit {result.returncode}", flush=True)
    if result.returncode:
        print(result.stdout + result.stderr)
        result.check_returncode()
print("PASS FV7 host verification, including direct/pool ASan+UBSan", flush=True)
