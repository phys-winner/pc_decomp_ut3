from pathlib import Path
import sys,tempfile,os,json,subprocess,re
r=Path.cwd();sys.path.insert(0,str(r/'tools'))
import build_android as b
from function_coverage import CoveragePlan
lifted,_=b.generated_sources(r/'generated')
with tempfile.TemporaryDirectory() as tmp:
 host=r/'android/host/d3d9_gl.c'
 if '--before' in sys.argv:
  text=host.read_text();start=text.index('void __wrap_sub_00E0B360(void)\n');end=text.index('void rhi_ui_install(int mode)',start)
  text=text[:start]+text[end:];text=text.replace('void_dispatch_add(0x00E0B360u, __wrap_sub_00E0B360);','void_dispatch_add(0x00E0B360u, rhi_ui_plane);').replace('void_dispatch_add(0x01593460u, rhi_ui_unlock_entry);','void_dispatch_add(0x01593460u, rhi_ui_unlock);')
  host=Path(tmp)/'d3d9_gl.c';host.write_text(text)
 plan=CoveragePlan.create(r/'generated',lifted,[host],['sub_00E0B360'],Path(tmp))
 text=(r/'android/host/d3d9_gl.c').read_text();instrumented,count=plan.instrument_host(text)
 assert any(x['symbol']=='__wrap_sub_00E0B360' for x in plan.manifest['entries'])
 assert any(x['symbol']=='rhi_ui_unlock_entry' for x in plan.manifest['entries'])
 if '--ndk' in sys.argv:
  receipt=json.loads((r/'build/android/libut3.json').read_text());ndk=Path(os.environ['ANDROID_NDK_HOME'])
  copy=Path(tmp)/'d3d9_gl.instrumented.c';copy.write_text(instrumented)
  flags=receipt['cflags']+['-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-Wno-missing-field-initializers','-I'+str(Path(tmp)),'-I'+str(r/'tools'),'-I'+str(r/'android/launcher/native')]
  subprocess.run([str(ndk/'toolchains/llvm/prebuilt/windows-x86_64/bin/clang.exe'),*flags,'-c',str(copy),'-o',str(Path(tmp)/'coverage.o')],check=True)
 print('Real coverage inventory and host instrumentation PASS:',count)
