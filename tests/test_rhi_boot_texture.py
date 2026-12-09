"""SLX5: actual texture/target creators, boot format selection and fail-closed ABI."""
from pathlib import Path
import os, subprocess, tempfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / 'android/host'
# Reuse RH12's production resource/format/COM assembly and mocked ordered driver.
text = (ROOT / 'tests/test_rhi_texture.py').read_text()
ns = {'__file__': str(ROOT / 'tests/test_rhi_texture.py')}
exec(text[:text.index('with tempfile.TemporaryDirectory')], ns)
source, function, live = ns['source'], ns['function'], ns['_SL5']
boot = (HOST / 'rhi_boot.inc').read_text()
device = (HOST / 'd3d9_device.c').read_text()
native = (HOST / 'rhi_native.inc').read_text()
source = source.replace('int rhi_boot_native_enabled(void) { return 0; }', '''
static int rhi_boot_file, rhi_boot_token;
static int rhi_boot_native_on(void);
int rhi_boot_native_enabled(void) { return rhi_boot_native_on(); }
''')
source = source.replace('static d3d_device *rhi_device(uint32_t rhi) { (void)rhi;return &device; }',
    'static d3d_device *g_d3d_device;\n' + function(native, 'static inline int rhi_native_context_matches(') +
    function(native, 'static inline d3d_device *rhi_device('))
# Exercise real resource tokens; force the already tested startup capture result.
resource = (HOST / 'd3d9_resource.c').read_text()
tokens = resource[resource.index('/* RHI_TOKEN_BEGIN'):resource.index('#ifndef RHI_GUEST_OBJECT_DEFINED')]
tokens = tokens.replace('static int rhi_token_ready, rhi_token_on;', 'static int rhi_token_ready=1, rhi_token_on=1;')
# The capture routine is unused: its normal behavior is covered by test_rhi_token.
tokens = tokens.replace(function(tokens, 'static int rhi_token_mode_file('), 'static int rhi_token_mode_file(void) { return 1; }\n')
a = source.index('int rhi_token_active(void) { return 0; }')
b = source.index('static uint32_t rhi_publish(', a)
source = source[:a] + tokens + source[b:]
source = source.replace('static _Noreturn void void_fatal(const char *fmt,...) { fprintf(stderr,"%s\\n",fmt);abort(); }',
    'static _Noreturn void void_fatal(const char *fmt,...) { va_list ap;va_start(ap,fmt);vfprintf(stderr,fmt,ap);va_end(ap);fputc(10,stderr);exit(70); }')
# Count any accidental legacy entry or COM boundary in the slice sequence.
source = source.replace('/* COM */', '')
for sig in ('uint32_t void_com_wrap(', 'uint32_t void_com_release(', 'void *void_com_host('):
    a = source.index('{', source.index(sig)) + 1
    source = source[:a] + '++slx5_com;' + source[a:]
source = source.replace('static uint32_t g_esp,g_eax,g_ecx,g_cur_func;', 'static uint32_t g_esp,g_eax,g_ecx,g_cur_func;\nstatic unsigned slx5_com, slx5_lift;')
for name in ('015938E0','01593F30','01594070'):
    old = function(source, 'void sub_' + name + '(void)')
    source = source.replace(old, 'void sub_' + name + '(void) { ++slx5_lift; rhi_return(g_esp,28,ARG(0)); }\n')
