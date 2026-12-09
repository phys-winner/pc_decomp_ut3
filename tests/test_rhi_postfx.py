"""Execute RH18 plans/scopes and the unchanged legacy decision with host drivers.
Uses real host layouts and production legacy code; RHI caller/reset ABI remains
covered by test_rhi_up's literal generated Begin/End and native entry fixtures.
"""
from pathlib import Path
import os, subprocess, tempfile
ROOT=Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
LIVE=_SL5
def function(text, signature):
    start=text.index(signature);end=text.index('{',start)+1;depth=1
    while depth:
        depth+=(text[end]=='{')-(text[end]=='}');end+=1
    return text[start:end]+'\n'
BEFORE=ROOT/'build/relay-20261202/M18-merge/android/host'
selected=Path(os.environ.get('POSTFX_HOST', BEFORE if os.environ.get('M18_BEFORE') else ROOT/'android/host'))
HOST=selected
legacy=(selected/'postfx.c').read_text()
source=(ROOT/'tests/test_rhi_postfx.c').read_text()
source=source.replace('/* PACK */','static const uint8_t *rhi_up_index_scratch;\n'+function((selected/'rhi_up.inc').read_text(),'static void rhi_up_pack(')+function((selected/'rhi_up.inc').read_text(),'static int rhi_up_compat('))
source=source.replace('/* LEGACY */',function(legacy,'unsigned rhi_postfx_choices(')+function(legacy,'static int fxpass(')+function(legacy,'int void_postfx_draw('))
# Literal D3D9 guest argument shapes remain in the legacy implementation. The
# generated RHI bodies independently specify primitive/index translation.
lifted=(LIVE/'generated/ut3/functions_0694.c').read_text()
for va,pop in [('01597B50','0x10'),('01597CD0','0x20')]:
    body=function(lifted,'void sub_'+va+'(')
    assert pop in body and ('0x14c' in body.lower() or '0x150' in body.lower())
if os.environ.get('M18_CASE'):
    source=source[:source.index('int main(void)')]
    native=(selected/'rhi_postfx.inc').read_text()
    if os.environ.get('M18_BEFORE'):
        native=native.replace('return rhi_postfx_rectangle(up,vertices,indices,pos,pmin,pmax);',
            'return force_reject?0:rhi_postfx_rectangle(up,vertices,indices,pos,pmin,pmax);')
        shim="""void rhi_postfx_legacy_resources(const uint32_t *a,const uint32_t *b,const uint32_t *c){(void)a;(void)b;(void)c;}
void rhi_postfx_validate_enqueued(struct d3d_device *d){(void)d;}
void rhi_postfx_observe_enqueue(struct d3d_device *d,uint32_t a,uint32_t b,uint32_t c,uint32_t e,uint32_t f,uint32_t g,int h,const void *i,const void *j)
{(void)d;(void)a;(void)b;(void)c;(void)e;(void)f;(void)g;(void)h;(void)i;(void)j;}
"""
    else:
        native=native.replace('return rhi_postfx_plan_checked(d,up,bytes,choices,plan,1);',
            'int ok=rhi_postfx_plan_checked(d,up,bytes,choices,plan,1);return force_reject?0:ok;')
        shim=''
    native=native.replace('    for(unsigned i=0;i<3;++i)if(!rhi_postfx_shader(i))return 0;',
        '    if(force_descriptor)plan.pass[1]=0;\n    for(unsigned i=0;i<3;++i)if(!rhi_postfx_shader(i))return 0;')
    source=source.replace('#include "rhi_postfx.inc"','static int force_reject,force_descriptor;\n'+native+shim)
    source=source.replace('case 65:device.st.textures[a[0]]=a[1]==0x400?&scene:&legacy_textures[(a[1]-0x2000)/16];break;',
        'case 65:device.st.textures[a[0]]=fault==10?&scene:a[1]==0x400?&scene:&legacy_textures[(a[1]-0x2000)/16];break;')
    source=source.replace('            if(fault!=9)rhi_postfx_observe_enqueue',
        '            if(fault==11 && issued==0)GPTR(a[indexed?6:2])[0]^=1;\n            if(fault!=9)rhi_postfx_observe_enqueue')
    lifecycle="""static int lifecycle_spies;
static void spy_present(uint32_t d){++lifecycle_spies;rhi_postfx_present(d);}
static void spy_reset(uint32_t d){++lifecycle_spies;rhi_postfx_reset(d);}
"""
    lifecycle+=function(legacy,'void void_postfx_present(').replace('void_postfx_present(', 'm18_present(').replace('rhi_postfx_present(device)','spy_present(device)')
    lifecycle+=function(legacy,'void void_postfx_reset(').replace('void_postfx_reset(', 'm18_reset(').replace('rhi_postfx_reset(device)','spy_reset(device)')
    source+=lifecycle+(ROOT/'tests/m18_postfx_regressions.inc').read_text()
with tempfile.TemporaryDirectory(prefix='ut3-rh18-') as tmp:
    src=Path(tmp)/'test.c';binary=Path(tmp)/'test';src.write_text(source)
    (Path(tmp)/'recomp_types.h').write_text('#include <stdint.h>\n#include <stddef.h>\n#include <stdlib.h>\n#include <string.h>\n#define VOID_HIDDEN\ntypedef union { uint64_t q[2]; } xmm_t;\ntypedef struct recomp_ehframe_t recomp_ehframe_t;\n')
    flags=['cc','-std=gnu11','-O2','-g','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-Wno-missing-field-initializers',
        '-I'+tmp,'-I'+str(HOST),'-I'+str(LIVE/'android/host'),'-I'+str(LIVE/'android/runtime'),'-I'+str(LIVE/'generated')]
    if os.environ.get('RH18_SANITIZE'):flags+=['-fsanitize=address,undefined','-fno-omit-frame-pointer']
    subprocess.run([*flags,str(src),'-lm','-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True,timeout=30)
