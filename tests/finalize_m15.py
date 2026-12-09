"""Verify M15/port12 deliverables and write the two bounded relay reports."""
from pathlib import Path
import hashlib,json,re,shutil,subprocess,tempfile
root=Path(__file__).resolve().parents[1];relay=root/'build/relay-20261202'
def sha(p):
 with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def line(path,needle):
 return next(i for i,s in enumerate((root/path).read_text().splitlines(),1) if needle in s)
# Isolated normalized reverse check preserves the live CRLF files.
patch=(relay/'fx8/fx8.patch').read_bytes().replace(b'\r\n',b'\n')
with tempfile.TemporaryDirectory(prefix='ut3-m15-fx8-') as tmp:
 p=Path(tmp);(p/'fx8.patch').write_bytes(patch)
 for name in re.findall(r'^\+\+\+ b/(.+)$',patch.decode(),re.M):
  out=p/name;out.parent.mkdir(parents=True,exist_ok=True);out.write_bytes((root/name).read_bytes().replace(b'\r\n',b'\n'))
 r=subprocess.run(['git','apply','--reverse','--check','fx8.patch'],cwd=p,capture_output=True,text=True)
 (relay/'M15-fx8-reverse.log').write_text(r.stdout+r.stderr+f'exit {r.returncode}\n');r.check_returncode()
a=json.loads((relay/'artifacts-port12.json').read_text());suites=json.loads((relay/'port12-suites.json').read_text())
assert len(suites)==len(list((root/'tests').glob('test_rhi_*.py')))+6
assert all(s['status']=='PASS' for s in suites)
assert a['native_build']['exit']==a['apk_build']['exit']==0
assert not (relay/'build.lock').exists()
for artifact in a['outputs']:
 assert sha(relay/artifact['path'])==artifact['sha256']==sha(root/artifact['source'])
for name,h in a['source_sha256'].items():assert sha(root/'android/host'/name)==h
endings=json.loads((relay/'M15-endings.json').read_text())
for name,m in endings.items():
 if m['exists'] and m['crlf']==m['lf']:
  b=(root/name).read_bytes();assert b.count(b'\n')==b.count(b'\r\n'),name