# Use the exact vtable caller argument loads/pushes at 00402E17 (slot +44).
callers = (live / 'generated/ut3/functions_0000.c').read_text()
a = callers.index('L_00402E17:'); b = callers.index('RECOMP_ICALL(eax);', a)
caller = '\n'.join(line for line in callers[a:b].splitlines() if 'PUSH32(' in line or '= MEM32(' in line)
assert 'eax + 0x44' in caller
source = source.replace('case 0x015941B0:', 'case 0x015938E0:return rhi_create_texture2d;\n    case 0x015941B0:')
source = source[:source.index('int main(int argc,char **argv)')]
source += '''
void rhi_target_count(unsigned i) { (void)i; }
static int d3d_trace_active(void) { return 0; }
void d3d_gl_clear(d3d_device *d,uint32_t n,uint32_t r,uint32_t f,uint32_t c,float z,uint32_t s)
{(void)d;(void)n;(void)r;(void)f;(void)c;(void)z;(void)s;}
void sub_01594550(void) { ++slx5_lift; rhi_return(g_esp,28,ARG(0)); }
void sub_01594A10(void) { ++slx5_lift; rhi_return(g_esp,28,ARG(0)); }
void sub_0158BBD0(void) { ++slx5_lift; }
void sub_0158D450(void) { ++slx5_lift; }
void sub_0158D470(void) { ++slx5_lift; }
void sub_0158D4A0(void) { ++slx5_lift; }
void sub_01597250(void) { ++slx5_lift; }
#include "rhi_targets.inc"
'''
source += 'void sub_01590FE0(void) { ++slx5_lift; g_esp+=4; }\n'
source += function(boot, 'void rhi_boot_event_init(')
source += function(boot, 'static int rhi_boot_native_on(')
source += function(device, 'static int format_supported(')
source += function(boot, 'static void rhi_boot_target_formats(')
source += '''
static void slx5_caller(uint32_t w, uint32_t h)
{
    uint32_t esp=0x3e00000, ebp=0x3d00000, esi=0, edx=0, eax=0, ecx=0x9000;
    MEM32(ecx)=0x9100;MEM32(0x9144)=0x015938E0;
    MEM32(ebp+8)=0x90000;MEM32(ebp+12)=w;MEM32(ebp+16)=h;
    MEM32(ebp+20)=19;MEM32(ebp+24)=1;MEM32(ebp+28)=2;MEM32(ebp+32)=0;
''' + caller + '''
    PUSH32(esp, RECOMP_RETADDR); g_esp=esp;g_ecx=ecx;
    void_dispatch_find(eax)();
    assert(g_esp==esp+32 && g_eax==0x90000);
}
int main(int argc,char **argv)
{
    assert(argc==4);
    rhi_mode=atoi(argv[2]); texture_mode=rhi_mode;
    rhi_boot_file=atoi(argv[3])&1;rhi_boot_token=(atoi(argv[3])>>1)&1;
    g_d3d_device=&device; device.com.guest=0;
    rhi_context_register(0x9000,&device);
    rhi_context_binding=(RhiContextBinding){0x9000,0,&device};
    MEM32(0x900c)=0;
    if(!strcmp(argv[1],"clear")) {
        g_d3d_device=NULL;prepare(6,1u,0x91000u,1u,0x3f800000u,1u,0u);
        rhi_target_clear();return 1;
    }
    if(!strcmp(argv[1],"event-disabled")) {
        prepare(0);MEM32(0x1DBDD6C)=1;uint32_t sp=g_esp;rhi_boot_event_init();
        assert(!slx5_lift && !g_eax && g_esp==sp+4);return 0;
    }
    if(!strcmp(argv[1],"event")) {
        prepare(0);MEM32(g_ecx+0x14)=0x9000;rhi_boot_event_init();
        assert(slx5_lift==1);return 0;
    }
    if(strcmp(argv[1],"missing-format"))rhi_boot_target_formats();
    if(!strcmp(argv[1],"unbound"))g_d3d_device=NULL;
    if(!strcmp(argv[1],"recording"))device.recording=(void *)1;
    if(!strcmp(argv[1],"fallback")) {
        g_d3d_device=NULL;slx5_caller(588,272);
        assert(slx5_lift==1 && !slx5_com); puts("SLX5 inactive gate preserves lifted fallback");return 0;
    }
    if(!strcmp(argv[1],"allocation")) {
        slx5_fail_allocation=1;slx5_caller(588,272);return 1;
    }
    slx5_caller(!strcmp(argv[1],"zero-size")?0:588,272);
    uint32_t ref=MEM32(0x90000);
    d3d_texture *t=rhi_texture_resolve(ref);
    assert(t && t->width==588 && t->height==272 && t->format==21 && t->usage==1 && t->levels==1 && t->pool==0);
    assert(MEM32(0x1D1A1EC)==21 && MEM32(0x1D1A1C8)==31 && MEM32(0x1D1A15C)==21);
    // Subsequent 010D4651..4662 request: PF19, flags9, resolve from the texture.
    uint32_t flags=!strcmp(argv[1],"bad-target")?3:9;
    prepare(7,0x90004u,588u,272u,19u,ref,flags,0x1AEF704u);
    rhi_target_create2d();
    RhiSurface *s=rhi_surface_find(MEM32(0x90004));assert(s);
    assert(s->surface->width==588 && s->surface->height==272 && s->surface->format==21 && s->surface->usage==1);
    assert(s->surface->container && s->surface->container!=t);
    assert(!slx5_com && !slx5_lift && MEM32(0x900c)==0);
    puts("SLX5 PF19 texture flags2 -> target flags9: native allocations, zero legacy/COM calls");
    return 0;
}
'''
# Deterministic host allocation failure after successful format and device checks.
a = source.index('{', source.index('d3d_texture *d3d_texture_new(')) + 1
source = source[:a] + 'if(slx5_fail_allocation)return NULL;' + source[a:]
source = source.replace('static unsigned slx5_com, slx5_lift;', 'static unsigned slx5_com, slx5_lift;static int slx5_fail_allocation;')
with tempfile.TemporaryDirectory(prefix='ut3-slx5-') as tmp:
    src,exe=Path(tmp)/'test.c',Path(tmp)/'test';src.write_text(source)
    cmd=[os.environ.get('CC','cc'),'-std=gnu11','-O1','-Wall','-Wextra','-Werror',
         '-Wno-unused-function','-Wno-unused-variable','-Wno-missing-field-initializers',
         '-ffunction-sections','-Wl,--gc-sections','-pthread','-I'+str(HOST),
         '-I'+str(live/'android/texconv'),'-I'+str(live/'reference/dxvk/include/vulkan/include'),
         str(src),str(HOST/'rhi_context.c'),'-lm','-o',str(exe)]
    subprocess.run(cmd,check=True)
    cases=[('pass',1,3,0,''),('event-disabled',1,3,0,''),('missing-format',1,3,70,'pf=19 df=00000000'),
           ('unbound',1,3,70,'unbound-or-recording'),('recording',1,3,70,'unbound-or-recording'),
           ('zero-size',1,3,70,'size=0x272'),('allocation',1,3,70,'unsupported-format-size-or-allocation'),
           ('bad-target',1,3,70,'CreateTargetableSurface'),('event',1,3,70,'EventQuery.InitDynamicRHI'),('clear',1,3,70,'Clear cannot use legacy device')]
    cases += [('event',m,g,0,'') for m,g in ((0,3),(2,3),(1,0),(1,1),(1,2))]
    cases += [('fallback',m,g,0,'') for m,g in ((0,3),(2,3),(1,0),(1,1),(1,2))]
    for case,mode,gate,code,diagnostic in cases:
        result=subprocess.run([str(exe),case,str(mode),str(gate)],capture_output=True,text=True,timeout=30)
        assert result.returncode==code and diagnostic in result.stderr, (case,result.returncode,result.stdout,result.stderr)
        print(case,mode,gate,': PASS',result.stdout.strip() or result.stderr.strip(),flush=True)
print('SLX5 native boundary and fail-closed isolation: 20/20 PASS')
