"""Caller holds the relay lock; verify changed TUs and build the library only."""
from pathlib import Path
import subprocess, sys, time
root=Path(__file__).resolve().parents[1]
label=sys.argv[1] if len(sys.argv)>1 else 'RH12-build'
subprocess.run([sys.executable,'-X','utf8','-B','tests/verify_rh12_ndk.py'],cwd=root,check=True)
for attempt in range(2):
    log=root/'build/relay-20261202'/f'{label}-{attempt}.log'
    with log.open('wb') as out:
        start=time.monotonic()
        p=subprocess.run([sys.executable,'-X','utf8','-B','tools/build_android.py','--shared','--jobs','6'],cwd=root,stdout=out,stderr=subprocess.STDOUT)
    print(f'RH12 full build attempt {attempt+1}: exit {p.returncode}, {time.monotonic()-start:.3f}s',flush=True)
    if not p.returncode: break
    if not attempt:
        for left in range(300,0,-30):
            print(f'Retrying under build-lock rule in {left}s',flush=True);time.sleep(30)
raise SystemExit(p.returncode)
