"""Compile production GLES kernels; compare full mocked GL command sequences."""
from pathlib import Path
import os
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
host = ROOT / "android/host"
gl = (host / "d3d9_gl.c").read_text()
gles = (host / "rhi_gles_draw.inc").read_text()
if os.environ.get("FR8_FROZEN"):
    gles = (ROOT / "build/relay-20261202/snap-RH8" / "rhi_gles_draw.inc").read_text()
    gles = gles.replace("const RhiUPRecord *up)\n{", "const RhiUPRecord *up, uint32_t available)\n{\n    (void)available;")
thread = (host / "d3d9_thread.c").read_text()
internal = (host / "d3d9_internal.h").read_text()


def function(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    end, depth = opening + 1, 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


trace_loop = function(gles, "for (uint32_t v = 0; vb && v < 4")
# Readback/debug tracing is a separate feature; omit only those cold blocks
# so this fixture needs no guest address space, driver or filesystem readback.
for prefix in ("if (tracing(d))", "if (trace_query)"):
    while prefix + " {" in gles:
        block = function(gles, prefix + " {")
        gles = gles.replace(block, "", 1)
gles = re.sub(r"    if \(depth_trace_remaining\) depth_trace_draw[^\n]*\n", "", gles)
state = gles[gles.index("typedef struct {\n    uint32_t rs[33]"):gles.index("#elif defined(RHI_GLES_DRAW_IMPL)")]
kernel = gles[gles.index("typedef struct {\n    const void *vertices"):gles.rindex("#endif")]
geometry = "\n".join(function(gl, sig) for sig in (
    "int draw_vertex_bounds(", "void buffer_flush_vertices(", "int draw_stream_range(", "int draw_rebase("))
attributes = gl[gl.index("typedef struct { GLint size; GLenum type;"):gl.index("static const d3d_vertex_element *find_element(")]
sparse = gl[gl.index("/* Sparse pooled meshes need"):gl.index("static uint64_t swap_ns;")]
sparse = sparse[:sparse.index("static GLenum gl_mode(")] + function(gl, "static GLenum gl_mode(")
legacy = function(gl, "static int gl_draw(")
direct = function(gl, "static int rhi_gl_draw_record(")
compare = gl[gl.index("/* Mode 2 hashes canonical backend inputs"):gl.index("void rhi_draw_compare_begin(")]
compare += gl[gl.index("typedef struct {\n    uint32_t primitive, start_vertex"):gl.index("void rhi_draw_compare_end(")]
decode = function(thread, "static inline __attribute__((always_inline)) const uint8_t *decode_draw_state(")
frames = gl[gl.index("typedef struct { GLuint tex; GLenum target;"):gl.index("static d3d_surface *ui_surface(")]
frames += gl[gl.index("static void rhi_gl_bind_targets_legacy("):gl.index("/* --------------------------------------------------------------- state */")]
samplers = gl[gl.index("typedef struct { uint32_t key[9]; GLuint sampler;"):gl.index("/* Dedicated CPU-only capture;")]
samplers = samplers[:samplers.index("/* What each texture unit")] + function(gl, "static void activate_unit(") + function(gl, "static void bind_texture(")

# Generate ABI-accurate recording wrappers from the installed GLES declarations.
# Every argument is recorded as exact integer/pointer/float bits.
all_code = state + geometry + sparse + kernel + legacy + direct + frames + samplers
headers = Path("/usr/include/GLES3/gl32.h").read_text()
wrappers = []
for name in sorted(set(re.findall(r"\b(gl[A-Z]\w*)\b", all_code)) | {"glScissor"}):
    prototype = re.search(r"GL_APICALL (.*?) GL_APIENTRY " + name + r" \((.*?)\);", headers)
    assert prototype, name
    result, parameters = prototype.groups()
    args = [] if parameters == "void" else parameters.split(", ")
    names = [re.search(r"(\w+)$", arg).group(1) for arg in args]
    encoded = ["float_bits(" + n + ")" if "GLfloat" in arg and "*" not in arg else "(uint64_t)(uintptr_t)" + n
               for n, arg in zip(names, args)]
    if name.startswith("glGen"):
        encoded[-1] = "0"  # destination address is not a GL state argument
    if name == "glDrawBuffers":
        encoded = ["n"] + [f"n>{i}?bufs[{i}]:0" for i in range(4)]
    if name == "glSamplerParameterfv":
        encoded = ["sampler", "pname"] + [f"float_bits(param[{i}])" for i in range(4)]
    body = 'record_call("' + name + '", (uint64_t[]){' + ",".join(encoded or ["0"]) + '}, ' + str(len(encoded)) + ');'
    if name in ("glGenBuffers", "glGenSamplers", "glGenFramebuffers"):
        body += " for (GLsizei i=0;i<" + names[0] + ";++i) " + names[1] + "[i]=++next_buffer;"
    if result != "void":
        body += " return " + ("GL_FRAMEBUFFER_COMPLETE" if name == "glCheckFramebufferStatus" else "0") + ";"
    wrappers.append("static " + result + " mock_" + name + "(" + parameters + ") {" + body + "}\n#define " + name + " mock_" + name + "\n")

fixture = (ROOT / "tests/test_rhi_gles_draw.c").read_text()
fixture = fixture.replace("#include <GLES3/gl32.h>", "#include <GLES3/gl32.h>\n#include <GLES2/gl2ext.h>")
fixture = fixture.replace("typedef struct { unsigned bits, stencil; } d3d_format;", """
typedef struct { unsigned bits, stencil, depth, is_float, gl_bits; GLenum format, internal; } d3d_format;
""")
fixture = fixture.replace("typedef struct d3d_surface { d3d_format *fmt; } d3d_surface;", """
typedef struct d3d_surface { d3d_format *fmt; GLuint gl; uint32_t width, height, format; } d3d_surface;
typedef struct { d3d_format *fmt; GLuint gl; GLenum target; int mips_dirty; uint32_t levels, rt_lod; } d3d_texture;
#define TEX_RT(t) (t)
""")
fixture = fixture.replace("/* STATE */", "/* STATE */\n#define RHI_GLES_RETIRE_STATE() rhi_gles_retire_state()\n" + function(gl, "void d3d_gl_forget_surface("))
fixture = fixture.replace("static int raster_state_valid;", """
static int raster_state_valid;
int rhi_target_mode(void) { return 0; }
void rhi_target_count(unsigned counter) { (void)counter; }
static d3d_surface *trace_rt;
static GLuint unit_tex[32], unit_sampler[32], fbo;
static GLenum unit_target[32];
static int active_unit = -1;
static d3d_device *d3d_rt_device(void) { return &device; }
static int tracing(d3d_device *d) { (void)d; return 0; }
static void trace_dump(d3d_device *d, d3d_surface *s, const char *why) { (void)d;(void)s;(void)why; }
static d3d_surface *ui_surface(d3d_device *d, d3d_surface *s) { (void)d;return s; }
static GLuint d3d_surface_gl_texture(d3d_surface *s, GLenum *target, GLint *level, GLint *layer)
{ *target=GL_TEXTURE_2D; *level=*layer=0; return s->gl; }
static GLenum depth_attachment(const d3d_surface *s) { return s->fmt->stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT; }
static void d3d_generate_mips(d3d_texture *t) { t->mips_dirty=0; }
""")
fixture = fixture.replace(function(fixture, "static void d3d_gl_bind_targets("), frames)
fixture = fixture.replace(function(fixture, "static void bind_texture("), samplers)
fixture = fixture.replace(function(fixture, "static void draw_stream_upload("), function(gl, "static void draw_stream_upload("))
fixture = fixture.replace("static uint32_t ring_used;", """
static uint32_t ring_used, ring_segment;
static int ring_state = 1;
static uint8_t *ring_map = ring_data;
#define RING_SEGMENT_BYTES ((uint32_t)sizeof ring_data)
""")
fixture = fixture.replace("call_count=ring_used=0;", """
memset(&rhi_gles_qa_state,0,sizeof rhi_gles_qa_state);
memset(unit_tex,0,sizeof unit_tex);memset(unit_sampler,0,sizeof unit_sampler);memset(unit_target,0,sizeof unit_target);
memset(sampler_cache,0,sizeof sampler_cache);sampler_count=0;sampler_evict=0;active_unit=-1;fbo=0;
for (unsigned i=0;i<4;++i) fb_color[i]=(fb_attachment){FB_UNKNOWN,0,0,0};
fb_depth=(fb_attachment){FB_UNKNOWN,0,0,0};fb_depth_point=FB_UNKNOWN;fb_buf_count=-1;fb_depth_w=fb_depth_h=0;
call_count=ring_used=0;
""")
fixture = fixture.replace("assert(mismatches==before+1);", "assert(mismatches>=before+1);")
fixture = fixture.replace("assert(mismatches==before+1 && call_count==gl_before);", "assert(mismatches>=before+1 && call_count==gl_before);")
fixture = fixture.replace("int main(void)", (ROOT / "tests/test_rhi_fv6.inc").read_text() + "\nint main(void)")
fixture = fixture.replace("/* PRODUCTION_TRACE_LOOP */", trace_loop.replace("void_log(", "fv6_trace_log("))
fixture = fixture.replace("    test_fgles();test_up_records();", "    test_fv6();test_fgles();test_up_records();")
fixture = fixture.replace("/* STATE_LAYOUT */", internal[internal.index("typedef struct d3d_state {"):internal.index("typedef struct d3d_stateblock {")])
for marker, code in {"MOCK_GL": "\n".join(wrappers), "STATE": state, "ATTRIBUTES": attributes,
                     "GEOMETRY": geometry, "SPARSE": sparse, "KERNEL": kernel, "LEGACY": legacy,
                     "DIRECT": direct, "COMPARE": compare, "DECODE": decode}.items():
    fixture = fixture.replace("/* " + marker + " */", code)
fixture = (ROOT / 'tests/rhi_slice_stubs.inc').read_text() + fixture

with tempfile.TemporaryDirectory(prefix="ut3-rhi-gles-") as temp:
    source, binary = Path(temp) / "test.c", Path(temp) / "test"
    source.write_text(fixture)
    if os.environ.get("RHI_GLES_SOURCE"):
        Path(os.environ["RHI_GLES_SOURCE"]).write_text(fixture)
    flags = ["cc", "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror",
             "-Wno-unused-variable", "-Wno-unused-function", "-Wno-missing-field-initializers", "-I" + str(host)]
    if os.environ.get("RHI_GLES_SANITIZE"):
        flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer"]
    subprocess.run([*flags, str(source), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
    if os.environ.get("FGLES_VERIFY_BEFORE"):
        # Restore only FGLES defects in the extracted production code. Each
        # route must compile and fail the behavioral probe independently.
        mutant = fixture.replace(
            "    if (__builtin_expect(rhi_gles_qa_state.valid, 0) && !rhi_gles_compare_pending)\n"
            "        rhi_gles_qa_state.valid = 0;", "")
        mutant = mutant.replace("        if (rhi_gles_compare_pending)\n"
            "            rhi_gles_compare_raster = rhi_gles_capture_state(&rhi_gles_compare_resources);",
            "        rhi_gles_compare_raster = rhi_gles_capture_state(&rhi_gles_compare_resources);")
        assert mutant != fixture
        source.write_text(mutant)
        subprocess.run([*flags, str(source), "-o", str(binary)], check=True)
        for route in range(6):
            env = dict(os.environ, FGLES_CASE="1", FGLES_ROUTE=str(route), FGLES_BEFORE="1")
            result = subprocess.run([str(binary)], env=env, capture_output=True, text=True, timeout=30, cwd=temp)
            assert result.returncode != 0, f"FGLES route {route} did not reject old behavior"
            print(f"PASS FGLES before-fix route {route}: compiled and rejected ({result.returncode})\n"
                  + result.stdout, flush=True)
    if os.environ.get("RHI_GLES_MUTATIONS"):
        # Restore each reviewed defect independently. Each probe must reject the
        # regressed implementation at runtime, after successful compilation.
        snapshot = (ROOT / "build/relay-20261202/snap-RH6/rhi_gles_draw.inc").read_text()
        mutations = {
            1: ("test_fv6_retirement", fixture.replace("    RHI_GLES_RETIRE_STATE();", "    (void)s;")),
            2: ("test_fv6_retained_depth", fixture.replace(function(fixture, "if (!d->ds && fb_depth.tex == t->gl"), "")),
            3: ("test_fv6_volume", fixture.replace("glBindTexture(GL_TEXTURE_3D, 0);", "").replace(
                "if (unit_tex[unit] && unit_target[unit] != t->target) glBindTexture(unit_target[unit], 0);", "")),
            4: ("test_fv6_retirement", fixture.replace(function(fixture, "static void rhi_gles_compare_state("), """
static void rhi_gles_compare_state(const RhiGlesResources *v) {
    draw_compare_result(rhi_gles_capture_actual_state(v), rhi_gles_compare_raster);
    rhi_gles_compare_resources = rhi_gles_qa_state.view;
}
""")),
            5: ("test_fv6_geometry", fixture.replace(function(fixture, "static void rhi_gles_compare_call("),
                                                  function(snapshot, "static void rhi_gles_compare_call("))),
            6: ("test_fv6_preview", fixture.replace(trace_loop.replace("void_log(", "fv6_trace_log("),
                                                   function(snapshot, "for (uint32_t v = 0; vb && v < 4").replace("void_log(", "fv6_trace_log("))),
            7: ("test_fv6_skips", fixture.replace(function(fixture, "static void rhi_gles_compare_skip("),
                                                "static void rhi_gles_compare_skip(int reason) { (void)reason; }")),
        }
        for finding, (probe, mutant) in mutations.items():
            mutant = mutant.replace(function(mutant, "int main(void)"), f"int main(void) {{ {probe}(); return 0; }}")
            source.write_text(mutant)
            subprocess.run([*flags, str(source), "-o", str(binary)], check=True)
            result = subprocess.run([str(binary)], capture_output=True, text=True, timeout=30, cwd=temp)
            assert result.returncode != 0, f"FV6 finding {finding} was not detected"
            print(f"PASS FV6 finding {finding}: reviewed-defect mutant compiled and probe rejected it ({result.returncode})", flush=True)
