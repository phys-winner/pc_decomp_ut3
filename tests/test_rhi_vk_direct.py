"""Run the production typed Vulkan kernel against a deterministic command recorder."""
from pathlib import Path
import os
import subprocess
import tempfile
from fv7_runtime import run

ROOT = Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
host = ROOT / "android/host"
backend = Path(os.environ.get("FV7_BASELINE", host))
draw = (backend / "rhi_vk_draw.inc").read_text()
if os.environ.get("FR8_FROZEN"):
    draw = (ROOT / "build/relay-20261202/snap-RH8" / "rhi_vk_draw.inc").read_text()
    draw = draw.replace("const RhiUPRecord *up)\n{", "const RhiUPRecord *up, uint32_t available)\n{\n    (void)available;")
program = (backend / "rhi_vk_program.inc").read_text()
gl = (host / "d3d9_gl.c").read_text()
internal = (host / "d3d9_internal.h").read_text()
api = (host / "rhi_vk_api.inc").read_text()
thread = (host / "d3d9_thread.c").read_text()


def function(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end] + "\n"


source = (ROOT / "tests/test_rhi_vk_direct.c").read_text()
source = source.replace("/* STATE */", internal[internal.index("typedef struct d3d_state {"):internal.index("typedef struct d3d_stateblock {")])
source = source.replace("/* VIEW */", api[api.index("typedef struct {"):api.index("int d3d_vk_try(")])
program_types = program[:program.index("typedef struct {\n    shader_spv_module")]
if "void *failed_key;" not in program_types:
    program_types = program_types.replace("} vk_program;", "    void *failed_key;\n} vk_program;")
source = source.replace("/* PROGRAM */", program_types)
source = source.replace("/* KEY */", draw[draw.index("typedef struct {"):draw.index("typedef struct vk_pipeline {")])
source = source.replace("/* PIPELINE_TYPES */", draw[draw.index("typedef struct vk_pipeline {"):draw.index("typedef struct vk_descriptors {")])
source = source.replace("/* PIPELINE_CACHE */", "static VkPipeline vk_pipeline_for_cache(vk_program *, const vk_pipeline_key *);\n")
source = source.replace("/* ATTACHMENT_EQUAL */", function(
    (host / "rhi_vk_targets.inc").read_text(), "static int vk_attachment_same("))
dynamic_start = draw.index("    uint64_t serial;\n    VkViewport viewport;")
dynamic_end = draw.index("static uint64_t vk_draws")
dynamic_type = "typedef struct {\n" + draw[dynamic_start:dynamic_end]
if "} vk_dynamic_state;" not in dynamic_type:
    dynamic_type = dynamic_type.replace("} vk_dynamic;", "} vk_dynamic_state;\nstatic vk_dynamic_state vk_dynamic;")
source = source.replace("/* DYNAMIC_TYPE */", dynamic_type)
direct = (backend / "rhi_vk_direct.inc").read_text()
if "vk_targets targets;" not in direct:
    direct = direct.replace("} RhiVkPlan;", "    vk_targets targets;\n    vk_dynamic_state dynamic;\n} RhiVkPlan;")
source = source.replace("/* DIRECT */", function(draw, "static float vk_float(") + function(draw, "static void vk_argb(") + direct)
source = source.replace("/* BOUNDS */", "\n".join(function(gl, name) for name in (
    "int draw_vertex_bounds(", "int draw_stream_range(", "int draw_rebase(")))
code = function(draw, "static vk_targets vk_resource_targets(")
code += function(draw, "static void vk_retain_draw_depth(")
code += draw[draw.index("static const VkFormat vk_vertices["):draw.index("static VkPipeline vk_pipeline_for(")]
code += function(draw, "static VkPipeline vk_pipeline_for(").replace("vk_pipeline_for(", "vk_pipeline_for_cache(").replace("memcmp(", "vk_key_memcmp(")
code += function(program, "static const d3d_vertex_element *vk_find_element(")
code += function(program, "static vk_program *vk_program_for_resources(")
code += draw[draw.index("static int vk_target_alias("):draw.index("static void vk_set_dynamic(")]
code += function(draw, "static void vk_set_dynamic(")
code += function(draw, "int vk_stream_geometry(")
code += function(draw, "int vk_expand_instances(")
kernel_start = draw.rfind("\n", 0, draw.index("int vk_draw_record_kernel(")) + 1
code += draw[kernel_start:]
source = source.replace("/* KERNEL */", code)
hooks = (ROOT / "tests/test_rhi_hooks.inc").read_text()
hooks = hooks.replace("/* DECODE */", function(thread,
    "static inline __attribute__((always_inline)) const uint8_t *decode_draw_state("))
hooks = hooks.replace("/* GL_DRAW */", function(gl, "static int gl_draw("))
hooks = hooks.replace("/* COMPARE_CANDIDATE */", gl[gl.index("/* Mode 2 hashes canonical backend inputs"):
    gl.index("void rhi_draw_compare_begin(")])
hooks = hooks.replace("/* COMPARE_DRAW */", gl[gl.index("typedef struct {\n    uint32_t primitive, start_vertex"):
    gl.index("void rhi_draw_compare_end(")])
source = source.replace("/* HOOKS */", hooks)
assert "d3d_vk_draw(" not in function(draw, "int rhi_vk_draw_record(")
assert "rhi_draw_backend_args(" not in draw
assert "gl_draw(" not in draw
assert "vk-direct=%llu vk-adapter=%llu" in (host / "rhi_vulkan.c").read_text()

source = (ROOT / 'tests/rhi_slice_stubs.inc').read_text() + source

with tempfile.TemporaryDirectory(prefix="ut3-vk-direct-") as temp:
    path, binary = Path(temp) / "test.c", Path(temp) / "test"
    path.write_text(source)
    flags = ["cc", "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror",
             "-Wno-unused-function", "-Wno-unused-variable", "-Wno-unused-parameter",
             "-Wno-missing-field-initializers", "-I" + str(host),
             "-I" + str(_SL5 / "reference/dxvk/include/vulkan/include")]
    subprocess.run([*flags, str(path), "-o", str(binary)], check=True)
    cases = (3, 4, 5, 6, 7, 10) if os.environ.get("FV7_CASE") == "all" else (None,)
    for case in cases:
        run(binary, dict(os.environ, FV7_CASE=str(case)) if case else None)
    subprocess.run([*flags, "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                    str(path), "-o", str(binary)], check=True)
    sanitize_env = dict(os.environ)
    sanitize_env.pop("UT3_RHI_VK_BENCH", None)
    if not os.environ.get("FV7_EXPECT_FAILURES"):
        for case in cases:
            run(binary, dict(sanitize_env, FV7_CASE=str(case)) if case else sanitize_env)
print("PASS baseline assertion probes" if os.environ.get("FV7_EXPECT_FAILURES") else
      "PASS Vulkan direct/legacy command equality, QA mismatch detection, retained depth; ASan/UBSan")
