"""RH12 production textures, uploads, caller ABI and lifetime regressions."""
from pathlib import Path
import os, re, subprocess, tempfile
ROOT = Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
LIVE = ROOT / 'android/host'
FROZEN = bool(os.environ.get('FR12_FROZEN'))
HOST = Path(os.environ['GOPT_HOST']) if os.environ.get('GOPT_HOST') and not FROZEN else (ROOT / 'build/relay-20261202/snap-RH12' if FROZEN else LIVE)

def function(s, signature):
    a=s.index(signature); b=s.index('{',a)+1; depth=1
    while depth:
        depth+=(s[b]=='{')-(s[b]=='}'); b+=1
    return s[a:b]+'\n'

def instrument(text, signature, code):
    a = text.index('{', text.index(signature)) + 1
    return text[:a] + code + text[a:]

internal=(LIVE/'d3d9_internal.h').read_text()
comh=(LIVE/'com.h').read_text()
resource=(HOST/'d3d9_resource.c').read_text()
device=(HOST/'d3d9_device.c').read_text()
# Actual layouts, actual COM registry, actual format conversions and texture bodies.
types=internal[internal.index('enum {\n    CONV_NONE'):internal.index('typedef struct d3d_buffer {')]
constants=internal[internal.index('#define D3D_OK'):internal.index('/* Format conversions')]
constants+='\n'+'\n'.join(l for l in internal.splitlines() if l.startswith('static const uint8_t IID_'))+'\n#define E_NOINTERFACE_ 0x80004002u\n'
source=(ROOT/'tests/test_rhi_texture.c').read_text()
source=source.replace('/* TYPES */',constants+'\n'+comh[comh.index('typedef struct void_com_class'):comh.index('/* An unimplemented slot')]+types)
source=source.replace('/* COM */',(LIVE/'com.c').read_text().replace('#include "com.h"',''))
formats=(LIVE/'d3d9_format.c').read_text().replace('#include "d3d9_internal.h"','').replace('#include "rhi_vk_api.inc"','')
source=source.replace('/* FORMATS */',formats)
body=resource[resource.index('/* ------------------------------------------------------------------ util */'):resource.index('/* ================================================================= buffers */')]
if not FROZEN:
    body=instrument(body,'void d3d_texture_upload_rect(', 'if (fr12_fault==1 && texture_upload_comparison==2) return;')
    body=instrument(body,'static void record_native_upload(', 'if (fr12_fault==2 && level==1) return;')
    body=body.replace('MEM32(out) = s->pitch;', 'MEM32(out) = s->pitch + (fr12_fault==3);')
source=source.replace('/* RESOURCES */','#include "rhi_texture.inc"\n'+body)
consumers=['static inline uint32_t api_set_texture(', 'COM_METHOD(dev, GetTexture,', 'void d3d_state_release(',
           'static uint32_t system_copy(']
if not FROZEN:
    consumers+=['static uint32_t api_set_texture_checked(', 'static inline uint32_t read_target_data(',
                'COM_METHOD(dev, GetRenderTargetDataNative,']
else:
    consumers+=['COM_METHOD(dev, GetRenderTargetData,']
source=source.replace('/* CONSUMERS */','\n'.join(function(device,s) for s in consumers))
source=source.replace('/* FR12 REGRESSIONS */',(ROOT/'tests/test_rhi_fr12.inc').read_text())
# Cold allocation/ref operations use an independent lifted model. Actual
# generated caller pushes below independently encode the hook stack ABI.
lifted=(_SL5/'generated/ut3/functions_0693.c').read_text()
refs=(_SL5/'generated/ut3/functions_0692.c').read_text()
vas=['015938E0','01593F30','01594070','015933F0','01593460','015934A0','01593500','01594230','015941B0','015941F0']
vas+=['0158D4D0','0158D4F0','0158D520','0158D550','0158D570','0158D5A0','0158D5D0','0158D5F0','0158D620','0158D650','0158D670','0158D6A0']
# Use a small independent lifted model for cold allocations/destruction; the
# audited actual generated bodies' fixed offsets and VAs are checked below.
source=source.replace('/* HOOKS */','#define RHI_TEXTURE_HOOKS\n#include "rhi_texture.inc"\n#undef RHI_TEXTURE_HOOKS\n')
# PE tables are authoritative for deleting entries, rather than similarly named
# non-deleting constructor bodies (01593850 is NOT a stdcall deleting entry).
import struct
pe=(_SL5/'generated/input/UT3.exe').read_bytes(); nt=struct.unpack_from('<I',pe,0x3c)[0]
base=struct.unpack_from('<I',pe,nt+52)[0]
def pe32(va):
    for i in range(struct.unpack_from('<H',pe,nt+6)[0]):
        at=nt+24+struct.unpack_from('<H',pe,nt+20)[0]+40*i
        size,rva,rawsize,raw=struct.unpack_from('<IIII',pe,at+8)
        if rva<=va-base<rva+max(size,rawsize): return struct.unpack_from('<I',pe,raw+va-base-rva)[0]
    raise AssertionError(hex(va))
assert [pe32(v) for v in (0x01BAAFF8,0x01BAAFFC,0x01BAB000)]==[0x015941B0,0x015941F0,0x01594230], [hex(pe32(v)) for v in (0x01BAAFF8,0x01BAAFFC,0x01BAB000)]
for va in vas:
    text=refs if va.startswith('0158D') else lifted
    assert 'void sub_'+va+'(void)' in text
    assert 'void_dispatch_add(0x'+va+'u,' in device, va