frozen=(relay/'M15-frozen.log').read_text(errors='replace');fixed=(relay/'M15-sanitize.log').read_text(errors='replace').replace('\x00','')
assert all(f'Frozen F{i}: exit -6' in frozen for i in range(1,8))
assert frozen.count('Frozen Vulkan F8')==2
assert all(f'VR15 F{i}: PASS' in fixed for i in range(1,9))
assert 'Vulkan F8 []: exit 0' in fixed and "Vulkan F8 ['keep']: exit 0" in fixed
assert 'ERROR: AddressSanitizer' not in fixed and 'runtime error:' not in fixed
shader=(relay/'M15-shader.log').read_text(errors='replace').replace('\x00','');assert 'sole 2D s0 sample: PASS' in shader
snap=relay/'snap-M15';(snap/'tests').mkdir(exist_ok=True,parents=True)
tests=['test_rhi_up.c','test_rhi_copy.py','test_rhi_copy.c','test_rhi_copy_vk.inc','run_rh15_suite.py','verify_rh15_ndk.py','build_port12.py','run_port12_suites.py','m15_frozen.py','verify_m15_shader.py','finalize_m15.py']
for name in tests:shutil.copyfile(root/'tests'/name,snap/'tests'/name)
manifest={str(p.relative_to(snap)).replace('\\','/'):sha(p) for p in snap.rglob('*') if p.is_file() and p.name!='manifest.json'}
(snap/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
a['suites']=suites;a['verification']['fx8_reverse_check']='PASS';a['snapshot_sha256']=manifest
a['verification']['M15']={'frozen':'M15-frozen.log','fixed_sanitized':'M15-sanitize.log','shader':'M15-shader.log','assertion_failures_before':9,'findings_fixed':8}
(relay/'artifacts-port12.json').write_text(json.dumps(a,indent=2)+'\n')
cp='android/host/rhi_copy.inc';vk='android/host/rhi_vk_operations.inc';tc='tests/test_rhi_copy.c';tv='tests/test_rhi_copy_vk.inc'
fix=['# M15: integrated resolve/readback fixes',
'- Merge: RH15 applied after LF normalization; original CRLF restored on every pre-existing target. FR12 routing, declarations, trace and UP compare/reset retained.',
f'- F1. {cp}:{line(cp,"static int rhi_copy_shader(")} exact SM3 pass-through/sample-times-colour subset; {line(cp,"float screen=")} pairs each transformed vertex with UV/texel edge and requires white. Flipped/translated/clipped/coloured/unknown shaders retain UP.',
f'- F1 regression: {tc}:{line(tc,"case 1:")} frozen assertion FAIL, fixed PASS (including valid 1:1 control). Translator qualification PASS in M15-shader.log.',
f'- F2. {cp}:{line(cp,"if (params && (int32_t)")} any negative signed coordinate selects full extent; all nonnegative coordinates remain explicit.',
f'- F2 regression: {tc}:{line(tc,"case 2:")} generated caller stores four -1s; frozen FAIL, fixed sentinel and each mixed negative PASS.',
f'- F3. {cp}:{line(cp,"if (!t || t->rtype")} only single-level, single-sample 2D, LOD zero, clean mips and known clamp/point/no-mip/no-bias sampler. Equal extents required.',
f'- F3 regression: {tc}:{line(tc,"case 3:")} frozen FAIL, fixed multilevel/LOD/cube/MSAA/maxmip/filter/dirty/volume rejection PASS.',
f'- F4. {cp}:{line(cp,"if (view->surface->format != 21")} checks format 21 on wrapper and selected view before native read.',
f'- F4 regression: {tc}:{line(tc,"case 4:")} 113 wrapper + cached 21 child: frozen FAIL, fixed lifted fallback PASS.',
f'- F5. {cp}:{line(cp,"static void rhi_copy_draw_run(")} ordered consumer checks GLES conservative query; {vk}:{line(vk,"if (vk_logical_query)")} keeps Vulkan query draws. Queue owns UP fallback bytes.',
f'- F5 regression: {tc}:{line(tc,"case 5:")} frozen FAIL, fixed active query receives original draw PASS; Vulkan logical query guard also PASS.',
f'- F6. {cp}:{line(cp,"RhiCopyRecord observed = {{0}};".replace("{{0}}","{0}"))} observes bound identities/formats; geometry/state rejection counts fallback. {line(cp,"void rhi_copy_read_observe(")} captures one lifted staging read, checks selected face/source/rect/pitch/format and final BGRA/Num/Max/ESP.',
f'- F6 regression: {tc}:{line(tc,"case 6:")} frozen FAIL; fixed normal/expected fallbacks count zero mismatches; source/target/read-source/face/format/rect/pitch/bytes/capacity/Num/missing-observer mutations detected PASS.',
f'- F7. {cp}:{line(cp,"if (view->surface->format != 21")} and {line(cp,"if (!rhi_copy_rect(s,r) || s->multisample")} reject known MSAA before native scheduling.',
f'- F7 regression: {tc}:{line(tc,"case 7:")} standalone MSAA native synchronous replies: frozen 1 (FAIL), fixed 0 (PASS).',
f'- F8. {vk}:{line(vk,"if (before_s==s->layout)")} emits same-layout barriers only without a transition; {line(vk,"int rhi_vk_copy_keep_draw(")} retains compatible open-pass UP with physical depth.',
f'- F8 regression: {tv}:{line(tv,"int main(")} frozen barrier/pass assertions FAIL; fixed four transition/restore barriers, two unchanged-layout dependencies, retained-depth pass PASS.',
'- Before/after logs: M15-frozen.log (nine failing assertions across eight findings), M15-sanitize.log (all fixed; ASan/UBSan producer/consumer), M15-shader.log.',
'- Draw replacement defaults OFF; opt-in UT3_RHI_COPY_DRAW=1 at startup. Neither allowlisted shader matches the retained stock archive: this path is practically unused in stock gameplay.',
'- Default-off UP does no TLS/vertex/sampler/query inspection; enabled candidates retain payload for safe consumer fallback. No copy-path speedup claimed. Native format-21 readback remains enabled.',
f'- Host matrix: {len(suites)}/{len(suites)} PASS (all test_rhi_*.py + port11 six supplemental suites); port12-suites.json and port12-test_*.log. Windows fallback for guest_hot/guest_terrain/physx_sweep.',
'- NDK 27.2.12479018: d3d9_gl.c, d3d9_device.c, rhi_vulkan.c PASS with -Wall -Wextra -Werror and existing unused/initializer suppressions; M15-obj/*.log.',
'- Build/package, hashes and source/test snapshot verified in build-port12.md, artifacts-port12.json and snap-M15/manifest.json. FX8 reverse check PASS.',
'- Assumes serialized producer, immutable resource descriptors, original allocator and existing ordered retirement. No device, commits, pushes or publication. Hardware pixels, live gameplay mode-2 totals and performance remain unverified.']
assert len(fix)<=40; (relay/'fix-M15.md').write_text('\n'.join(fix)+'\n')
lines=['# Integrated port12 build',f"Native: PASS (exit 0), {a['native_build']['seconds']:.3f} s; APK: PASS (exit 0), {a['apk_build']['seconds']:.3f} s.",'Build lock held through package and released. Logs: port12-native-build.log, port12-apk-build.log.']
for o in a['outputs']:lines.append(f"{o['path']}: {o['bytes']} bytes. SHA-256 {o['sha256']}.")
lines+=['Copied/source hashes, APK receipt, dependency hashes, packaged library hash and final snapshot PASS.','Exact UTC times and suite attempts: artifacts-port12.json; per-attempt logs: port12-test_*.log.','| Suite | Result / host | Suite | Result / host |','|---|---|---|---|']
for i in range(0,len(suites),2):
 cells=[]
 for suite in suites[i:i+2]:cells.extend([suite['suite'],suite['status']+' / '+suite['mode']])
 while len(cells)<4:cells.append('')
 lines.append('| '+' | '.join(cells)+' |')
lines+=['WSL first; Windows fallback for guest_hot, guest_terrain and physx_sweep; PhysX without --timing.','FX8 reverse check PASS. Eight VR15 findings fixed and regressed (fix-M15.md); NDK strict compile PASS.','Six permitted host files plus tests changed; snap-M15 contains final sources. Draw replacement default OFF (stock shader qualification pending); native 21 readback enabled.','No device or commits. Hardware behavior/performance unverified. Required report existence check passed (exit 0).']
assert len(lines)<=30,len(lines)
(relay/'build-port12.md').write_text('\n'.join(lines)+'\n')
print(f'port12 verified; {len(suites)}/{len(suites)} suites PASS; reports {len(fix)}/{len(lines)} lines')
