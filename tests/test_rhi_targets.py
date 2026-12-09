"""Run production RH14 hooks/clear kernels with deterministic host drivers."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
HOST = Path(os.environ.get('FR14_HOST', ROOT / 'android/host'))


def function(source, signature):
    start = source.index(signature)
    opening = source.index('{', start)
    end, depth = opening + 1, 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end] + '\n'


def compile_run(source, name, args=()):
    with tempfile.TemporaryDirectory(prefix='ut3-rh14-') as tmp:
        src, binary = Path(tmp) / (name + '.c'), Path(tmp) / name
        src.write_text(source)
        subprocess.run(['cc', '-std=gnu11', '-O2', '-Wall', '-Wextra', '-Werror',
            '-Wno-unused-function', '-Wno-unused-variable', '-Wno-missing-field-initializers',
            '-ffunction-sections', '-Wl,--gc-sections', '-I' + str(HOST),
            '-I' + str(_SL5 / 'reference/dxvk/include/vulkan/include'), str(src), '-lm', '-o', str(binary)], check=True)
        for arg in args or [()]:
            result = subprocess.run([str(binary), *map(str, arg)], capture_output=True, text=True, timeout=30)
            before = bool(os.environ.get('FR14_EXPECT_FAILURE'))
            if before:
                expected = {
                    1: 'MEM32(base+0x10)==(cube?src:0)',
                    2: 's->multisample==2',
                    3: 'MEM32(base+0x14)==(dedicated_?owned:cube?0:src)',
                    4: 'original_creates==originals+1',
                    5: '!mode_reads && !memcmp(before,counts,sizeof before)',
                    6: '!submitted.native',
                }[arg[0]]
                assert result.returncode != 0 and 'Assertion' in result.stderr and expected in result.stderr, result.stdout + result.stderr
                print(f'FR14 finding {arg[0]} frozen assertion: EXPECTED FAIL ({expected})', flush=True)
            else:
                if result.returncode: print(result.stdout + result.stderr, flush=True)
                result.check_returncode()
                print(result.stdout.strip(), flush=True)


native = (HOST / 'rhi_native.inc').read_text()
gl = (HOST / 'd3d9_gl.c').read_text()
device = (HOST / 'd3d9_device.c').read_text()
fixture = (ROOT / 'tests/test_rhi_targets.c').read_text()
fixture = '#define D3DERR_INVALIDCALL 0x8876086cu\n' + (ROOT / 'tests/rhi_slice_stubs.inc').read_text() + fixture

fixture = fixture.replace('/* VIEWPORT */', function(device, 'static void set_default_viewport('))
fixture = fixture.replace('/* LIFTED_MODEL */', (ROOT / 'tests/rhi_targets_lifted_model.inc').read_text())
fixture = fixture.replace('/* PRODUCER */', '#define rhi_target_mode rhi_target_mode_impl\n#include "rhi_targets.inc"\n#undef rhi_target_mode\nint rhi_target_mode(void) { ++mode_reads; return rhi_target_mode_impl(); }\n' + function(native, 'static void rhi_set_render_target('))
fixture = fixture.replace('/* LEGACY_GL */', function(gl, 'void d3d_gl_clear_rects('))
fixture = fixture.replace('/* NATIVE_GL */', '#define RHI_TARGET_GLES\n#include "rhi_targets.inc"\n#undef RHI_TARGET_GLES\n')
queue = gl[gl.index('static void run_clear('):gl.index('/* -------------------------------------------------------- blits and reads */')]
# Route setup refers to bind helpers; the actual binder is covered by FV5.
fixture = fixture.replace('/* QUEUE */', '''
static void rhi_gl_bind_targets_native(d3d_device *d) { (void)d; }
static void rhi_gl_bind_targets_legacy(d3d_device *d) { (void)d; }
static void rhi_gl_bind_targets_traced(d3d_device *d) { (void)d; }
static void (*rhi_bind_targets)(d3d_device *), (*rhi_bind_targets_untraced)(d3d_device *);
''' + queue)
if 'void rhi_target_configure(' not in queue:
    fixture = fixture.replace('/* QUEUE */', '')
    fixture = fixture.replace('static void prepare(', 'void rhi_target_configure(int mode) { (void)mode; }\nstatic void prepare(')
if os.environ.get('FR14_REGRESSIONS'):
    fixture = fixture[:fixture.index('int main(')] + (ROOT / 'tests/test_rhi_fr14.inc').read_text()
    compile_run(fixture, 'fr14', [(i,) for i in (1,2,3,4,5,6)])
    raise SystemExit(0)
compile_run(fixture, 'targets')

# Real pass cache, both clear consumers and the production retain predicate.
context = (HOST / 'rhi_vk_context.inc').read_text()
draw = (HOST / 'rhi_vk_draw.inc').read_text()
ops = (HOST / 'rhi_vk_operations.inc').read_text()
fixture = (ROOT / 'tests/test_rhi_vk_present.c').read_text()
fixture = fixture[:fixture.index('int main(')]
fixture = fixture.replace('/* PRODUCTION_STATE */', context[context.index('enum { VK_FRAME_COUNT'):context.index('static VkDeviceSize vk_align')])
fixture = fixture.replace('/* PRODUCTION_SUBMIT */', context[context.index('static void vk_submit('):context.index('static void *vk_stage(')])
fixture = fixture.replace('/* PRODUCTION_DROP */', context[context.index('static void vk_drop_swapchain('):context.index('static void vk_context_destroy(')])
fixture = fixture.replace('/* PRODUCTION_OPERATIONS */', '')
fixture = fixture.replace('typedef struct { uint32_t width, height, format; vk_image *image; } d3d_surface;',
    'typedef struct d3d_surface { uint32_t width, height, format; vk_image *image; } d3d_surface;')
fixture = fixture.replace('return (vk_attachment){.image = s->image};', 'return (vk_attachment){.image = s ? s->image : NULL};')
fixture += r'''
#include "rhi_commands.h"
typedef struct d3d_texture { void *vk; } d3d_texture;
#define TEX_RT(t) (t)
typedef struct { uint32_t viewport[4], scissor[4], rs[210]; d3d_texture *textures[20]; } d3d_state;
typedef struct d3d_device { d3d_state st; d3d_surface *rt[4], *ds, *backbuffer; } d3d_device;
typedef struct { struct { unsigned sampler_mask; } stage[2]; } vk_program;
static int retain;
static uint64_t target_counts[RHI_TARGET_COUNTERS];
void rhi_target_count(unsigned i) { ++target_counts[i]; }
static int vk_retain_depth(void) { return retain; }
static vk_targets vk_device_targets(d3d_device *d) {
    vk_targets t={.width=128,.height=128};
    for(unsigned i=0;i<4;++i)t.color[i]=vk_surface(d->rt[i]);
    if(t.color[0].image && t.color[0].image->srgb_format)t.color[0].srgb=!!d->st.rs[194];
    t.depth=vk_surface(d->ds);return t;
}
static VkRect2D vk_draw_clip(const d3d_state *s,const vk_targets *t) {
    int x=0,y=0,r=(int)t->width,b=(int)t->height;
    if(s->rs[174]) { x=s->scissor[0];y=s->scissor[1];r=x+s->scissor[2];b=y+s->scissor[3]; }
    if(x<0)x=0;
    if(y<0)y=0;
    if(r>(int)t->width)r=t->width;
    if(b>(int)t->height)b=t->height;
    return (VkRect2D){{x,y},{r>x?(unsigned)(r-x):0,b>y?(unsigned)(b-y):0}};
}
static unsigned clear_commands;
static VkClearAttachment clear_attachment[5];
static VkClearRect clear_rect;
VKAPI_ATTR void VKAPI_CALL vkCmdClearAttachments(VkCommandBuffer c,uint32_t n,const VkClearAttachment *a,uint32_t nr,const VkClearRect *r) {
    (void)c;assert(nr==1);++clear_commands;memcpy(clear_attachment,a,n*sizeof *a);clear_rect=*r;
}
'''
fixture += function(draw, 'static void vk_argb(')
fixture += function(draw, 'static void vk_retain_draw_depth(')
fixture += function(ops, 'static void vk_clear_area(')
fixture += function(ops, 'static int vk_clear_load_op(')
fixture += function(ops, 'static void vk_clear_rects(')
fixture += function(ops, 'void d3d_vk_clear(')
fixture += function(ops, 'int rhi_vk_clear_record(')
fixture += (ROOT / 'tests/test_rhi_targets_vk.inc').read_text()
compile_run(fixture, 'targets_vk', [(0,), (1,)])
print('RH14 native/legacy attachments, GLES clears and Vulkan clears: PASS')
