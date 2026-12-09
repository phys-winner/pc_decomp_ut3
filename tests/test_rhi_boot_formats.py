"""Compare native format publication with literal lifted UPDATE instructions."""
from pathlib import Path
import os, re, subprocess, tempfile
ROOT=Path(__file__).resolve().parents[1]
test=ROOT/'tests/test_rhi_boot.py'
text=test.read_text();ns={'__file__':str(test)}
exec(text[:text.index('with tempfile.TemporaryDirectory')],ns)
source=ns['source'];source=source[:source.index('int main(')]
# Also exercise capability rejection and both UYVY sRGB outcomes; normal case
# still uses the real production format table without modification.
source=source.replace('static int format_supported(', 'static int format_supported_real(')
source=source.replace('#include "rhi_boot.inc"', '''
static unsigned support_case;
static int format_supported_real(uint32_t,uint32_t,uint32_t);
static int format_supported(uint32_t usage,uint32_t type,uint32_t format) {
 if(support_case==1 && format==113)return 0;
 if(support_case>=2 && format==0x59565955u) return usage==0x200u || (usage==0x10000u && support_case==3);
 return format_supported_real(usage,type,format);
}
#include "rhi_boot.inc"
''')
lift=(ns['LIVE']/'generated/ut3/functions_0692.c').read_text()
runtime=(ROOT/'android/runtime/recomp_types.h').read_text()
prefix='enum { FK_CMP, FK_ADD, FK_TEST, FK_EFLAGS };\n'
prefix+='\n'.join(line for line in runtime.splitlines() if line.startswith(('#define CMP_B(', '#define CMP_NE(', '#define CMP_EQ(', '#define TEST_Z(', '#define SET_LO8(', '#define RECOMP_EFLAGS_FIXED ')))+'\n'
prefix+=''.join(ns['function'](runtime,sig) for sig in ('static inline uint32_t recomp_parity8(uint8_t v) {','static inline uint32_t recomp_flags_pack(','static inline uint32_t recomp_flags_sbb('))
def block(first,last):
    a=lift.index('/* 0x'+first+':');a=lift.rfind('\n',0,a)+1
    b=lift.index('/* 0x'+last+':');b=lift.rfind('\n',0,b)+1
    return lift[a:b]
# Supply CheckDeviceFormat HRESULTs using the real host contract; its stack
# decode is the literal D3D9 seven-argument ABI, independent of the native helper.
source += prefix+r'''
#undef RECOMP_ICALL
#undef RECOMP_FLAGS_IN
#define RECOMP_ICALL(va) do { (void)(va); eax=format_supported(MEM32(esp+16),MEM32(esp+20),MEM32(esp+24))?0:0x8876086Au; esp+=28; } while(0)
#define RECOMP_FLAGS_IN() ((void)0)
static void lifted_formats(void) {
 uint32_t eax=0,ebx=0,ecx=0,edx=0,esp=0x20000,ebp=0,esi=0x3000,edi=3;
 uint32_t _flag_a=0,_flag_b=0,_flag_k=0,_cf=0;
 MEM32(esi+8)=0x3100;MEM32(0x3100)=0x3200;
'''
source += block('0158C214','0158C284')
source += 'esp=0x20000;edi=3;ebx=0;\n'+block('0158C359','0158C3C9')+';\n'
source += 'esp=0x20000;edi=1;\n'+block('0158C600','0158C69D')+';\n}\n'
source += r'''
static const uint32_t fields[]={0x1DED7A0,0x1D1A07C,0x1D1A084,0x1D1A0A0,0x1D1A0A8,0x1D1A064,0x1D1A068,0x1D1A15C,0x1D1A1C8,0x1D1A1EC};
int main(void) {
 for(support_case=0;support_case<4;++support_case) for(unsigned enabled=0;enabled<2;++enabled) for(unsigned flags=0;flags<4;++flags) {
  uint32_t expected[sizeof fields/sizeof *fields];
  for(unsigned i=0;i<sizeof fields/sizeof *fields;++i)MEM32(fields[i])=0xDEADBEEFu;
  MEM32(0x1DED7A0)=enabled;MEM32(0x1D1A064)=flags;
  lifted_formats();
  for(unsigned i=0;i<sizeof fields/sizeof *fields;++i)expected[i]=MEM32(fields[i]);
  for(unsigned i=0;i<sizeof fields/sizeof *fields;++i)MEM32(fields[i])=0xBADCAFEu;
  MEM32(0x1DED7A0)=enabled;MEM32(0x1D1A064)=flags;
  rhi_boot_target_formats();
  for(unsigned i=0;i<sizeof fields/sizeof *fields;++i) {
   if(MEM32(fields[i])!=expected[i])fprintf(stderr,"field=%08X actual=%u expected=%u\n",fields[i],MEM32(fields[i]),expected[i]);
   assert(MEM32(fields[i])==expected[i]);
  }
  assert(MEM32(0x1D1A084)==(enabled && support_case!=1?113u:21u));
  assert(MEM32(0x1D1A07C)==(enabled && support_case!=1?8u:4u));
 }
 puts("VSLX5 literal UPDATE/native format parity: 32 cases, 320 fields PASS");return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='ut3-vslx5-formats-') as tmp:
    src=Path(tmp)/'test.c';exe=Path(tmp)/'test';src.write_text(source)
    (Path(tmp)/'recomp_types.h').write_text('#include <stdint.h>\n#include <stddef.h>\n#include <stdlib.h>\n#include <string.h>\n#define VOID_HIDDEN\ntypedef union { uint64_t q[2]; } xmm_t;\ntypedef struct recomp_ehframe_t recomp_ehframe_t;\n')
    cmd=[os.environ.get('CC','cc'),'-std=gnu11','-O1','-Wall','-Wextra','-Werror',
         '-Wno-unused-function','-Wno-unused-variable','-Wno-unused-but-set-variable','-Wno-unused-label','-Wno-missing-field-initializers',
         '-ffunction-sections','-Wl,--gc-sections','-I'+tmp,'-I'+str(ROOT/'android/host'),
         '-I'+str(ROOT/'android/runtime'),'-I'+str(ROOT/'android/texconv'),
         '-I'+str(ns['LIVE']/'reference/dxvk/include/vulkan/include'),str(src),'-lm','-o',str(exe)]
    subprocess.run(cmd,check=True)
    subprocess.run([str(exe)],check=True,timeout=30)
