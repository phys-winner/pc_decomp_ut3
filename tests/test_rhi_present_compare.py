"""FX15. Torlan-like mode-2 present compares: Begin/End/Present, countdown,
frames-ahead limit 1, and a direct loading present.

The device vtable clears indices (0x1A0) and leaves the vertex declaration.
A live comparator that requires the declaration to be clear fails 2 of every
3 compares (Begin passes; the in-present observe and the post-end compare do
not). Point FX15_HOST at the live android/host to reproduce that failure.
"""
from pathlib import Path
import os, re, subprocess, tempfile
ROOT = Path(__file__).resolve().parents[1]
HOST = Path(os.environ.get('FX15_HOST', os.environ.get('M16_HOST', ROOT / 'android/host')))

def function(s, sig):
    a = s.index(sig)
    b = s.index('{', a) + 1
    depth = 1
    while depth:
        depth += (s[b] == '{') - (s[b] == '}')
        b += 1
    return s[a:b] + '\n'

source = (ROOT / 'tests/test_rhi_viewport.c').read_text()
source = source.replace('#include <assert.h>', '#include <stdarg.h>\n#include <assert.h>', 1)
source = source.replace(
    'static void void_log(const char *f,...) {(void)f;}',
    'static char logbuf[8192];\n'
    'static void void_log(const char *f, ...) {\n'
    '    va_list ap; va_start(ap, f); vsnprintf(logbuf, sizeof logbuf, f, ap); va_end(ap);\n'
    '}')
lifted = (ROOT / 'generated/ut3/functions_0693.c').read_text()
more = (ROOT / 'generated/ut3/functions_0694.c').read_text()
names = ('015961E0', '01595D20', '015960A0', '015962D0', '01596460', '01595FD0', '01595D80', '015972D0')
bodies = '\n'.join(function(lifted if 'void sub_' + n + '(' in lifted else more, 'void sub_' + n + '(') for n in names)
source = source.replace('/* LIFTED */', bodies)

def caller(file, label, slot, hook, setup, saved=False):
    s = (ROOT / ('generated/ut3/' + file)).read_text()
    a = s.index(label + ':')
    b = s.index('RECOMP_ICALL(', a)
    chunk = s[a:b]
    assert re.search(r'MEM32\(\w+ \+ 0x' + slot + r'\)', chunk)
    assert 'goto ' not in chunk and 'RECOMP_CALL' not in chunk
    return ('static void caller_' + hook + '(void) {\n esp=0x100000;ecx=RHI;' + setup + '\n' + chunk +
            '\nPUSH32(esp,RECOMP_RETADDR);rhi_viewport_' + hook + '();' +
            ('esi=POP32_VAL(esp);' if saved else '') + 'assert(esp==0x100000);}\n')

callers = caller('functions_0000.c', 'L_00403627', 'A8', 'create',
                 'ebp=0x13000;MEM32(ebp+8)=0x12000;MEM32(ebp+12)=0x10010;MEM32(ebp+16)=640;MEM32(ebp+20)=360;MEM32(ebp+24)=0;', True)
callers += caller('functions_0337.c', 'L_00CFEE82', 'AC', 'resize', 'eax=VIEW+8;ebx=800;ebp=450;edi=0;')
callers += caller('functions_0116.c', 'L_006D7E13', '94', 'begin', 'esi=VIEW+8;')
callers += caller('functions_0292.c', 'L_00C13A9D', '98', 'end', 'esi=VIEW+8;')
source = source.replace('/* CALLERS */', callers)
gl = (HOST / 'd3d9_gl.c').read_text()
source = source.replace('/* PACE */', function(gl, 'void d3d_gl_frame_pace('))
source = source.replace('/* LEGACY_PRESENT */',
                        function(gl, 'static void d3d_gl_present_legacy(d3d_device *dev)\n') +
                        function(gl, 'static void d3d_gl_present_checked(d3d_device *dev)\n'))
source = source.replace('/* INSTALL */', function(gl, 'void rhi_viewport_install('))
main = r'''
int main(void) {
 rhi_viewport_install(2);
 init(); caller_create(); caller_resize();
 color.width=2400; color.height=1080; /* physical backing, logical viewport stays 800x450 */
 rhi_mode=2;
 assert(rhi_present_route==rhi_present_legacy_compare);
 uint64_t c0=rhi_present_counts[RHI_PRESENT_COMPARE], m0=rhi_present_counts[RHI_PRESENT_MISMATCH];
 for (int frame=0; frame<9; ++frame) {
  seed(); caller_begin(); MEM32(RHI+0x54)=0x9000; caller_end();
 }
 uint64_t dc=rhi_present_counts[RHI_PRESENT_COMPARE]-c0, dm=rhi_present_counts[RHI_PRESENT_MISMATCH]-m0;
 fprintf(stderr, "torlan compares=%llu mismatches=%llu frames-ahead-wait=%u decl=%p indices=%p frame=%u\n",
        (unsigned long long)dc, (unsigned long long)dm, wait_limit, device.st.decl, device.st.indices, device.frame);
 /* Begin passes. In-present observe and post-end compare both used to fail. */
 assert(dc==27 && dm==0 && wait_limit==1);
 assert(device.st.decl==(void *)1 && !device.st.indices && device.st.stream_freq[0]==9);
 assert(device.frame==9);
 uint64_t m1=rhi_present_counts[RHI_PRESENT_MISMATCH];
 MEM32(0x1deb44c)=2; seed(); caller_begin(); caller_end();
 assert(MEM32(0x1deb44c)==1 && rhi_present_counts[RHI_PRESENT_MISMATCH]==m1 && device.frame==9);
 seed(); caller_begin(); caller_end();
 assert(!MEM32(0x1deb44c) && MEM32(0x1df2394)==1 && rhi_present_counts[RHI_PRESENT_MISMATCH]==m1);
 seed(); device.in_scene=void_d3d_scene_open=0; /* direct loading present, declaration still bound */
 uint64_t c1=rhi_present_counts[RHI_PRESENT_COMPARE];
 rhi_present_route(&device);
 assert(rhi_present_counts[RHI_PRESENT_COMPARE]==c1+2 && rhi_present_counts[RHI_PRESENT_MISMATCH]==m1);
 assert(wait_limit==1);
 rhi_trace_enabled=0; logbuf[0]=0; rhi_present_trace();
 assert(strstr(logbuf, "mismatches=") && !strstr(logbuf, "mismatch-"));
 rhi_trace_enabled=1; fault=1; seed(); caller_begin(); caller_end(); fault=0;
 logbuf[0]=0; rhi_present_trace();
 assert(strstr(logbuf, "mismatch-interval=") && strstr(logbuf, "mismatch-unbound=0") && strstr(logbuf, "mismatch-size=0"));
 puts("FX15 present compare PASS");
}
'''
source = source[:source.index('int main(void)')] + main
with tempfile.TemporaryDirectory(prefix='ut3-fx15-') as tmp:
    p = Path(tmp)
    (p / 'test.c').write_text(source)
    flags = ['-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
             '-Wno-unused-variable', '-Wno-unused-but-set-variable', '-Wno-unused-label',
             '-Wno-missing-field-initializers', '-ffunction-sections', '-Wl,--gc-sections', '-I' + str(HOST)]
    subprocess.run(['cc', *flags, str(p / 'test.c'), '-lm', '-o', str(p / 'test')], check=True)
    subprocess.run([str(p / 'test')], check=True)
