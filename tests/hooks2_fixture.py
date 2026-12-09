"""Compose the existing production shader, buffer and mocked GLES fixtures."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile
from rh11_fixture import function

ROOT = Path(__file__).resolve().parents[1]


def extend_fixture(fixture, host):
    # Reuse the GLES extractor, including its ABI-accurate GL call recorder.
    with tempfile.TemporaryDirectory(prefix='hooks2-gles-') as name:
        source = Path(name) / 'gles.c'
        subprocess.run([sys.executable, '-X', 'utf8', '-B', str(ROOT / 'tests/test_rhi_gles_draw.py')],
            env=dict(os.environ, RHI_GLES_SOURCE=str(source)), check=True)
        gles = source.read_text()
    internal = (host / 'd3d9_internal.h').read_text()
    buffers = (ROOT / 'tests/test_rhi_buffer.c').read_text()
    state = internal[internal.index('typedef struct d3d_state {'):internal.index('typedef struct d3d_stateblock {')]
    formats = gles[gles.index('typedef struct { unsigned bits'):gles.index('typedef struct d3d_shader {')]
    buffer_types = buffers[buffers.index('typedef struct d3d_buffer {'):buffers.index('#define D3D_OK')]
    fixture = fixture.replace('typedef struct d3d_state { void *decl, *vs, *ps; uint32_t fvf, stream_freq[16]; } d3d_state;',
        formats + '\n#include "rhi_constants.inc"\n' + state + buffer_types)
    fixture = fixture.replace('struct d3d_device { void_com_object com; d3d_state st; d3d_stateblock *recording; };', '''
struct d3d_device { void_com_object com; d3d_state st; d3d_stateblock *recording;
    RhiConstants *constants; d3d_surface *rt[4], *ds, *backbuffer; uint32_t frame; int fbo_dirty; };
''')
    fixture = fixture.replace('int rec_decl, rec_vs, rec_ps;', 'int rec_decl, rec_vs, rec_ps, rec_indices; unsigned char rec_stream[16];')
    fixture = fixture.replace('int main(int argc, char **argv)', 'int shader_base_main(int argc, char **argv)')
    code = gles[gles.index('static uint64_t route_counts'):gles.index('static d3d_buffer buffers[3];')]
    code = code.replace(function(code, 'static void void_log(').strip(), '')
    code = re.sub(r'\bmismatches\b', 'hooks2_draw_mismatches', code)
    code = re.sub(r'\bcompares\b', 'hooks2_draw_compares', code)
    code = re.sub(r'\brhi_draw_count\b', 'hooks2_draw_count', code)
    # The actual native buffer storage/flush code replaces the isolated recorder
    # stubs, so the draw consumes its real GPU object and guest shadow.
    for signature in ('static void d3d_buffer_flush(', 'static void d3d_buffer_flush_range('):
        code = code.replace(function(code, signature).strip(), '')
    prefix = '''
#include <stdatomic.h>
#include <GLES2/gl2ext.h>
#include "rhi_commands.h"
#define RDEV (&device)
#define FB_UNKNOWN UINT_MAX
#define D3DRTYPE_INDEXBUFFER 7u
#define D3DRTYPE_VERTEXBUFFER 6u
#define RHI_TRACE_EVENT(...) ((void)0)
static uint64_t d3d_rt_position(void) { return 0; }
static int d3d_rt_reached(uint64_t at) { (void)at; return 1; }
static void d3d_rt_wait_for(uint64_t at) { (void)at; drain(); }
static void d3d_gl_forget_buffer(GLuint id) { (void)id; }
static void d3d_vk_buffer_create(d3d_buffer *b) { (void)b; abort(); }
static void d3d_vk_buffer_free(d3d_buffer *b) { (void)b; abort(); }
static void d3d_vk_buffer_upload(d3d_buffer *b, uint32_t o, uint32_t n, const void *p)
{ (void)b; (void)o; (void)n; (void)p; abort(); }
static int d3d_vk_stream_buffer(const d3d_buffer *b) { (void)b; return 0; }
void *rhi_token_lookup(uint32_t guest) { (void)guest; return NULL; }
int rhi_token_owns(const void_com_object *object) { (void)object; return 0; }
uint32_t rhi_token_publish(void_com_object *object, void_com_class *cls)
{ (void)object; (void)cls; abort(); return 0; }
uint32_t rhi_token_release(void_com_object *object) { (void)object; abort(); return 0; }
'''
    prefix += '\n'.join(line for line in internal.splitlines() if line.startswith((
        '#define D3DLOCK_', '#define D3DUSAGE_', '#define D3DRTYPE_', '#define D3DERR_NOTFOUND')))
    marker = 'static int raster_state_valid;'
    assert marker in code
    code = code.replace(marker, prefix + '\n#define UT3_GLES_ONLY_FIXTURE\n#define buffer_destroy hooks2_buffer_destroy\n#include "rhi_buffer.inc"\n#undef buffer_destroy\n' + marker, 1)
    device = (host / 'd3d9_device.c').read_text()
    consumers = '\n'.join(function(device, signature) for signature in (
        'void d3d_state_release(', 'static inline uint32_t api_set_stream_source(',
        'static inline uint32_t api_set_indices(', 'static inline void unbind_up_stream(',
        'COM_METHOD(dev, GetStreamSource,', 'COM_METHOD(dev, GetIndices,',
        'static uint32_t vertex_count_for(', 'COM_METHOD(dev, DrawPrimitive,', 'COM_METHOD(dev, DrawIndexedPrimitive,'))
    traps = '''
#define rhi_mode mode
#undef rhi_state_event
#define rhi_state_event rhi_state_count
static uint32_t bound_stream[16], bound_indices;
typedef struct { uint32_t primitive, base, min_index, start, count, indexed, hits; } rhi_draw_seen;
static rhi_draw_seen rhi_seen_draw;
void rhi_draw_compare_vertices(uint32_t n) { (void)n; abort(); }
int d3d_gl_draw(d3d_device *d, uint32_t p, uint32_t start, uint32_t vertices,
    uint32_t count, int indexed, uint32_t base, uint32_t index, uint32_t min,
    const void *up, uint32_t stride, const void *indices, int i32)
{ return gl_draw(d,p,start,vertices,count,indexed,base,index,min,up,stride,0,indices,i32); }
/* A taken native branch aborts: counters alone could miss identity probes. */
#define rhi_buffer_ref_set(...) (abort(), (void)0)
#define rhi_buffer_resolve(...) (abort(), (void *)0)
#define rhi_buffer_object_addref(...) abort()
#define rhi_buffer_bindings_unlocked(...) (abort(), 0)
'''
    traps += consumers + '''
#undef rhi_buffer_ref_set
#undef rhi_buffer_resolve
#undef rhi_buffer_object_addref
#undef rhi_buffer_bindings_unlocked
static void hooks2_mode0(RhiBuffer *vb, RhiBuffer *ib)
{
    mode=0;
    api_set_stream_source(&device,0,vb->guest,0,16);api_set_indices(&device,ib->guest);
    prepare(0x200,0,0x2500,0x2504,0x2508);dev_GetStreamSource();
    assert(MEM32(0x2500)==vb->guest);void_com_release(vb->backend);
    prepare(0x200,0x2500,0,0,0);dev_GetIndices();
    assert(MEM32(0x2500)==ib->guest);void_com_release(ib->backend);
    prepare(0x200,4,0,1,0);dev_DrawPrimitive();assert(g_eax==D3D_OK);
    prepare(0x200,4,0,0,3);MEM32(g_esp+24)=0;MEM32(g_esp+28)=1;
    dev_DrawIndexedPrimitive();assert(g_eax==D3D_OK);
    d3d_stateblock block={0};device.recording=&block;
    api_set_stream_source(&device,0,vb->guest,0,16);api_set_indices(&device,ib->guest);
    device.recording=NULL;d3d_state_release(&block.state);
    unbind_up_stream(&device);api_set_indices(&device,0);
    puts("PASS HOOKS2 mode-0 setters/getters/recording/state-release/UP: all native call traps untouched");
    mode=1;rhi_buffer_ref_set(&device.st.streams[0],vb->backend);rhi_buffer_ref_set(&device.st.indices,ib->backend);
}
'''
    return fixture + '\n' + code + '\n' + traps + '\n' + (ROOT / 'tests/test_rhi_hooks2.inc').read_text()


def check_mode0_init():
    """Compile the actual live initializer; ensure mode zero installs no new hooks."""
    host = ROOT / 'android/host'
    device = (host / 'd3d9_device.c').read_text()
    init = function(device, 'void void_rhi_native_init(void)\n{')
    entries = re.findall(r'void_dispatch_add\(0x([0-9A-Fa-f]+)u, (\w+)\);', init)
    buffer_vas = {int(va,16) for va, name in entries if 'buffer' in name}
    assert len(buffer_vas)==12
    stubs = '\n'.join(f'static void {name}(void) {{ abort(); }}' for _, name in entries)
    source = '''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
static int rhi_mode,rhi_flip,activated;
static unsigned registrations;
static const char *void_data_dir(void) { return "."; }
static int void_native_mode(int value) { return value; }
#define void_log(...) ((void)0)
static void rhi_shader_activate(void) { ++activated; }
static void configure_texture_device(int mode) { (void)mode; }
static void void_dispatch_add(uint32_t va, void (*fn)(void)) {
    (void)fn;
'''
    source += 'assert(' + ' && '.join(f'va!=0x{va:08X}u' for va in sorted(buffer_vas)) + ');++registrations;}\n'
    source += stubs + '\n' + init + '''
int main(void) {
    FILE *f=fopen("rhi-native","wb");assert(f);fputc('0',f);fclose(f);
    void_rhi_native_init();assert(!rhi_mode && !activated && registrations==12);
    puts("PASS HOOKS2 actual mode-0 initializer: no RH10 registrations or RH11 activation");
    return 0;
}
'''
    with tempfile.TemporaryDirectory(prefix='hooks2-init-') as name:
        folder = Path(name)
        (folder / 'test.c').write_text(source)
        subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror',str(folder/'test.c'),'-o',str(folder/'test')],check=True)
        subprocess.run([str(folder/'test')],cwd=folder,check=True)
