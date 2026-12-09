"""Inactive slice diagnostics must not inspect rejected draw state."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
HOST = ROOT / 'android/host'

def function(text, signature):
    start = text.index(signature)
    brace = text.index('{', start)
    depth = 1
    end = brace + 1
    while depth:
        depth += (text[end] == '{') - (text[end] == '}')
        end += 1
    return text[start:end] + '\n'

source = r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <pthread.h>
#include <stdarg.h>
static int rhi_mode, rhi_boot_file, rhi_boot_token;
static unsigned logs;
static char output[1024];
static void void_log(const char *fmt, ...)
{
    va_list ap; va_start(ap,fmt); vsnprintf(output,sizeof output,fmt,ap); va_end(ap); ++logs;
}
'''
source += function((HOST / 'rhi_boot.inc').read_text(), 'static int rhi_boot_native_on(')
source += 'int rhi_boot_native_enabled(void) { return rhi_boot_native_on(); }\n'
source += r'''
#define RHI_SLICE_IMPLEMENTATION
#include "rhi_slice.inc"
typedef struct { unsigned stream; } element;
typedef struct { int count; element elements[16]; } d3d_decl;
typedef struct { void *decl, *vs, *ps, *indices, *streams[16]; } state;
typedef struct { void *rt[4]; state st; } d3d_device;
typedef struct { unsigned flags; } RhiDrawRecord;
enum { RHI_DRAW_INDEXED_BIT=1, RHI_DRAW_UP_BIT=2 };
'''
helper = function((HOST / 'd3d9_gl.c').read_text(), 'static void rhi_slice_draw_failure(')
if os.environ.get('VSLX7_NEGATIVE'):
    helper = helper.replace('    if (!rhi_slice_active()) return;\n', '')
source += helper
source += r'''
int main(void)
{
    unsigned inactive=0;
    for (rhi_mode=0;rhi_mode<=2;++rhi_mode)
        for(rhi_boot_file=0;rhi_boot_file<2;++rhi_boot_file)
            for(rhi_boot_token=0;rhi_boot_token<2;++rhi_boot_token) {
                if(rhi_boot_native_on()) continue;
                /* Null sentinels detect even read-only inspection before the gate. */
                rhi_slice_draw_failure(NULL,NULL,"inactive"); ++inactive;
                rhi_slice_log(); assert(!logs);
            }
    assert(inactive==11);
    rhi_mode=rhi_boot_file=rhi_boot_token=1;
    d3d_decl decl={.count=1};
    RhiDrawRecord draw={0};
    d3d_device dev={0};
    rhi_slice_draw_failure(&dev,&draw,"active");
    assert(logs==1 && strstr(output,"missing-render-target"));
    dev.rt[0]=&dev; dev.st.decl=&decl; dev.st.vs=&dev; dev.st.ps=&dev;
    rhi_slice_draw_failure(&dev,&draw,"active");
    assert(logs==2 && strstr(output,"missing-vertex-stream"));
    puts("VSLX7 inactive diagnostic state untouched: 11 gates; active failures still named");
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix='ut3-vslx7-gate-') as tmp:
    src, exe = Path(tmp)/'test.c', Path(tmp)/'test'
    src.write_text(source)
    cmd = ['cc','-std=gnu11','-O1','-Wall','-Wextra','-Werror','-pthread','-I'+str(HOST),str(src),'-o',str(exe)]
    if os.environ.get('VSLX7_SANITIZE'):
        cmd[1:1]=['-fsanitize=address,undefined','-fno-omit-frame-pointer','-fno-pie','-no-pie']
    subprocess.run(cmd,check=True,timeout=60)
    result=subprocess.run([str(exe)],capture_output=True,text=True,timeout=30)
    if os.environ.get('VSLX7_NEGATIVE'):
        assert result.returncode == -11, result.stdout+result.stderr
        print('VSLX7 original helper: expected SIGSEGV on first inactive null sentinel')
    else:
        assert result.returncode==0, result.stdout+result.stderr
        print(result.stdout.strip())
