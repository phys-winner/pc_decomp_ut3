import ast,copy,hashlib,json,sys,tempfile
from pathlib import Path
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
import build_android as builder

def main():
 tree=ast.parse((ROOT/'tools/build_android.py').read_text())
 fn=next(n for n in ast.walk(tree) if isinstance(n,ast.FunctionDef) and n.name=='compile_one')
 code=compile(ast.fix_missing_locations(ast.Module(body=[copy.deepcopy(fn)],type_ignores=[])),'compile_one','exec')
 with tempfile.TemporaryDirectory() as tmp:
  root=Path(tmp);host=root/'android/host';host.mkdir(parents=True)
  source=host/'device.c';source.write_text('#include "native.inc"\nint value(void){return VALUE;}\n')
  (host/'native.inc').write_text('#include "leaf.inc"\n')
  leaf=host/'leaf.inc';leaf.write_text('#define VALUE 1\n')
  calls=[]
  def compiler(command,**kwargs):
   calls.append(command);Path(command[-1]).write_bytes(leaf.read_bytes())
   return type('Result',(),dict(returncode=0,stderr='',stdout=''))()
  env=dict(vars(builder),ROOT=root,out=root/'out/lib.so',base_digest=b'test',vorbis_headers=b'',
           host_copies=set(),clang='mock-compiler',include_cache={},lto_modules={},
           args=type('Args',(),dict(prefetch_hints=False))())
  if "--before" in sys.argv:
   env["local_include_fingerprint"]=lambda source,host,cache: b"".join((host/name.decode()).read_bytes() for name in sorted(set(builder.re.findall(rb'#include "([A-Za-z0-9_]+\.inc)"',source.read_bytes()))))
  exec(code,env)
  with patch.object(builder.subprocess,'run',compiler):
   obj,cached=env['compile_one']((source,[]));assert not cached
   assert env['compile_one']((source,[]))[1]
   before=builder.sha(obj)
   leaf.write_text('#define VALUE 2\n')
   env['include_cache']={}
   obj,cached=env['compile_one']((source,[]));assert not cached,'nested edit did not rebuild parent TU'
   assert builder.sha(obj)!=before and len(calls)==2
   assert env['compile_one']((source,[]))[1]
  # Deterministic cycle closure, relative directory includes and macro dependencies.
  (host/'leaf.inc').write_text('#include "native.inc"\n#define VALUE 2\n')
  a=builder.local_include_fingerprint(source,host)
  assert a==builder.local_include_fingerprint(source,host)
  (host/'leaf.inc').write_text('#include "native.inc"\n#define VALUE 3\n')
  assert a!=builder.local_include_fingerprint(source,host)
  source.write_text('#include "d3d9_thread.inc"\n#include "rhi_vk_dispatch.inc"\n')
  for name in ('d3d9_thread.inc','d3d9_thread_check.inc','rhi_vk_dispatch.inc','rhi_vk_entrypoints.inc'):
   (host/name).write_text('/* dependency */\n')
  for name in ('d3d9_thread_check.inc','rhi_vk_entrypoints.inc'):
   a=builder.local_include_fingerprint(source,host);(host/name).write_text('/* changed */\n')
   assert a!=builder.local_include_fingerprint(source,host)
 print('M16 recursive include: parent rebuild, cache hit, cycle, special dependencies PASS')
if __name__=='__main__':main()
