"""SLX5: production buffer/query/viewport fallback branches must fatal in the slice."""
from pathlib import Path
import os, subprocess, tempfile
from rh11_fixture import function
ROOT=Path(__file__).resolve().parents[1]
HOST=ROOT/'android/host'

def assembled(name,variable):
    p=ROOT/'tests'/name;text=p.read_text();ns={'__file__':str(p)}
    exec(text[:text.index('with tempfile.TemporaryDirectory')],ns)
    return ns[variable]

def fatal70(source):
    # Keep each fixture's linkage, substitute only its deterministic fatal sink.
    start=source.index('void void_fatal(')
    # Query fixture has a forward declaration before the definition.
    while source.find(';',start)<source.find('{',start):
        start=source.index('void void_fatal(',start+1)
    body=function(source[start:],'void void_fatal(')
    source=source.replace(body,body[:body.index('{')]+'{ fprintf(stderr,"%s\\n",'+('format' if 'const char *format' in body else 'message' if 'const char *message' in body else 'f')+');exit(70); }\n')
    return source.replace('int rhi_boot_native_enabled(void) { return 0; }','int rhi_boot_native_enabled(void) { return 1; }')

buffer=(ROOT/'tests/test_rhi_fx8.c').read_text()
buffer=fatal70(buffer[:buffer.index('int main(')])+'''
int main(int argc,char **argv) {
 assert(argc==2);guest=calloc(1,0x2000000);g_esp=STACK;g_ecx=RHI;rhi_mode=1;
 MEM32(STACK+4)=OUT;MEM32(STACK+8)=0;MEM32(STACK+12)=0;MEM32(STACK+16)=0;
 if(atoi(argv[1]))rhi_create_index_buffer();else rhi_create_vertex_buffer();return 1;
}
'''
viewport=assembled('test_rhi_viewport.py','source')
viewport=fatal70(viewport[:viewport.index('int main(')])+'''
int main(int argc,char **argv) {
 assert(argc==2);rhi_mode=1;g_esp=0x10000;g_ecx=RHI;g_d3d_device=NULL;
 MEM32(g_esp+4)=0;MEM32(g_esp+8)=1;MEM32(g_esp+12)=0;
 if(atoi(argv[1]))rhi_viewport_end();else rhi_viewport_begin();return 1;
}
'''
query=assembled('test_rhi_query.py','fixture')
query=query.replace('static d3d_device *rhi_device(uint32_t rhi) { assert(rhi == 0x300); return &device; }',
                    'static d3d_device *rhi_device(uint32_t rhi) { (void)rhi; return NULL; }')
query=fatal70(query[:query.index('int main(')])+'''
int main(void) {
 assert(mmap((void *)VOID_GUEST_BASE,0x2000000,PROT_READ|PROT_WRITE,
 MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED,-1,0)==(void *)VOID_GUEST_BASE);
 rhi_mode=1;args(0x200,0,0);rhi_create_query();return 1;
}
'''

shader = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
typedef void (*void_fn)(void);
typedef struct { int unused; } d3d_device;
typedef struct { int unused; } d3d_decl;
typedef struct { uint32_t guest; } RhiShaderResource;
static uint8_t memory[0x10000];
static uint32_t g_esp=0x1000,g_ecx=0x300;
static int rhi_shader_token=1;
#define MEM32(a) (*(uint32_t *)(memory+(uint32_t)(a)))
#define ARG(i) MEM32(g_esp+4+4*(i))
int rhi_boot_native_enabled(void) { return 1; }
static _Noreturn void void_fatal(const char *fmt,...) {
 va_list ap;va_start(ap,fmt);vfprintf(stderr,fmt,ap);va_end(ap);exit(70);
}
static int rhi_shader_current_mode(void) { return 1; }
static d3d_device *rhi_shader_device(uint32_t rhi) { (void)rhi;return NULL; }
static int rhi_shader_decode_decl(uint32_t in,d3d_decl *decl,uint32_t *strides) {(void)in;(void)decl;(void)strides;abort();}
static void rhi_shader_note_decl_reject(void) {abort();}
static void rhi_shader_return(uint32_t sp,uint32_t n,uint32_t v) {(void)sp;(void)n;(void)v;abort();}
static void rhi_shader_compare(int match) {(void)match;abort();}
static int rhi_shader_decl_equal(const d3d_decl *d,const uint32_t *s,void *p) {(void)d;(void)s;(void)p;abort();}
static void *void_com_host(uint32_t g) {(void)g;abort();}
static RhiShaderResource *rhi_shader_decl_create(d3d_device *d,const d3d_decl *decl,const uint32_t *s) {(void)d;(void)decl;(void)s;abort();}
static RhiShaderResource *rhi_shader_create(d3d_device *d,int pixel,uint32_t code) {(void)d;(void)pixel;(void)code;abort();}
static int rhi_shader_payload_equal(uint32_t code,int pixel,void *payload) {(void)code;(void)pixel;(void)payload;abort();}
static void sub_01592600(void) {abort();}
static void original_stage(void) {abort();}
"""
shader_text=(HOST/'rhi_shader.inc').read_text()
shader += function(shader_text,'static void rhi_shader_decl_entry(')
shader += function(shader_text,'static void rhi_shader_stage_entry(')
shader += r"""
int main(int argc,char **argv) {
 assert(argc==2);MEM32(g_esp+4)=0x500;MEM32(g_esp+8)=0x600;MEM32(0x600)=0x700;
 int which=atoi(argv[1]);
 if(which==0)rhi_shader_decl_entry();else rhi_shader_stage_entry(which==2,original_stage);
 return 1;
}
"""

cases=[('buffer',buffer,[('0','Create%sBuffer'),('1','Create%sBuffer')],[]),
       ('viewport',viewport,[('0','BeginDrawingViewport'),('1','EndDrawingViewport')],['-lm']),
       ('query',query,[('0','CreateOcclusionQuery')],[str(HOST/'rhi_context.c'),'-lGLESv2']),
       ('shader',shader,[('0','CreateVertexDeclaration'),('1','CreateVertexShader'),('2','CreatePixelShader')],[])]
with tempfile.TemporaryDirectory(prefix='ut3-slx5-fallback-') as tmp:
    for name,source,calls,libs in cases:
        src,exe=Path(tmp)/(name+'.c'),Path(tmp)/name;src.write_text(source)
        subprocess.run(['cc','-std=gnu11','-O1','-Wall','-Wextra','-Werror','-Wno-unused-function',
            '-Wno-unused-variable','-Wno-unused-but-set-variable','-Wno-unused-label','-Wno-missing-field-initializers',
            '-ffunction-sections','-Wl,--gc-sections','-pthread','-I'+str(HOST),str(src),*libs,'-o',str(exe)],check=True)
        for arg,message in calls:
            p=subprocess.run([str(exe),arg],capture_output=True,text=True,timeout=30)
            assert p.returncode==70 and message in p.stderr,(name,p.returncode,p.stdout,p.stderr)
            print(name,arg,'fatal before legacy: PASS',flush=True)
print('SLX5 buffer/query/viewport fail-closed: 8/8 PASS')
