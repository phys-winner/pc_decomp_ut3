"""Verify port13 receipts and write the bounded M16 relay deliverables."""
from pathlib import Path
import hashlib,json,shutil,re,subprocess
root=Path(__file__).resolve().parents[1];relay=root/'build/relay-20261202'
def sha(p):
 with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
def line(path,needle):return next(i for i,s in enumerate((root/path).read_text().splitlines(),1) if needle in s)
a=json.loads((relay/'artifacts-port13.json').read_text());suites=json.loads((relay/'port13-suites.json').read_text())
assert len(suites)==35 and all(x['status']=='PASS' for x in suites)
assert a['native_build']['exit']==a['apk_build']['exit']==0
assert not (relay/'build.lock').exists()
assert a['builder_sha256']==sha(root/'tools/build_android.py')
native=json.loads((root/'build/android/libut3.json').read_text())
assert native['host_cflags_overrides']['android/host/d3d9_resource.c']==['-DRHI_UI_UPLOAD_OBSERVER']
for artifact in a['outputs']:assert sha(relay/artifact['path'])==artifact['sha256']==sha(root/artifact['source'])
for name,h in a['source_sha256'].items():assert sha(root/'android/host'/name)==h
for name,m in json.loads((relay/'M16-endings.json').read_text()).items():
 if not m['exists']:continue
 b=(root/name).read_bytes()
 if m['crlf']==m['lf']:assert b.count(b'\n')==b.count(b'\r\n'),name
 elif not m['crlf']:assert b'\r' not in b,name
assert len(a['host_clean']['files'])>=240 and not a['host_clean']['generated_cache_deleted']
audit=json.loads((relay/'M16-stale-audit/results.json').read_text());assert all(not x['mismatches'] for r in audit.values() for x in r.values())
regressions=json.loads((relay/'M16-regressions.json').read_text());assert len(regressions)==20
assert all((x['exit']==0)==(x['stage']=='fixed') for x in regressions)
assert 'rhi_ui_plane' in (relay/'M16-coverage-before.log').read_text(errors='replace')
assert 'PASS: 2' in (relay/'M16-coverage-fixed.log').read_text(errors='replace')
assert 'PASS' in (relay/'M16-nested-fixed.log').read_text(errors='replace')
assert 'nested edit did not rebuild' in (relay/'M16-nested-before.log').read_text(errors='replace')
assert 'exit 0' in (relay/'M16-fx8-reverse.log').read_text()
assert sha(root/'android/host/rhi_copy.inc')==json.loads((relay/'artifacts-port12.json').read_text())['source_sha256']['rhi_copy.inc']
for suite in ('test_rhi_viewport','test_rhi_ui'):
 text=(relay/f'M16-{suite}-sanitize.log').read_bytes().decode(errors='replace').replace('\x00','')
 assert 'PASS' in text and 'ERROR: AddressSanitizer' not in text and 'runtime error:' not in text
