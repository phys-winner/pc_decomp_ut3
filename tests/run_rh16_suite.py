"""Run private tests against private sources and read-only retained inputs."""
from pathlib import Path
import json, os, subprocess, sys
root=Path(__file__).resolve().parents[1]
live=Path(os.environ.get('RH16_LIVE',root if (root/'build/android/libut3.json').is_file() else root.parents[2]))
out=root/'verify/suites';out.mkdir(parents=True,exist_ok=True)
shim=root/'verify/python';shim.mkdir(parents=True,exist_ok=True)
(shim/'sitecustomize.py').write_text("""from pathlib import Path
import os
root=Path(os.environ['RH16_PRIVATE'])
live=Path(os.environ['RH16_LIVE'])
original=Path.__truediv__
def dependency(self,other):
    value=str(other).replace(chr(92),'/')
    if self==root and (value.split('/')[0] in ('generated','reference','tools','build') or value.startswith(('android/runtime','android/texconv'))):
        return original(live,other)
    if self==original(root,'android') and value in ('runtime','texconv'): return original(original(live,'android'),other)
    return original(self,other)
Path.__truediv__=dependency
""")
env=dict(os.environ,PYTHONPATH=str(shim),RH16_PRIVATE=str(root),RH16_LIVE=str(live))
results=[]
for test in sorted((root/'tests').glob('test_rhi_*.py')):
    r=subprocess.run([sys.executable,'-B',str(test)],cwd=root,env=env,capture_output=True,text=True,timeout=240)
    (out/(test.stem+'.log')).write_text(r.stdout+r.stderr)
    results.append({'test':test.name,'returncode':r.returncode})
    print(test.name,r.returncode,flush=True)
(out/'results.json').write_text(json.dumps(results,indent=2))
raise SystemExit(any(r['returncode'] for r in results))
