"""Compare fresh snapshot host machine code with the shipped libraries (relocations masked)."""
from pathlib import Path
import hashlib,json,os,shutil,struct,subprocess
from elftools.elf.elffile import ELFFile
root=Path(__file__).resolve().parents[1];relay=root/'build/relay-20261202';out=relay/'M16-stale-audit';out.mkdir(exist_ok=True)
receipt=json.loads((root/'build/android/libut3.json').read_text());ndk=Path(os.environ.get('ANDROID_NDK_HOME',Path(os.environ['LOCALAPPDATA'])/'Android/Sdk/ndk/27.2.12479018'))
clang=ndk/'toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe'
def symbols(elf):return {s.name:s for s in elf.get_section_by_name('.symtab').iter_symbols() if s['st_info']['type']=='STT_FUNC' and s['st_size']}
def compare(obj,library):
 with obj.open('rb') as f,library.open('rb') as g:
  a,b=ELFFile(f),ELFFile(g);sa,sb=symbols(a),symbols(b);compared=[];mismatches=[]
  for name,s in sa.items():
   if not name.startswith(('rhi_','texture_')):continue
   if name not in sb:mismatches.append([name,'missing']);continue
   t=sb[name];sec=a.get_section(s['st_shndx']);linked=b.get_section(t['st_shndx'])
   code=bytearray(sec.data()[s['st_value']:s['st_value']+s['st_size']]);other=bytearray(linked.data()[t['st_value']-linked['sh_addr']:t['st_value']-linked['sh_addr']+t['st_size']])
   if len(code)!=len(other):mismatches.append([name,'size',len(code),len(other)]);continue
   for relsec in a.iter_sections():
    if relsec['sh_type']!='SHT_RELA' or relsec['sh_info']!=s['st_shndx']:continue
    for rel in relsec.iter_relocations():
     pos=rel['r_offset']-s['st_value']
     if 0<=pos<len(code):code[pos:pos+4]=other[pos:pos+4]=bytes(4)
   if code!=other:mismatches.append([name,'code',sum(x!=y for x,y in zip(code,other))])
   else:compared.append(name)
  return {'matched':compared,'mismatches':mismatches}
report={}
for port in (11,12):
 host=out/f'port{port}/host';host.mkdir(parents=True,exist_ok=True)
 for p in (root/'android/host').iterdir():
  if p.is_file():shutil.copyfile(p,host/p.name)
 for snap in (['snap-FR12'] if port==11 else ['snap-FR12','snap-M15']):
  for p in (relay/snap).iterdir():
   if p.is_file() and p.suffix in ('.c','.h','.inc'):shutil.copyfile(p,host/p.name)
 # M15 did not change d3d9_resource.c, and its .h snapshot is authoritative for port12.
 flags=[('-I'+str(host) if f=='-Iandroid/host' else f) for f in receipt['cflags']]+['-std=gnu11','-w']
 rows={}
 for unit in ('d3d9_device','d3d9_resource'):
  obj=host.parent/(unit+'.o');command=[str(clang),*flags,'-c',str(host/(unit+'.c')),'-o',str(obj)]
  p=subprocess.run(command,cwd=root,capture_output=True,text=True);(host.parent/(unit+'.log')).write_text(p.stdout+p.stderr);p.check_returncode()
  rows[unit]=compare(obj,relay/f'apk/libut3-port{port}.so')
  print(port,unit,'matched',len(rows[unit]['matched']),'mismatches',rows[unit]['mismatches'],flush=True)
 report[str(port)]=rows
(out/'results.json').write_text(json.dumps(report,indent=2))
assert all(not x['mismatches'] for rows in report.values() for x in rows.values())
