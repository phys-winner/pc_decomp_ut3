"""Run the real extracted UP frontend/producer/backend sequence under sanitizers."""
import os
from pathlib import Path
import subprocess
import sys

here = Path(__file__).resolve().parent
env = os.environ.copy()
env["UP_RING_TEST"] = "1"
env["RH8_SANITIZE"] = "1"
subprocess.run([sys.executable, "-B", str(here / "test_rhi_up.py")],
               cwd=here.parent, env=env, check=True, timeout=180)
