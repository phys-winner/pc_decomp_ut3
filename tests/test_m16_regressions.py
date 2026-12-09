"""M16 before/after regression probes on isolated copies, never private WIP trees."""
from pathlib import Path
import json,os,shutil,subprocess,sys,tempfile
root=Path(__file__).resolve().parents[1];relay=root/'build/relay-20261202';results=[]
def run(case,test,env,expected):
 p=subprocess.run(['wsl','--cd','/mnt/e/static_recompilation/ut3','--exec','env',*[f'{k}={v}' for k,v in env.items()],'python3','-B',f'tests/{test}'],capture_output=True)
 text=p.stdout.decode(errors='replace').replace('\x00','')+p.stderr.decode(errors='replace').replace('\x00','')
 label='fixed' if expected==0 else 'before'
 (relay/f'M16-{case}-{label}.log').write_text(text)
 assert (p.returncode==0)==(expected==0),(case,label,p.returncode,text[-3000:])
 results.append({'case':case,'stage':label,'exit':p.returncode});print(case,label,p.returncode,flush=True)
with tempfile.TemporaryDirectory(prefix='m16-probes-',dir=relay) as tmp:
 host=Path(tmp)/'host';host.mkdir()
 linux='/mnt/e/'+str(host.relative_to(Path('E:/'))).replace('\\','/')
 for case in ('generation','logical','identity','production','legacy','cold','copy','enqueue','counters','builder'):
  for file in (root/'android/host').iterdir():
   if file.is_file():shutil.copyfile(file,host/file.name)
  env={'M16_HOST':linux,'RH16_SANITIZE':'1','RH17_SANITIZE':'1'}
  test='test_rhi_viewport.py' if case in ('generation','logical','identity','production','legacy') else 'test_rhi_ui.py'
  if case not in ('production','legacy','builder'):env['M16_CASE']=case
  run(case,test,env,0)
  target=host/('rhi_viewport.inc' if test=='test_rhi_viewport.py' else 'rhi_ui.inc');s=target.read_text()
  if case=='generation':s=s.replace(' ||\n        backing != v->backing || backing_identity != v->backing_identity ||\n        backing_guest != v->backing_guest || window_serial != v->window_serial','')
  if case=='logical':s=s.replace('have.backing_width = d->backbuffer->width;', 'have.width = d->backbuffer->width; have.height = d->backbuffer->height; have.backing_width = d->backbuffer->width;')
  if case=='identity':s=s.replace('have.backbuffer = d->backbuffer;', 'have.viewport = want->viewport; have.generation = want->generation; have.backbuffer = d->backbuffer;')
  if case=='production':s=s.replace('.unbound = rhi_mode == 2 ? rhi_viewport_unbound(d) : 0','.unbound = rhi_viewport_unbound(d)')
  if case=='legacy':
   gl=host/'d3d9_gl.c';value=gl.read_text();start=value.index('static void d3d_gl_present_legacy(d3d_device *dev)\n{');end=value.index('\n}',start)
   value=value[:end]+value[end:];value=value[:start]+value[start:].replace('    d3d_rt_frame_wait(1);','    if (rhi_present_candidate) rhi_present_observe_legacy(dev, &a, 1);\n    d3d_rt_frame_wait(1);',1);gl.write_text(value)
  if case=='cold':s=s.replace('    uint32_t rhi = MEM32(0x01DEB3E8u);','    (void)rhi_texture_resolve(ref);\n    uint32_t rhi = MEM32(0x01DEB3E8u);')
  if case=='copy':s=s.replace('record = rhi_ui_encode_plane(record, GPTR(source), scratch, record.upload.pitch);','record.hash = rhi_ui_hash(GPTR(source), record.row_bytes, record.row_bytes, record.rows);')
  if case=='enqueue':s=s.replace('rhi_ui_qa.equal &= rhi_ui_qa.records == 1;','/* original had no enqueue coverage */').replace('    if (!rhi_ui_upload_observing) return;','    if (!rhi_ui_upload_observing) return;\n    return;')
  if case=='counters':s=s.replace('if (!rhi_trace_enabled || (rhi_mode != 1 && rhi_mode != 2)) return;','if (!rhi_mode) return;').replace('if (__builtin_expect(rhi_trace_enabled, 0) && rhi_ui_qa.tick_depth) ++rhi_ui_qa.tick_uploads;','++rhi_ui_qa.tick_uploads;')
  if case=='builder':
   builder=host/'build_android.py';builder.write_text((root/'tools/build_android.py').read_text().replace('    "sub_00E0B360",  # Bink plane producer: same-unit E0B480 calls need rewriting\n',''))
   env['M16_BUILDER']=linux+'/build_android.py'
  target.write_text(s)
  run(case,test,env,1)
(relay/'M16-regressions.json').write_text(json.dumps(results,indent=2))