# Actual generated caller 00402D80 + 00403090 loads arguments from EBP and
# pushes in reverse order, ending in the hidden output. Execute those literal
# expressions in the C fixture; this is intentionally not a hook-derived ABI.
callers=(_SL5/'generated/ut3/functions_0000.c').read_text()
for va,begin,end,marker in [('00402D80','L_00402E17:','RECOMP_ICALL(eax);','/* CALLER_2D */'),('00403090','L_004030C7:','RECOMP_ICALL(ecx);','/* CALLER_CUBE */')]:
    a=callers.index(begin); b=callers.find(end,a)
    if b<0 or b-a>4500:
        b=callers.index('RECOMP_ICALL(',a)
    chunk=callers[a:b]
    lines=[]
    for line in chunk.splitlines():
        if 'PUSH32(esp,' in line or re.match(r'\s*(esi|edx) = MEM32\(ebp',line): lines.append(line)
    assert len(lines)>=10, (va,lines)
    source=source.replace(marker,'\n'.join(lines))
# Literal lock/unlock pushes from lifted CopyMipToMipAsync and cube streamer.
def instructions(text, first, last):
    a=text.index('/* 0x'+first+':'); a=text.rfind('\n',0,a)+1
    b=text.index('RECOMP_ICALL(',a)
    chunk=text[a:b]
    assert '0x'+last in text[b:b+100]
    return '\n'.join(l for l in chunk.splitlines() if 'PUSH32(' in l or re.match(r'\s*(eax|edx) = ',l))
source=source.replace('/* LOCK_2D_PUSHES */',instructions(lifted,'01593E4E','01593E5D'))
cube_caller=(_SL5/'generated/ut3/functions_0394.c').read_text()
source=source.replace('/* LOCK_CUBE_PUSHES */',instructions(cube_caller,'00E288D2','00E288DE'))
source=source.replace('/* UNLOCK_CUBE_PUSHES */',instructions(cube_caller,'00E2892B','00E28930'))
# Actual Vulkan conversion consumer, with only allocation/submission mocked.
vk=(HOST/'rhi_vk_resources.inc').read_text()
source=source.replace('/* VK_UPLOAD_KERNEL */',function(vk,'static void vk_upload_guest('))
with tempfile.TemporaryDirectory(prefix='ut3-texture-') as tmp:
    src=Path(tmp)/'test.c'; exe=Path(tmp)/'test'; src.write_text(source)
    texture=(HOST/'rhi_texture.inc').read_text()
    texture=instrument(texture, 'void rhi_texture_event(', '++fr12_mode_work;')
    texture=instrument(texture, 'struct d3d_texture *rhi_texture_resolve(', '++fr12_resolves;')
    if FROZEN:
        texture=instrument(texture, 'static void texture_upload_observe(', '++fr12_mode_work;')
    (Path(tmp)/'rhi_texture.inc').write_text(texture)
    if os.environ.get('GOPT_ONLY'):
        subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror',
            '-Wno-unused-function','-Wno-unused-variable','-Wno-missing-field-initializers','-ffunction-sections','-Wl,--gc-sections','-pthread','-I'+str(HOST),
            '-I'+str(LIVE),'-I'+str(_SL5/'android/texconv'),'-I'+str(_SL5/'reference/dxvk/include/vulkan/include'),str(src),str(LIVE/'rhi_context.c'),'-lm','-o',str(exe)],check=True)
        expect_fail=os.environ.get('GOPT_EXPECT_FAIL')=='1'
        for mode in (0,1,2):
            p=subprocess.run([str(exe),str(mode)],capture_output=True,text=True,timeout=60)
            print(f'GOPT mode {mode} rc={p.returncode}',flush=True)
            if p.stdout: print(p.stdout,flush=True)
            if p.stderr: print(p.stderr,flush=True)
            if mode==0: assert p.returncode==0, 'legacy mode 0 must pass'
            elif expect_fail: assert p.returncode!=0, 'native promotion must fail on the live host'
            else: assert p.returncode==0, p.stderr
        print('GOPT texture promotion probe: PASS',flush=True)
        raise SystemExit(0)
    subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-O1','-g','-Wall','-Wextra','-Werror',
        '-Wno-unused-function','-Wno-unused-variable','-Wno-missing-field-initializers', *(['-DFR12_FROZEN'] if FROZEN else []),
        *(['-fsanitize=address,undefined','-fno-omit-frame-pointer','-fno-pie','-no-pie'] if os.environ.get('RH12_SANITIZE') else []),'-ffunction-sections','-Wl,--gc-sections','-pthread','-I'+str(HOST),
        '-I'+str(LIVE),'-I'+str(_SL5/'android/texconv'),'-I'+str(_SL5/'reference/dxvk/include/vulkan/include'),str(src),str(LIVE/'rhi_context.c'),'-lm','-o',str(exe)],check=True)
    cases = [(1,i) for i in (1,2,3,4,5,7,8)] + [(2,6), (0,7)]
    for mode, finding in cases:
        cmd = [str(exe),str(mode),str(finding)]
        if FROZEN:
            p=subprocess.run(cmd,capture_output=True,text=True,timeout=60)
            assert p.returncode and f'FR12 F{finding} ' in p.stderr, (finding, mode, p.stdout, p.stderr)
            print(f'FR12 finding {finding} mode {mode}: EXPECTED FAIL', flush=True)
        else:
            subprocess.run(cmd,check=True,timeout=60)
    if not FROZEN:
        for finding in (1,2,3,4,5): subprocess.run([str(exe),'2',str(finding)],check=True,timeout=60)
        for mode in range(3): subprocess.run([str(exe),str(mode)],check=True,timeout=60)
        print('RH12 textures, native/legacy uploads, generated caller ABI, lifetime: PASS')
