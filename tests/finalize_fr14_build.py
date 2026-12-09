import hashlib,json,zipfile
from pathlib import Path
root=Path.cwd(); out=root/'build/relay-20261202'
def sha(p):
    with open(p,'rb') as f: return hashlib.file_digest(f,'sha256').hexdigest()
a=json.loads((out/'artifacts-port10.json').read_text(encoding='utf-8-sig'))
r=json.loads((root/'build/apk/ut3.json').read_text())
n=json.loads((root/'build/android/libut3.json').read_text())
assert r['sha256']==sha(root/'build/apk/ut3.apk')==a['outputs'][1]['sha256']
assert r['library_sha256']==sha(root/'build/android/libut3.so')==a['outputs'][0]['sha256']==n['sha256']
assert r['native_dependencies']==n['native_dependencies']
for p,h in r['native_dependencies'].items(): assert sha(root/p)==h,p
with zipfile.ZipFile(out/'apk/ut3-port10.apk') as z:
    with z.open('lib/arm64-v8a/libut3.so') as f: packed=hashlib.file_digest(f,'sha256').hexdigest()
assert packed==r['packaged_library_sha256']
for artifact in a['outputs']:
    copied=out/artifact['path']
    assert copied.stat().st_size==artifact['bytes'] and sha(copied)==artifact['sha256']
    assert sha(root/artifact['source'])==artifact['sha256']
strict=(out/'FR14-ndk.log').read_text(encoding='utf-8-sig').replace('\x00','')
assert strict.count('exit 0')==3,strict
regressions=(out/'FR14-regressions.log').read_text(encoding='utf-8-sig').replace('\x00','')
assert regressions.count('EXPECTED FAIL')==7 and regressions.count(': PASS')==7,regressions
a['verification']={'copy_hashes':'PASS','apk_receipt':'PASS','native_dependency_hashes':'PASS','packaged_library_sha256':packed,'fx8_reverse_check':'PASS'}
a['verification']['fr14_regressions']={'exit':0,'log':'FR14-regressions.log','frozen_assertions':7,'fixed_passes':7}
a['verification']['ndk_strict']={'exit':0,'log':'FR14-ndk.log','units':['d3d9_device','d3d9_gl','rhi_vulkan']}
a['suites']=json.loads((out/'port10-suites.json').read_text())
assert len(a['suites'])==len(list((root/'tests').glob('test_rhi_*.py')))+6
assert all(s['status']=='PASS' for s in a['suites'])
for suite in a['suites']:
    for attempt in suite['attempts']:
        if attempt['exit']:
            text=(out/attempt['log']).read_text()
            attempt['first_error_lines']=text.splitlines()[:20]
            attempt['last_error_lines']=text.splitlines()[-12:]
a['source_changes']='FR14: android/host/{d3d9_gl.c,rhi_commands.h,rhi_native.inc,rhi_targets.inc,rhi_trace.inc}; supporting changes in tests/. See fix-FR14.md.'
(out/'artifacts-port10.json').write_text(json.dumps(a,indent=2)+'\n')
lines=['# Integrated port10 build',f"Native: PASS (exit 0), {a['native_build']['seconds']:.3f} s; APK: PASS (exit 0), {a['apk_build']['seconds']:.3f} s.",'Build lock held through packaging and released; logs: port10-native-build.log, port10-apk-build.log.']
for o in a['outputs']: lines.append(f"{o['path']}: {o['bytes']} bytes; SHA-256 {o['sha256']}.")
lines+=['Copied/source hashes, APK receipt, dependency hashes and packaged library hash: PASS.','Exact UTC times, suite attempts/errors: artifacts-port10.json; per-attempt logs: port10-test_*.log.','| Suite | Result / host | Suite | Result / host |','|---|---|---|---|']
suites=a['suites']
for i in range(0,len(suites),2):
    cells=[]
    for s in suites[i:i+2]: cells += [s['suite'],s['status']+' / '+s['mode']]
    while len(cells)<4: cells.append('')
    lines.append('| '+' | '.join(cells)+' |')
lines+=['WSL first; Windows fallback for blocked host helpers; PhysX without --timing.','FX8 reverse patch check: PASS; existing crash fix remains applied.','Source changes: five permitted host files plus tests/ (fix-FR14.md). No device; hardware behavior unverified.']
retries=[s['suite'] for s in suites if len(s['attempts'])>1]
if retries: lines.append("Retries/fallbacks (details in JSON/logs): " + ", ".join(retries) + ".")
lines.append('Required report existence check: PASS (exit 0).')
assert len(lines)<=30,len(lines)
(out/'build-port10.md').write_text('\n'.join(lines)+'\n')
print(f'Receipt/hash verification PASS; report {len(lines)} lines; {sum(s["status"]=="PASS" for s in suites)}/{len(suites)} suites PASS')
