"""Exercise production span tracking, queue serialization and GLES uploads on a host."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
thread = (ROOT / "android/host/d3d9_thread.c").read_text()
shader = (ROOT / "android/host/d3d9_shader.c").read_text()
queue = thread[thread.index("uint32_t d3d_rt_dirty_bits["):]
queue = queue[:queue.index("/* The frame number")]
program = shader[shader.index("typedef struct { int type, index, count; } umap_t;"):shader.index("static program_t *programs[")]
start = shader.index("void d3d_shader_upload(")
opening = shader.index("{", start)
depth, end = 1, opening + 1
while depth:
    depth += (shader[end] == "{") - (shader[end] == "}")
    end += 1
uploads = shader[shader.index("static void pack("):end]
vk_program = (ROOT / "android/host/rhi_vk_program.inc").read_text().split("typedef struct {\n    shader_spv_module")[0]
vk_draw = (ROOT / "android/host/rhi_vk_draw.inc").read_text()
vk_bindings = vk_draw[vk_draw.index("static inline __attribute__((always_inline)) uint32_t vk_draw_bindings("):vk_draw.index("static VkRect2D vk_draw_clip(")]
fixture = (ROOT / "tests/test_rhi_constants.c").read_text()
fixture = fixture.replace("/* PRODUCTION_QUEUE */", queue).replace("/* PRODUCTION_UPLOAD */", program + "\nstatic program_t *current_program;\n" + uploads)
fixture = fixture.replace("/* VULKAN_TEST */", (ROOT / "tests/test_rhi_constants_vk.inc").read_text().replace(
    "/* PRODUCTION_VK_PROGRAM */", vk_program).replace("/* PRODUCTION_VK_BINDINGS */", vk_bindings))
with tempfile.TemporaryDirectory(prefix="ut3-rhi-constants-") as temp:
    source, binary = Path(temp) / "test.c", Path(temp) / "test"
    source.write_text(fixture)
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                    "-pthread", "-I" + str(ROOT / "android/host"),
                    "-I" + str(_SL5 / "reference/dxvk/include/vulkan/include"), str(source),
                    str(ROOT / "android/host/rhi_context.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
