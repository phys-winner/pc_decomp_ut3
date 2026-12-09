"""Five VR11 regressions; apply both complete activation patches only to scratch."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / 'android/host'
FROZEN = ROOT / 'build/relay-20261202/snap-RH11'

def run_tree(before=False):
    with tempfile.TemporaryDirectory(prefix='ut3-fr11-') as name:
        scratch = Path(name)
        host = scratch / 'android/host'
        shutil.copytree(HOST, host)
        # An activated live tree is already composed; older snapshots still
        # exercise the RH10-first patch order in scratch.
        for patch_name in ('rh10_integration.patch','rh11_integration.patch'):
            marker = '#define RHI_BUFFER_HOOKS' if patch_name.startswith('rh10') else '    rhi_shader_activate();'
            if marker in (host / 'd3d9_device.c').read_text():
                continue
            patch = ROOT / 'tests' / patch_name
            subprocess.run(['git','apply','--check',str(patch)], cwd=scratch, check=True)
            subprocess.run(['git','apply',str(patch)], cwd=scratch, check=True)
        if before:
            for filename in ('d3d9_shader.c','rhi_shader.inc','rhi_vk_program.inc','shader_archive_load.inc'):
                shutil.copyfile(FROZEN / filename, host / filename)
        env = dict(os.environ, RH11_HOST=str(host), FR11_REGRESSIONS='1')
        env.pop('FR11_EXPECT_FAILURE', None)
        if before:
            env['FR11_EXPECT_FAILURE']='1'
        subprocess.run([sys.executable,'-X','utf8','-B',str(ROOT / 'tests/test_rhi_shader.py')], env=env, cwd=ROOT, check=True)
        print('PASS RH10 + RH11 scratch patch composition' + (' (frozen production)' if before else ''), flush=True)

if os.environ.get('FR11_VERIFY_BEFORE'):
    run_tree(before=True)
run_tree()
