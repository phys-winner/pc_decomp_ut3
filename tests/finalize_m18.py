"""Verify port14 evidence, snapshot final inputs, and write bounded relay reports."""
from pathlib import Path
import hashlib
import json
import shutil
import subprocess

root = Path(__file__).resolve().parents[1]
relay = root / 'build/relay-20261202'


def sha(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def line(name, needle):
    return next(i for i, text in enumerate((root / name).read_text().splitlines(), 1) if needle in text)


a = json.loads((relay / 'artifacts-port14.json').read_text())
suites = json.loads((relay / 'port14-suites.json').read_text())
regressions = json.loads((relay / 'M18-regressions.json').read_text())
assert len(suites) == 36 and all(row['status'] == 'PASS' for row in suites)
assert len(regressions) == 38
assert sum(row['expected_failure'] for row in regressions) == 17
assert all(bool(row['exit']) == row['expected_failure'] for row in regressions)
assert a['native_build']['exit'] == a['apk_build']['exit'] == a['ndk_strict']['exit'] == 0
assert not (relay / 'build.lock').exists()
assert a['builder_sha256'] == sha(root / 'tools/build_android.py')
old = json.loads((relay / 'artifacts-port13.json').read_text())
assert old['builder_sha256'] == a['builder_sha256']
for name in ('rhi_copy.inc', 'rhi_viewport.inc', 'rhi_ui.inc', 'rhi_native.inc',
             'rhi_vk_present.inc', 'rhi_vk_program.inc', 'loading.c'):
    assert old['source_sha256'][name] == a['source_sha256'][name], name
for name, digest in a['source_sha256'].items():
    assert sha(root / 'android/host' / name) == digest, name
for output in a['outputs']:
    assert sha(relay / output['path']) == output['sha256'] == sha(root / output['source'])
assert len(a['host_clean']['files']) >= 240 and not a['host_clean']['generated_cache_deleted']
native = json.loads((root / 'build/android/libut3.json').read_text())
assert native['host_cflags_overrides']['android/host/d3d9_resource.c'] == ['-DRHI_UI_UPLOAD_OBSERVER']
endings = json.loads((relay / 'M18-endings.json').read_text())
for name, info in endings.items():
    if not info['exists']:
        continue
    b = (root / name).read_bytes()
    if info['lf'] == info['crlf']:
        assert b.count(b'\n') == b.count(b'\r\n'), name
    elif not info['crlf']:
        assert b'\r' not in b, name
sanitize = (relay / 'M18-postfx-sanitize.log').read_text(errors='replace')
assert 'PASS RH18' in sanitize and 'ERROR: AddressSanitizer' not in sanitize and 'runtime error:' not in sanitize
assert 'eligible-upload-ticks' in (root / 'android/host/rhi_trace.inc').read_text()
prime = json.loads((relay / 'port14-prime.json').read_text())
assert 'compiled 2126/2126 (0 cached)' in (relay / prime['native_log']).read_text(errors='replace')
a['cache_prime'] = prime

snap = relay / 'snap-M18'
files = list(endings) + ['tools/build_android.py', 'tests/build_port14.py',
    'tests/run_port14_suites.py', 'tests/test_m18_regressions.py', 'tests/m18_postfx_regressions.inc',
    'tests/m18_up_regressions.inc', 'tests/finalize_m18.py']
for name in files:
    target = snap / name
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(root / name, target)
    assert sha(target) == sha(root / name)
manifest = {p.relative_to(snap).as_posix(): sha(p) for p in snap.rglob('*')
            if p.is_file() and p.name != 'manifest.json'}
(snap / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
a.update(suites=suites, regressions=regressions, snapshot_sha256=manifest)
a['verification'].update(source_line_endings='PASS', preserved_M15_M16_RH17='PASS',
    postfx_asan_ubsan='PASS', before_fixed_regressions='PASS')
(relay / 'artifacts-port14.json').write_text(json.dumps(a, indent=2) + '\n')

fx = 'android/host/rhi_postfx.inc'
up = 'android/host/rhi_up.inc'
gl = 'android/host/d3d9_gl.c'
legacy = 'android/host/postfx.c'
fix = [
    '# M18: RH18 native postfx, VR18 fixes, port14',
    '- Applied all 13 RH18 paths through LF-normalized M18-merge; restored original per-file endings. Trace conflict: retained eligible-upload-ticks, inserted RH18 counters after rhi_present_trace(), preserved movie/texture activation.',
    '- Row19 excluded; wip15..wip19 unchanged. M15 default-off copy interception, M16 present/movie routing, recursive include fingerprint and RH17 builder rewrite hashes match port13.',
    f'- VR18/1: {fx}:{line(fx,"static int rhi_postfx_scene_shader(")} requires a bounded SM3 SceneColorTexture CTAB binding to sampled s0 and a verified identity-position VS; opaque RT Canvas/UI cannot consume the slot. Unknown/stripped signatures fail closed to the original draw.',
    f'- VR18/1: {fx}:{line(fx,"static int rhi_postfx_plan_checked(")} proves clip-space origin/half-texel bounds, full output viewport, capture and output scissor coverage, surviving cull winding, all color writes, solid fill, no alpha/stencil/clip-plane tests or MRTs; original z/w are checked. Filter output stays in the admitted full-frame rect.',
    '- VR18/1 tests: cases 1/11 reject +0.25 clip-X and [96,0,32,64] scissor; 12 rejects RT UI then admits the scene; 13..16 reject mask/cull/unknown VS/alpha test. Each original merged RH18 BEFORE assertion FAIL / fixed PASS. Case 17 half-texel + full scissor BEFORE/AFTER PASS.',
    f'- VR18/2 bounded defer: {fx}:{line(fx,"s->viewport[0] || s->viewport[1]")} retains exact legacy full-backbuffer viewport rejection and one full-frame completion marker. Letterbox and split-screen filtering remain unsupported; neither path filters outside a view. Case 2 BEFORE/AFTER PASS verifies unchanged rejection for both subviews.',
    f'- VR18/3: {up}:{line(up,"static int rhi_up_compat(")} restores RH8 whole-prefix bbox eligibility inside a checked zero-based indexed slice before modes 0/2 legacy postfx. Direct mode 2 separately compares the owned actual referenced slice, including when that gate rejects postfx; nesting suppresses comparisons of synthetic passes.',
    '- VR18/3 test: case 3 indices 4..7 with matching unrelated prefix: BEFORE FAIL / fixed PASS; modes 0/2 submit the slice once, no postfx. Corrupt candidate slice bytes separately produce a mode-2 mismatch.',
    f'- VR18/4: {fx}:{line(fx,"static int rhi_postfx_partial(")} independently revalidates every non-shape condition and proves triangle-area deficit for the sole partial/degenerate exemption; plan.count alone never exempts a rejection.',
    f'- VR18/4: {fx}:{line(fx,"static RhiPostfxPass rhi_postfx_descriptor(")} drives native execution and candidate checks from the same pass descriptors. {gl}:{line(gl,"rhi_postfx_observe_enqueue(d,")} observes published UP geometry, pass count, bindings, extent, sRGB and constants; an ordered mirror receipt detects failed state publication with no second draw/drain/fence.',
    '- VR18/4 tests 4/41..46: forced complete-scene rejection, bad filter binding, missing observations, altered producer bytes, descriptor mutation and wrong actual render binding each BEFORE FAIL / fixed PASS. Existing genuine degenerate difference and nine legacy comparison mutations remain PASS.',
    f'- VR18/5: {up}:{line(up,"queue->postfx_choices =")} gates settings capture by quad topology and recognition by captured nonzero choices; {up}:{line(up,"static int rhi_up_submit_checked(d3d_device *d,")} reuses the checked span. Hashes, resource scans and mirror receipts execute only in mode 2.',
    f'- VR18/5: {legacy}:{line(legacy,"void void_postfx_present(")} and reset check native lifecycle flags before forwarding; startup mode 0 makes neither extra lifecycle call. Acquired native targets still retire across a diagnostic mode flip.',
    '- VR18/5 tests 5/51: disabled choices/no probe, non-quad/no settings read, one indexed span validation and mode-0/no lifecycle forwarding each BEFORE FAIL / fixed PASS.',
    '- Regression evidence: M18-regressions.json and M18-regression-*.log; 17 reviewed-behavior BEFORE failures, 19 fixed passes, two deliberate baseline parity passes. Original merged baseline is M18-merge, never a modified WIP.',
    '- Fixtures use literal D3D9 guest argument shapes, generated 01597B50/01597CD0 slot/pop evidence, independent CTAB layout and real host structs. Production getters, legacy decision/passes, queue producers/consumers and comparison functions are exercised; GPU sinks remain mocked.',
    '- All 36 host suites PASS (30 test_rhi_*.py plus six supplemental); three Windows fallbacks retained. port14-suites.json and port14-test_*.log. RH18 ASan/UBSan PASS: M18-postfx-sanitize.log.',
    '- NDK 27.2.12479018 strict -Wall -Wextra -Werror PASS: d3d9_gl, d3d9_device, rhi_vulkan, loading, d3d9_resource, postfx; retained unused/initializer suppressions. Logs: M18-obj/*.log.',
    '- Full clean of 240 host/dependency object+stamp files under checked build paths; generated cache retained and invalidated by the real header fingerprint. First native pass rebuilt all 2126 TUs, 0 cached; final host clean rebuilt every host object after the area-deficit audit fix. The first receipt failed its source-baseline guard; only the final receipt is copied. No recursive junction removal. Build lock held through native build/package and released.',
    '- Native/APK builds, source/copy/receipt/dependency/packaged-library SHA-256 and final snap-M18 manifest PASS: artifacts-port14.json, build-port14.md.',
    '- Assumptions: serialized producers, one renderer/context and ordered resource retirement. Native admission intentionally supports only the proven signature/identity-VS family; presence/coverage of that family in shipped maps is not established by host fixtures.',
    '- No device, commits or publication. Hardware pixels/orientation/alpha, real scene admission rate, subview filtering, HUD/movie transitions, performance and physical A/V remain unverified.'
]
assert len(fix) <= 45
(relay / 'fix-M18.md').write_text('\n'.join(fix) + '\n')
lines = ['# Integrated port14 build',
    f"Native: PASS (exit 0), {prime['native_seconds']:.3f} s full + {a['native_build']['seconds']:.3f} s final host rebuild; APK: PASS (exit 0), {a['apk_build']['seconds']:.3f} s.",
    'Build lock held through package and released. Logs: port14-prime-native-build.log, port14-native-build.log, port14-apk-build.log.']
for output in a['outputs']:
    lines.append(f"{output['path']}: {output['bytes']} bytes. SHA-256 {output['sha256']}.")
lines += ['Copied/source hashes, APK receipt, dependency hashes, packaged library hash and final snapshot PASS.',
    'Exact UTC times and suite attempts: artifacts-port14.json; per-attempt logs: port14-test_*.log.',
    '| Suite | Result / host | Suite | Result / host |', '|---|---|---|---|']
for i in range(0, len(suites), 2):
    cells = []
    for suite in suites[i:i+2]:
        cells.extend([suite['suite'], suite['status'] + ' / ' + suite['mode']])
    lines.append('| ' + ' | '.join(cells) + ' |')
lines += ['36/36 host suites PASS; six NDK strict TUs, RH18 ASan/UBSan and targeted before/after regressions PASS.',
    'Full host-object clean; generated cache retained, all 2126 TUs rebuilt. snap-M18 holds final inputs; fixes and bounded subview/signature limits: fix-M18.md.',
    'No device or commits. Hardware behavior, real scene admission and performance unverified. Required report existence check passed (exit 0).']
assert len(lines) <= 30, len(lines)
(relay / 'build-port14.md').write_text('\n'.join(lines) + '\n')
subprocess.run(['pwsh', '-NoProfile', '-Command',
    "if (Test-Path 'E:/static_recompilation/ut3/build/relay-20261202/build-port14.md') { exit 0 } else { exit 1 }"], check=True)
print(f'port14 verified; 36 suites, 38 regression runs, reports {len(fix)}/{len(lines)} lines; existence exit 0')
