"""RH15 production producers/consumers; guest layouts come from lifted callers."""
from pathlib import Path
import os,re,subprocess,tempfile,sys
ROOT=Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
HOST=Path(os.environ.get('RH15_HOST',str(ROOT/'android/host')))
BASE=os.environ.get('RH15_BASE')

def function(s,sig):
 a=s.index(sig);b=s.index('{',a)+1;depth=1
 while depth: depth+=(s[b]=='{')-(s[b]=='}');b+=1
 return s[a:b]+'\n'

source=(ROOT/'tests/test_rhi_copy.c').read_text()
internal=(HOST/'d3d9_internal.h').read_text()
source=source.replace('/* HOST_TYPES */',internal[internal.index('struct d3d_surface {'):internal.index('typedef struct d3d_query {')].replace('const MOJOSHADER_parseData *parse;', 'const void *parse;'))
source=source.replace('/* TYPES */',internal[internal.index('enum {\n    CONV_NONE'):internal.index('typedef struct d3d_device d3d_device;')])
formats=(HOST/'d3d9_format.c').read_text().replace('#include "d3d9_internal.h"','').replace('#include "rhi_vk_api.inc"','')
source=source.replace('/* FORMATS */',formats+'\n'+(HOST/'d3d9_texel.c').read_text().replace('#include \"d3d9_internal.h\"',''))
# Use the actual host-only face/mip view allocator, without COM publication.
resource=(HOST/'d3d9_resource.c').read_text()
view_helpers='typedef struct { d3d_surface s; int has_gl; void *vk; } d3d_surface_rt;\n'
view_helpers+=function(resource,'static void level_dims(')
view_helpers+=function(resource,'static d3d_surface *texture_surface_view(')
if 'd3d_surface *rhi_copy_texture_surface(' in resource:
 view_helpers+=function(resource,'d3d_surface *rhi_copy_texture_surface(')
source=source.replace('/* NATIVE_SURFACE_VIEW */',view_helpers)
# Preserve literal push expressions rather than constructing the hook's ABI.
resolve=(_SL5/'generated/ut3/functions_0500.c').read_text()
a=resolve.index('L_010D272E:');b=resolve.index('RECOMP_ICALL(eax);',a)
chunk=resolve[a:b]
assert 'eax + 0x78' in chunk
source=source.replace('/* CALLER_RESOLVE */','\n'.join(l for l in chunk.splitlines() if 'PUSH32(esp,' in l))
read=(_SL5/'generated/ut3/functions_0337.c').read_text()
a=read.index('PUSH32(esp, edi); /* 0x00CFE603');b=read.index('RECOMP_ICALL(edx);',a)
chunk=read[a:b]
assert chunk.count('PUSH32')==7
source=source.replace('/* CALLER_READ */',chunk)
# Execute the generated default FResolveParams stores, including four signed -1s.
params=resolve[resolve.index('MEM32(esp + 0x4) = 0; /* 0x010D26F2'):resolve.index('if (TEST_NZ',resolve.index('MEM32(esp + 0x4) = 0; /* 0x010D26F2'))]
params='\n'.join(l.replace('esp + 0x4','edx').replace('esp + 0x8','edx + 4').replace('esp + 0xC','edx + 8').replace('esp + 0x10','edx + 12').replace('esp + 0x14','edx + 16').replace('= eax;', '= UINT32_MAX;') for l in params.splitlines() if 'MEM32' in l)
source=source.replace('/* CALLER_PARAMS */',params)
source=source.replace('/* PRODUCTION_PACK */','static const uint8_t *rhi_up_index_scratch;\n'+function((ROOT/'android/host/rhi_up.inc').read_text(),'static void rhi_up_pack('))
# Independent SM3 fixture tokens: declarations + mov, then texld/mul only.
vs=[0xfffe0300,0x0200001f,0x80000000,0x900f0000,0x0200001f,0x80000005,0x900f0001,0x0200001f,0x8000000a,0x900f0002,0x0200001f,0x80000000,0xe00f0000,0x0200001f,0x80000005,0xe00f0001,0x0200001f,0x8000000a,0xe00f0002,0x02000001,0xe00f0000,0x90e40000,0x02000001,0xe00f0001,0x90e40001,0x02000001,0xe00f0002,0x90e40002,0xffff]
ps=[0xffff0300,0x0200001f,0x80000005,0x90030000,0x0200001f,0x8000000a,0x900f0001,0x0200001f,0x90000000,0xa00f0800,0x03000042,0x800f0000,0x90e40000,0xa0e40800,0x03000005,0x800f0800,0x80e40000,0x90e40001,0xffff]
source=source.replace('/* SHADER_FIXTURES */','\n'.join('static const uint32_t fixture_'+n+'[]={'+','.join(hex(x) for x in v)+'};' for n,v in [('vs',vs),('ps',ps)]))
lifted=(_SL5/'generated/ut3/functions_0693.c').read_text()
assert 'ret 0xc' in function(lifted,'void sub_015954C0(')
assert 'ret 0x1c' in function(lifted,'void sub_01594D40(')
assert 'ret 4' in function(lifted,'void sub_01594270(')
assert 'sub_01288300' in function(lifted,'void sub_01595480(')
assert 'sub_01288360' in function(lifted,'void sub_01595480(')
with tempfile.TemporaryDirectory(prefix='ut3-rh15-') as tmp:
 p=Path(tmp);(p/'copy.c').write_text(source)
 flags=['-std=gnu11','-O1','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-Wno-missing-field-initializers','-ffunction-sections','-Wl,--gc-sections','-I'+str(HOST)]
 if os.environ.get('RH15_SANITIZE'): flags+=['-fsanitize=address,undefined','-fno-omit-frame-pointer']
 subprocess.run(['cc',*flags,str(p/'copy.c'),'-lm','-o',str(p/'copy')],check=True)
 if BASE:
  results=[subprocess.run([str(p/'copy'),str(f)],capture_output=True,text=True) for f in range(1,8)]
  for f,r in enumerate(results,1): print(f'Frozen F{f}: exit {r.returncode} '+r.stderr.strip(),flush=True)
  assert all(r.returncode for r in results), 'Each regression must fail on RH15'
 else: subprocess.run([str(p/'copy')],check=True)

