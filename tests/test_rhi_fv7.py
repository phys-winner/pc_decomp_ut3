"""Run all ten FV7 regressions; --baseline requires each old scenario to assert."""
from pathlib import Path
import argparse
import os
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument("--baseline", type=Path)
args = parser.parse_args()
env = dict(os.environ)
if args.baseline:
    env.update(FV7_BASELINE=str(args.baseline.resolve()), FV7_EXPECT_FAILURES="1")
for script, case in (("test_rhi_fv4b.py", "1"), ("test_rhi_fv7_pools.py", "2"),
                     ("test_rhi_vk_direct.py", "all"), ("test_rhi_vk_present.py", "8"),
                     ("test_rhi_vk_present.py", "9")):
    print(f"FV7 {case}: {script}", flush=True)
    subprocess.run([sys.executable, "-B", str(ROOT / "tests" / script)], env=dict(env, FV7_CASE=case), check=True)
print("PASS all ten FV7 " + ("pre-fix failures" if args.baseline else "regressions"), flush=True)
