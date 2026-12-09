"""Qualify the exact M15 transfer shader subset with the production SM3 translator."""
from pathlib import Path
import re, subprocess, sys, tempfile, struct
root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'tools'))
from build_android import MOJO_SOURCES
copy=(root/'android/host/rhi_copy.inc').read_text()
arrays='\n'.join('static const unsigned '+name+'[]={' + re.search(r'static const uint32_t '+name+r'\[\]=\{(.*?)\};',copy,re.S).group(1)+'};' for name in ('vs','ps'))
source='''#include "mojoshader.h"
#include <assert.h>
#include <stdio.h>
''' +arrays+'''
static void parse(const unsigned *bc,unsigned bytes,int pixel) {
 const MOJOSHADER_parseData *p=MOJOSHADER_parse(MOJOSHADER_PROFILE_GLSLES,"main",(const unsigned char *)bc,bytes,NULL,0,NULL,0,NULL,NULL,NULL);
 for(int i=0;i<p->error_count;++i)fprintf(stderr,"%s\\n",p->errors[i].error);
 assert(!p->error_count && p->sampler_count==pixel && p->uniform_count==0 && p->constant_count==0);
 if(pixel)assert(p->samplers[0].index==0 && p->samplers[0].type==MOJOSHADER_SAMPLER_2D);
 puts(p->output);MOJOSHADER_freeParseData(p);
}
int main(void){parse(vs,sizeof vs,0);parse(ps,sizeof ps,1);puts("M15 exact SM3 VS/PS: valid, no constants, sole 2D s0 sample: PASS");return 0;}
'''
with tempfile.TemporaryDirectory(prefix='ut3-m15-shader-') as tmp:
 p=Path(tmp);(p/'check.c').write_text(source)
 mojo=root/'reference/mojoshader'
 flags=['-std=gnu11','-O1','-w','-DMOJOSHADER_FLIP_RENDERTARGET','-DMOJOSHADER_DEPTH_CLIPPING','-DMOJOSHADER_VK_ALPHA_TEST','-DSUPPORT_PROFILE_SPIRV=1',*('-DSUPPORT_PROFILE_'+n+'=0' for n in ('HLSL','ARB1','ARB1_NV','METAL','GLSPIRV','GLSL120')),'-I'+str(mojo),'-I'+str(root/'android/runtime')]
 subprocess.run(['cc',*flags,str(p/'check.c'),*(str(mojo/name) for name in MOJO_SOURCES),'-lm','-o',str(p/'check')],check=True)
 subprocess.run([str(p/'check')],check=True)

archive=(root/'build/shader-library/stock-shaders.utsl').read_bytes()
count=struct.unpack_from('<I',archive,8)[0]
keys={(h,n) for h,n,variant,*_ in struct.iter_unpack('<QIIII',archive[16:16+24*count]) if not variant}
for name in ('vs','ps'):
 tokens=[int(x.strip(),16) for x in re.search(r'static const uint32_t '+name+r'\[\]=\{(.*?)\};',copy,re.S).group(1).split(',')]
 data=struct.pack('<'+'I'*len(tokens),*tokens);h=1469598103934665603
 for byte in data:h=((h^byte)*1099511628211)&((1<<64)-1)
 print(name+': retained stock archive match='+str((h,len(data)) in keys),flush=True)
