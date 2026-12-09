"""Exercise production FV5 framebuffer, attribute and Vulkan stream paths."""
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
host = Path(os.environ.get("FR14_HOST", ROOT / "android/host"))
gl = (host / "d3d9_gl.c").read_text()
vk = (host / "rhi_vk_draw.inc").read_text()
gles_draw = (host / "rhi_gles_draw.inc").read_text() if (host / "rhi_gles_draw.inc").exists() else gl


def function(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


source = (ROOT / "tests/test_rhi_fv5.c").read_text()
frames = gl[gl.index("typedef struct { GLuint tex; GLenum target;"):gl.index("static d3d_surface *ui_surface(")]
frames += gl[gl.index("static void rhi_gl_bind_targets_legacy("):gl.index("/* --------------------------------------------------------------- state */")] if 'static void rhi_gl_bind_targets_legacy(' in gl else function(gl, "void d3d_gl_bind_targets(")
attributes = gl[gl.index("typedef struct { GLint size; GLenum type;"):gl.index("static const d3d_vertex_element *find_element(")]
attributes += function(gl, "void buffer_flush_vertices(") + "\n" + function(gl, "int draw_stream_range(")
attributes += "\n" + function(gl, "int draw_rebase(")
bind = gles_draw[gles_draw.index("    uint32_t want = 0;"):gles_draw.index("    GLuint trace_query = 0;")]
if gles_draw != gl:
    # The fixture supplies the same borrowed binding arrays as the production view.
    bind = "RhiGlesResources view = {.streams = d->st.streams, .offsets = d->st.stream_offset, .strides = d->st.stream_stride, .frequencies = d->st.stream_freq};\nconst RhiGlesResources *v = &view;\n" + bind
vk_bind = vk[vk.index("    uint32_t stream_lo[16], stream_bytes[16];"):vk.index("    if (default_attributes) {", vk.index("int vk_draw_record_kernel("))]
if os.environ.get('FR14_BIND_COUNTERS'):
    source = source.replace('int rhi_target_mode(void) { return 0; }', 'static unsigned mode_reads, target_counter_calls;\nint rhi_target_mode(void) { ++mode_reads;return 0; }')
    source = source.replace('(void)counter;', '(void)counter;++target_counter_calls;')
    source = source.replace('d3d_gl_bind_targets(&device); assert(!device.fbo_dirty);',
        'd3d_gl_bind_targets(&device); assert(!device.fbo_dirty);\nmode_reads=target_counter_calls=0;\nfor(unsigned i=0;i<10000;++i)d3d_gl_bind_targets(&device);\nassert(!mode_reads && !target_counter_calls);')
source = source.replace("/* RETIRE */", "static d3d_surface *trace_rt;\n" + function(gl, "void d3d_gl_forget_surface("))
source = source.replace("/* FBO */", frames).replace("/* ATTRIBUTES */", attributes)
source = source.replace("/* BIND_GL */", bind)
source = source.replace("/* EXPAND_VK */", "static void *vk_geometry_stage(size_t n, VkBuffer *b, VkDeviceSize *o) { return vk_stage(n, 4, b, o); }\n" + function(vk, "int vk_expand_instances("))
source = source.replace("/* BIND_VK */", vk_bind.replace(", shadow", ", 0").replace("if (!shadow)", "").replace("++vk_invalid_stream_draws;", ""))
assert "d3d_gl_forget_surface(s);" in (host / "d3d9_resource.c").read_text()
assert "if (__builtin_expect(rhi_mode == 2, 0)) rhi_draw_compare_vertices(vertices);" in (host / "d3d9_device.c").read_text()
with tempfile.TemporaryDirectory(prefix="ut3-fv5-") as temp:
    path, binary = Path(temp) / "test.c", Path(temp) / "test"
    path.write_text(source)
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-variable", "-Wno-unused-function", "-Wno-missing-field-initializers",
                    "-I" + str(host), "-I" + str(_SL5 / "reference/dxvk/include/vulkan/include"),
                    str(path), "-lEGL", "-lGLESv2", "-o", str(binary)], check=True)
    env = dict(os.environ, EGL_PLATFORM="surfaceless", LIBGL_ALWAYS_SOFTWARE="1")
    subprocess.run([str(binary)], env=env, check=True, timeout=30)