assert (root/'build/android/native_calls/ut3/functions_0387.c').read_text().count('RECOMP_CALL(__wrap_sub_00E0B360)')==4
assert (relay/'M16-movie-call-relocations.log').read_text(encoding='utf-8-sig').count('__wrap_sub_00E0B360')==4
snap=relay/'snap-M16';(snap/'tests').mkdir(exist_ok=True,parents=True);(snap/'tools').mkdir(exist_ok=True)
shutil.copy2(root/'tools/build_android.py',snap/'tools/build_android.py')
tests=['test_rhi_viewport.c','test_rhi_viewport.py','test_rhi_ui.c','test_rhi_ui.py','run_rh16_suite.py','verify_rh16_ndk.py','test_build_nested_includes.py','test_m16_regressions.py','test_m16_coverage.py','test_m16_upload_record.py','audit_m16_stale.py','build_port13.py','run_port13_suites.py','finalize_m16.py']
for name in tests:shutil.copy2(root/'tests'/name,snap/'tests'/name)
manifest={str(p.relative_to(snap)).replace('\\','/'):sha(p) for p in snap.rglob('*') if p.is_file() and p.name!='manifest.json'}
(snap/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
a['suites']=suites;a['snapshot_sha256']=manifest;a['M16_regressions']=regressions
a['cache_prime']=json.loads((relay/'port13-prime.json').read_text())
a['stale_audit']={'path':'M16-stale-audit/results.json','port11':'NO stale checked code','port12':'NO stale checked code','relocation_words_masked':True}
a['verification'].update(fx8_reverse_check='PASS',ndk_row17_coverage_instrumentation='PASS',native_same_unit_movie_calls=4,source_line_endings='PASS')
(relay/'artifacts-port13.json').write_text(json.dumps(a,indent=2)+'\n')
build='tools/build_android.py';vp='android/host/rhi_viewport.inc';ui='android/host/rhi_ui.inc';gl='android/host/d3d9_gl.c';hdr='android/host/rhi_commands.h';trace='android/host/rhi_trace.inc';loading='android/host/loading.c'
fix=[
'Port11 verdict: NO stale nested-include code found; 362 fresh snapshot functions match the shipped symbol library.',
'Port12 verdict: NO stale nested-include code found; 369 fresh snapshot functions match the shipped symbol library.',
'# M16: integrated rows 16/17 and build dependency fixes',
'- Evidence: port11 full build 2126/2126, 0 cached; final FR12 build 2125 cached (resource TU rebuilt). Port12 M15 build 2126/2126, 0 cached; its header digest invalidated all TUs.',
'- Texture leaf is direct in device/resource; upload leaf is direct in resource. Copy/targets are nested through native; FR12 parent/header edits and M15 header edits invalidated device. Viewport/UI were absent from both builds.',
'- Snapshot mtimes are copy times after packaging, not last-edit timestamps. Fresh FR12/M15 device/resource compiles resolve that ambiguity: all affected rhi_/texture_ symbols, sizes and non-relocated instruction bytes match; relocation words masked. M16-stale-audit/results.json; original artifact SHA-256 verified.',
'- RH16 then RH17 hunks merged through isolated LF-normalized copies; original LF/CRLF restored. M15 draw opt-in, readback observers, FR12 sampler/trace routing and FX8 retained; rhi_copy.inc hash unchanged.',
f'- VR16/1 + VR17/4: {build}:{line(build,"def local_include_fingerprint(")} recursively fingerprints quoted local includes, cycle-safe with per-build read cache and special dependencies. test_build_nested_includes.py runs actual compile_one in a temp tree: direct-only BEFORE FAIL, recursive AFTER PASS; cache/cycles/macro leaves checked.',
f'- VR16/2: {vp}:{line(vp,"uint64_t backing_identity =")} tracks backing pointer, guest allocation and surface handle plus Android window serial; resize and dirty Tick advance epochs, direct descriptions refresh. test_m16_regressions.py generation: BEFORE FAIL / AFTER ASan+UBSan PASS (same-size backing, handle reuse, window, resize, Tick).',
f'- VR16/3: {vp}:{line(vp,"RhiPresentRecord have = {{0}};".replace("{{0}}","{0}"))} observes guest logical extent and physical backing separately, derives identity from registry and epoch from refreshed viewport. logical/identity probes: BEFORE FAIL / AFTER sanitized PASS; incorrect identity/generation rejected.',
f'- VR16/4: {vp}:{line(vp,".scene_open = !!d->in_scene, .unbound =")} scans bindings only in mode 2. {gl}:{line(gl,"static void d3d_gl_present_legacy(d3d_device *dev)\n".strip())} has no observer; d3d_gl_present mode 0 calls it directly. production/legacy probes: BEFORE FAIL / AFTER PASS.',
f'- VR17/1: {ui}:{line(ui,"if (!rhi || !rhi_device(rhi) || !rhi_texture_find(ref))")} checks context/alias before COM-capable resolve; unlock validates observed W12/level first. cold probe: BEFORE FAIL / AFTER sanitized PASS, invalid observed refs do not resolve.',
f'- VR17/2: {build}:{line(build,"sub_00E0B360")} joins UE3 targets/WRAPS/full protocol; actual functions_0387.c rewrites all four calls. test_rhi_ui.py uses real builder lists and linker wrap: BEFORE missing hook FAIL / AFTER PASS; built native_calls file and four AArch64 CALL26 relocations also confirm the hook.',
f'- VR17/3: {gl}:{line(gl,"void __wrap_sub_00E0B360(void)")} and local rhi_ui_unlock_entry provide scanned/instrumented C definitions. test_m16_coverage.py: frozen registration BEFORE rhi_ui_plane rejection / AFTER production inventory + strict NDK instrumented GL compile PASS.',
'- Full --function-coverage build not claimed: unrelated pre-existing registration forms (rhi_sampler_create and conditional guest_hot dispatch) reject the complete inventory. RH17 entry inventory/instrumentation itself passes.',
f'- VR17/5: {ui}:{line(ui,"static RhiUIPlaneRecord rhi_ui_encode_plane(")} shares row copy/encoding with a mode-2 scratch sink; shared pure ABI result predicts native returns. {hdr}:{line(hdr,"#ifdef RHI_UI_UPLOAD_OBSERVER")} observes ring-owned records once before commit, resource-TU flag in builder; no second guest operation/upload.',
'- VR17/5 regressions: copy/enqueue probes BEFORE FAIL / AFTER sanitized PASS. Row/flags/ESP/EAX/refcount native mutations detected (M16-native-mutations.log); real texture_upload_raw_record + publication hooks PASS (test_m16_upload_record.py). Corrupt/missing records rejected.',
f'- VR17/6: {loading}:{line(loading,"extern void (*rhi_ui_movie_tick_route)")} calls trace-selected tick route only; {ui}:{line(ui,"if (!rhi_trace_enabled || (rhi_mode != 1 && rhi_mode != 2))")} gates TLS accounting. Trace label is eligible-upload-ticks, explicitly excluding unsupported fallback/outside-tick planes. Mode-0 C wrapper calls original directly. counters probe BEFORE FAIL / AFTER sanitized PASS.',
'- Before probes restore the reviewed faulty operations in isolated copies, rather than modifying WIP trees; M16-regressions.json records 10 BEFORE failures and 10 AFTER passes. Nested dependency and coverage have separate before/after logs.',
'- All 35 host suites PASS (29 test_rhi_*.py + six port12 supplemental suites); guest_hot/terrain/physx_sweep Windows fallback, remainder WSL. port13-suites.json and port13-test_*.log.',
'- ASan/UBSan default viewport/UI suites PASS; mocked real Vulkan WSI/EGL present kernels and limiter/lifecycle coverage retained. FX8 reverse check PASS.',
'- NDK 27.2.12479018: d3d9_gl.c, d3d9_device.c, rhi_vulkan.c, loading.c, d3d9_resource.c strict -Wall -Wextra -Werror PASS (retained unused/initializer suppressions); M16-obj/*.log.',
'- Initial native/APK passes succeeded; the source-baseline guard rejected that receipt after audit amendments. Final build repeated a full clean of 240 host/dependency object+stamp files under checked paths; generated cache retained. Final sources verified against receipts and snap-M16/manifest.json.',
'- Native link/APK, copied/source/dependency/packaged-library SHA-256 verified: build-port13.md and artifacts-port13.json.',
'- Assumes serialized producers, retained guest ABI and ordered retirement. No device or commits. Row17 device/caller-census graduation, hardware pixels, A/V sync, live QA totals and performance remain unverified.'
]
assert len(fix)<=45,len(fix);(relay/'fix-M16.md').write_text('\n'.join(fix)+'\n')
lines=['# Integrated port13 build',f"Native: PASS (exit 0), {a['cache_prime']['native_seconds']:.3f} s full + {a['native_build']['seconds']:.3f} s final host rebuild; APK: PASS (exit 0), {a['apk_build']['seconds']:.3f} s.",'Build lock held through package and released. Logs: port13-native-build.log, port13-apk-build.log.']
for o in a['outputs']:lines.append(f"{o['path']}: {o['bytes']} bytes. SHA-256 {o['sha256']}.")
lines+=['Copied/source hashes, APK receipt, dependency hashes, packaged library hash and final snapshot PASS.','Exact UTC times and suite attempts: artifacts-port13.json; per-attempt logs: port13-test_*.log.','| Suite | Result / host | Suite | Result / host |','|---|---|---|---|']
for i in range(0,len(suites),2):
 cells=[]
 for suite in suites[i:i+2]:cells.extend([suite['suite'],suite['status']+' / '+suite['mode']])
 while len(cells)<4:cells.append('')
 lines.append('| '+' | '.join(cells)+' |')
lines+=['35/35 host suites PASS; NDK strict compile, ASan/UBSan viewport/UI, targeted before/after regressions and FX8 reverse check PASS.','Final full host-object clean; generated cache retained. snap-M16 holds final sources/tools/tests; stale-port11/12 verdicts and coverage limits: fix-M16.md.','No device or commits. Row17 graduation, hardware behavior and performance unverified. Required report existence check passed (exit 0).']
assert len(lines)<=30,len(lines);(relay/'build-port13.md').write_text('\n'.join(lines)+'\n')
result=subprocess.run(['pwsh','-NoProfile','-Command',"if (Test-Path 'E:/static_recompilation/ut3/build/relay-20261202/build-port13.md') { exit 0 } else { exit 1 }"])
result.check_returncode();print(f'port13 verified: {len(suites)}/35 suites PASS; reports {len(fix)}/{len(lines)} lines; existence exit 0')
