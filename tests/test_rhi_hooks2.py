"""Exercise live RH10/RH11 payloads together through the GLES compare hooks."""
from pathlib import Path
import os
import subprocess
import sys
from hooks2_fixture import check_mode0_init

root = Path(__file__).resolve().parents[1]
check_mode0_init()
subprocess.run([sys.executable, '-X', 'utf8', '-B', str(root / 'tests/test_rhi_shader.py')],
    cwd=root, env=dict(os.environ, HOOKS2_FIXTURE='1'), check=True)
