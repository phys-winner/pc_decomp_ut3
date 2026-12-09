"""RH17: execute the two generated movie bodies, with their register ABI intact."""
from pathlib import Path
import ast, os, re, subprocess, tempfile
ROOT=Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
HOST=Path(os.environ.get('M16_HOST',ROOT/'android/host'))

def function(s,sig):
 a=s.index(sig);b=s.index('{',a)+1;depth=1
 while depth:depth+=(s[b]=='{')-(s[b]=='}');b+=1
 return s[a:b]+'\n'

lifted=(_SL5/'generated/ut3/functions_0387.c').read_text()
plane=function(lifted,'void sub_00E0B360(')
frame=function(lifted,'void sub_00E0B480(')
# Never infer argument order from the native decoder. Preserve literal pushes,
# ref retains/releases and EBX width/row stepping from these generated callers.
assert 'edi = MEM32(esp + 0x24)' in plane and 'MEM32(esp + 0x28)' in plane
assert 'PUSH32(esp, ebx)' in plane and 'edi = edi + ebx' in plane
assert 'eax + 0x48' in plane and 'edx + 0x4C' in plane and 'edx + 0x1D4' in plane
assert frame.count('RECOMP_CALL(sub_00E0B360)')==4
assert all(x in frame for x in ('esi + 0x78','esi + 0x7C','esi + 0x80','esi + 0x84','esi + 0x88'))
# Exercise the real same-unit rewrite with the one required merge hook.
builder=Path(os.environ.get('M16_BUILDER',ROOT/'tools/build_android.py')).read_text()
node=next(n for n in ast.parse(builder).body if isinstance(n,ast.FunctionDef) and n.name=='native_same_unit_calls')
namespace={'re':re}
for assignment in ast.parse(builder).body:
 if isinstance(assignment,ast.Assign) and any(isinstance(t,ast.Name) and t.id in ('UE3_NATIVE_TARGETS','PHYSX_NATIVE_TARGETS','WRAPS') for t in assignment.targets):
  exec(ast.get_source_segment(builder,assignment),namespace)
assert 'sub_00E0B360' in namespace['UE3_NATIVE_TARGETS'] and 'sub_00E0B360' in namespace['WRAPS']
exec(ast.get_source_segment(builder,node),namespace)
unit,count=namespace['native_same_unit_calls'](lifted)
assert count==4 and unit.count('RECOMP_CALL(__wrap_sub_00E0B360)')==4
rewritten,count=namespace['native_same_unit_calls'](plane+frame)
assert count==4 and rewritten.count('RECOMP_CALL(__wrap_sub_00E0B360)')==4
plane,frame=rewritten,""
movie=(_SL5/'generated/ut3/functions_0292.c').read_text()
begin=function(movie,'void sub_00C138E0(')
end=function(movie,'void sub_00C139E0(')
render=function(movie,'void sub_00C13AE0(')
assert 'eax + 0x94' in begin and 'eax + 0x98' in end
assert '0x1DEB3E8' in begin and '0x1DEB3E8' in end and '0x1DEB3E8' in render
assert 'sub_00EF5F60' in render and 'sub_00EF59F0' in render
source=(ROOT/'tests/test_rhi_ui.c').read_text().replace('/* LIFTED */',plane+frame)
gl=(HOST/'d3d9_gl.c').read_text()
wrapper=function(gl,'void __wrap_sub_00E0B360(void)\n')
native=(HOST/'rhi_ui.inc').read_text(encoding='utf-8-sig')
if os.environ.get('M16_CASE')=='copy':
 mutation=os.environ.get('M16_MUTATION','row')
 changes={'row':('record.row_bytes);','record.row_bytes - 1);'),
          'flags':('0x800u | (MEM32(ref)', '0x0u | (MEM32(ref)'),
          'esp':('sp + 4, ref, refs - 1','sp + 8, ref, refs - 1'),
          'result':('sp + 4, ref, refs - 1','sp + 4, ref + 4, refs - 1'),
          'refs':('sp + 4, ref, refs - 1','sp + 4, ref, refs - 2')}
 a,b=changes[mutation];assert a in native;native=native.replace(a,b)
source=source.replace('/* NATIVE */',native+'\n#define rhi_ui_active (rhi_mode == 1 || rhi_mode == 2)\n'+wrapper)
with tempfile.TemporaryDirectory(prefix='ut3-rh17-') as name:
 p=Path(name);(p/'test.c').write_text(source)
 flags=['-std=gnu11','-O1','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-Wno-unused-but-set-variable','-Wno-unused-label','-I'+str(HOST)]
 if os.environ.get('RH17_SANITIZE'):flags+=['-fsanitize=address,undefined','-fno-omit-frame-pointer']
 subprocess.run(['cc',*flags,str(p/'test.c'),'-Wl,--wrap=sub_00E0B360','-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
# Plane replacement must not retime Bink, change PCM or replace movie/Canvas shaders.
loading=(HOST/'loading.c').read_text()
assert loading.count('movie_tick_original();')==1
assert 'rhi_ui_movie_tick_route(1);' in loading and 'rhi_ui_movie_tick_route(0);' in loading
assert 'eligible-upload-ticks=' in (HOST/'rhi_trace.inc').read_text()
assert 'BinkNextFrame' not in (HOST/'rhi_ui.inc').read_text(encoding='utf-8-sig')
print('RH17: generated plane/frame ABI, Y/Cr/Cb/alpha, skip, odd sizes, padded destination, queued ownership, mode 0/1/2, real linker wrap and mismatch injection PASS')
