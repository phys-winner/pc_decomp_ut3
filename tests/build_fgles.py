"""Capture native stderr safely; build_fgles.ps1 owns the shared build lock."""
from pathlib import Path
import subprocess
import sys
import time

root = Path(__file__).resolve().parents[1]
for attempt in range(2):
    log = root / "build/relay-20261202" / ("FGLES-build.log" if not attempt else "FGLES-build-retry.log")
    with log.open("wb") as stream:
        result = subprocess.run([sys.executable, "-X", "utf8", "-B", "tools/build_android.py",
                                 "--shared", "--jobs", "6"], cwd=root, stdout=stream, stderr=subprocess.STDOUT)
    print(f"Full shared build attempt {attempt + 1}: exit {result.returncode}", flush=True)
    if not result.returncode:
        break
    if not attempt:
        # Another worker may be mid-edit. Preserve its files and retry once.
        for remaining in range(300, 0, -30):
            print(f"Build retry in {remaining} seconds", flush=True)
            time.sleep(30)
raise SystemExit(result.returncode)