# Actual Vulkan tracker/barriers and transfer commands, with a deterministic ICD.
context=(HOST/'rhi_vk_context.inc').read_text()
fixture=(ROOT/'tests/test_rhi_vk_present.c').read_text()
fixture=fixture[:fixture.index('int main(')]
fixture=fixture.replace('/* PRODUCTION_STATE */',context[context.index('enum { VK_FRAME_COUNT'):context.index('static VkDeviceSize vk_align')])
fixture=fixture.replace('/* PRODUCTION_SUBMIT */',context[context.index('static void vk_submit('):context.index('static void *vk_stage(')])
fixture=fixture.replace('/* PRODUCTION_DROP */',context[context.index('static void vk_drop_swapchain('):context.index('static void vk_context_destroy(')])
fixture=fixture.replace('/* PRODUCTION_OPERATIONS */','')
fixture=fixture.replace('typedef struct { uint32_t width, height, format; vk_image *image; } d3d_surface;',
 'typedef struct d3d_surface { uint32_t width,height,format; vk_image *image; uint32_t face,level; } d3d_surface;\n#include "rhi_commands.h"'.replace('\\n','\n'))
fixture=fixture.replace('return (vk_attachment){.image = s->image};','return (vk_attachment){.image=s->image,.level=s->level,.layer=s->face};')
extra=(ROOT/'tests/test_rhi_copy_vk.inc').read_text()
a=extra.index('/* KERNEL */')
fixture=fixture.replace('/* PRODUCTION_STATE */','')
# Driver captures are declared before the production target helpers/stubs.
fixture=fixture.replace('static uintptr_t next_handle',extra[:extra.index('/* Minimal device input;')]+'\nstatic uintptr_t next_handle')
fixture+=extra[extra.index('/* Minimal device input;'):a]
fixture=fixture.replace('(void)c; (void)sl; (void)dl; (void)r; assert(s != d && count == 1); ++copies;',
 '(void)c; assert(count==1); if(s==d)assert(sl==VK_IMAGE_LAYOUT_GENERAL && dl==VK_IMAGE_LAYOUT_GENERAL); ++copies;last_copy=*r;copy_sl=sl;copy_dl=dl;')
fixture=fixture.replace('(void)c; (void)sl; (void)dl; (void)r; (void)f; assert(s != d && count == 1); ++blits;',
 '(void)c;(void)sl;(void)dl;(void)f;assert(s!=d && count==1);++blits;last_blit=*r;')
fixture=fixture.replace('(void)c; (void)s; (void)d; (void)f; (void)mc; (void)m; (void)bc; (void)b; (void)ic; (void)i;',
 '(void)c;(void)s;(void)d;(void)f;(void)mc;(void)m;(void)bc;(void)b;assert(ic==1 && i->srcQueueFamilyIndex==VK_QUEUE_FAMILY_IGNORED);++barriers;')
ops=(HOST/'rhi_vk_operations.inc').read_text()
keep=function(ops,'int rhi_vk_copy_keep_draw(') if 'int rhi_vk_copy_keep_draw(' in ops else 'int rhi_vk_copy_keep_draw(d3d_device *d) {(void)d;return 0;}'
fixture+=extra[a:].replace('/* KERNEL */',keep+function(ops,'int rhi_vk_copy_record('))
with tempfile.TemporaryDirectory(prefix='ut3-rh15-vk-') as tmp:
 p=Path(tmp);(p/'copy.c').write_text(fixture)
 subprocess.run(['cc','-std=gnu11','-O1','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-Wno-missing-field-initializers','-ffunction-sections','-Wl,--gc-sections','-I'+str(HOST),'-I'+str(_SL5/'reference/dxvk/include/vulkan/include'),str(p/'copy.c'),'-o',str(p/'copy')],check=True)
 for args in ([],['keep']):
  r=subprocess.run([str(p/'copy'),*args],capture_output=True,text=True)
  print(('Frozen ' if BASE else '')+'Vulkan F8 '+str(args)+': exit '+str(r.returncode),flush=True)
  if BASE:
   print(r.stderr.strip());assert r.returncode, 'F8 must fail on RH15'
  else:
   print(r.stdout+r.stderr,end='');r.check_returncode()
