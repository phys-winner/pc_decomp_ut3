"""Write the requested handoff only after the final build and suites pass."""
from pathlib import Path
import hashlib, json
root=Path(__file__).resolve().parents[1]
out=root/'build/relay-20261202'
suites=json.loads((out/'RH12-suites.json').read_text())
assert len(suites)==len(list((root/'tests').glob('test_rhi_*.py')))+2
assert all(s['status']=='PASS' for s in suites),suites
receipt=json.loads((root/'build/android/libut3.json').read_text())
assert hashlib.file_digest((root/'build/android/libut3.so').open('rb'),'sha256').hexdigest()==receipt['sha256']
for tu,inputs in {
    'd3d9_resource':['d3d9_resource.c','rhi_texture.inc','rhi_upload.inc','rhi_commands.h'],
    'd3d9_device':['d3d9_device.c','rhi_texture.inc','rhi_native.inc','rhi_trace.inc','rhi_commands.h'],
    'rhi_vulkan':['rhi_vk_resources.inc','rhi_commands.h'],
}.items():
    obj=root/f'build/android/obj/android/host/{tu}.o'
    assert obj.stat().st_mtime>=max((root/'android/host'/p).stat().st_mtime for p in inputs), (tu,'stale object')
    assert not (out/f'RH12-obj/{tu}.log').read_text().strip(),tu
build=(out/'RH12-source-final-build-0.log').read_text()
assert 'compiled 2126/2126' in build and receipt['sha256'] in build
lines=[
'# RH12: native texture identity, locks, uploads and bindings',
'- Plan differences: rows 12-13 explicitly include shared wrappers/aliases and region/mip-copy completion; task summary additionally asks for volume creation and Set/GetTexture. Both scopes covered.',
'- android/host/rhi_texture.inc:13,74,223: one enlarged typed allocation, generation, canonical/interface/W12 aliases, native 2D/cube/shared creation; compatibility interfaces borrow that allocation.',
'- android/host/d3d9_resource.c:646: native locks borrow host-only level/face views; COM surface interfaces are created only when legacy/resolve consumers request them. RH14 shares the same image.',
'- android/host/rhi_texture.inc:272,316: native 2D/cube lock/unlock and four W12 ref families; aliases unlink before guest reuse, backend objects retire through the existing queue/fences.',
'- ABI: PE vtables AFF8/AFFC/B000 resolve to 015941B0/015941F0/01594230; 01593850 is a non-deleting body. Literal generated creation and lock/cube-unlock pushes execute in tests/test_rhi_texture.py:40.',
'- Shared/ref parameter layouts also cross-checked against generated/ut3/functions_0692.c and functions_0693.c; the shared memory null result and mip-tail sentinel stay lifted.',
'- android/host/rhi_upload.inc:30,54,105: flags, block bounds, dirty rectangles/mips, source-pitch UpdateSurface, mip-matched UpdateTexture; copy bytes before unlock returns.',
'- Region/mip-copy guest arithmetic and completion behavior remain lifted; all their nested texture lock/unlock producers now enter the typed path. No new direct-call wrapper is needed elsewhere.',
'- android/host/d3d9_resource.c:683: typed upload record uses the existing per-frame ring; existing texture_cache.c matching/prefault, raw DXT and probed ASTC/ETC2 kernels retained. Native GLES volume conversion uploads one owned slice at a time.',
'- android/host/d3d9_device.c:930,1181,1821: typed binding resolution, getter retains, mode activation; state blocks and Reset use the existing single ownership store.',
'- Mode 0 retains legacy creation, lock/update/bind semantics and installs no texture hooks. Mode 2 runs legacy RHI creation/lock/ref operations and checks independent descriptions, outputs, counts and retirement.',
'- Mode 2 captures legacy UpdateTexture/UpdateSurface upload producers without a second GPU submission, compares native row spans and copied ring bytes, and checks bind/get identities and refcounts.',
'- Known legacy difference: UpdateSurface rejects system-copy texture views and mishandles rectangles/source pitch. Native corrects these; mode 2 deliberately counts that fixture mismatch and avoids unsafe legacy reads.',
'- android/host/rhi_texture.inc:43, rhi_trace.inc:246, rhi_vk_resources.inc:240: opt-in [rhi-texture] creates/locks by flag/bytes/conversions/binds/compare/mismatch; comparison totals count with tracing off.',
'- Located game-thread cost: plan retained 1114 sampler binds/frame (historical 2200); legacy texture lock+unlock makes four COM thunk/lookup transitions. Ring copy and render conversion already exist.',
'- Located render upload cost: qa-SERIAL-gles-ut3.log:597,599 records 874 uploads/66.9 ms/3.0 MiB and 180/118.8 ms/6.7 MiB during loading. These are aggregate upload timers, not isolated game-thread timings.',
'- Expected saving: four lock/unlock COM crossings and unused guest surface interfaces removed; typed alias binds replace COM lookup. Same active-upload copy/conversion bandwidth; consumed dirty regions avoid repeat uploads. No measured before/after speedup claimed.',
f'- PASS: all {len(suites)} required suites (every test_rhi_*.py plus render_wakeups and vk_retain_depth), WSL; RH12-suites.json and RH12-test_*.log. State fixture gained texture boundary stubs; assertions retained.',
'- PASS: new test_rhi_texture modes 0/1/2, each type/format/pool, literal caller ABI, all lock flags, dirty mips, partial updates, raw/cache formats, volume uploads, bind/get/refcounts, queued release, Reset ownership and mismatch injections.',
'- PASS: RH12_SANITIZE=1 python3 -B tests/test_rhi_texture.py, ASan/UBSan; RH12-sanitize.log. Driver allocation/submission and cache lookup are mocked.',
'- PASS: NDK 27.2.12479018 d3d9_resource.c, d3d9_device.c, rhi_vulkan.c -Wall -Wextra -Werror with existing suppressions; tests/verify_rh12_ndk.py and RH12-obj/*.log.',
'- PASS: python -X utf8 -B tools/build_android.py --shared --jobs 6, atomic relay lock, full build then final source rebuild; RH12-source-final-build-0.log. Lock released.',
f'- Final libut3.so receipt SHA-256 verified: {receipt["sha256"]}. Object timestamps cover every changed host input.',
'- Scope: eight permitted host files plus tests/ and this report. texture_cache.c and d3d9_gl.c needed no edits; no reserved file was edited.',
'- Assumptions/limits: serialized producer and existing queue/GPU retirement; borrowed COM compatibility remains for unmigrated consumers. Volume LockBox remains pre-existing unsupported (rows 12-13 require 2D/cube locks). Hardware pixels, live gameplay and performance unverified.',
'- No APK, device operation, commit, push or publication. Hooks required outside permitted files: none.',
]
assert len(lines)<=40
(out/'port-RH12.md').write_text('\n'.join(lines)+'\n',encoding='utf-8')
print(f'port-RH12.md: {len(lines)} lines; {len(suites)}/{len(suites)} suites PASS; receipt/current objects PASS')
