from pathlib import Path
import shutil,subprocess,os
root=Path.cwd();out=root/'build/relay-20261202/M15-frozen-host';out.mkdir(exist_ok=True)
for p in (root/'android/host').iterdir():
 if p.is_file():shutil.copyfile(p,out/p.name)
for p in (root/'build/relay-20261202/M15-RH15/android/host').iterdir():shutil.copyfile(p,out/p.name)
env=dict(os.environ,RH15_HOST='/mnt/e/static_recompilation/ut3/build/relay-20261202/M15-frozen-host',RH15_BASE='1')
r=subprocess.run(['wsl','--cd','/mnt/e/static_recompilation/ut3','--exec','env','RH15_HOST='+env['RH15_HOST'],'RH15_BASE=1','python3','-B','tests/test_rhi_copy.py'],capture_output=True)
(root/'build/relay-20261202/M15-frozen.log').write_bytes(r.stdout+r.stderr);print((r.stdout+r.stderr).decode('utf-8',errors='replace'));raise SystemExit(r.returncode)
