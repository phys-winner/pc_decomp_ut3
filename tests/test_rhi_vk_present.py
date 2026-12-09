"""Run production Vulkan target/present code against a deterministic host WSI."""
from pathlib import Path
import subprocess
import os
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
context = (backend / "rhi_vk_context.inc").read_text()
state = context[context.index("enum { VK_FRAME_COUNT"):context.index("static VkDeviceSize vk_align")]
submit = context[context.index("static void vk_submit("):context.index("static void *vk_stage(")]
drop = context[context.index("static void vk_drop_swapchain("):context.index("static void vk_context_destroy(")]
operations = (host / "rhi_vk_operations.inc").read_text()
clear_load = operations[operations.index("static int vk_clear_load_op("):operations.index("static void vk_clear_rects(")]
blit = operations[operations.index("void d3d_vk_blit("):operations.index("void d3d_vk_mips(")]
fixture = (ROOT / "tests/test_rhi_vk_present.c").read_text()
fixture = fixture.replace("/* PRODUCTION_STATE */", state).replace("/* PRODUCTION_SUBMIT */", submit)
fixture = fixture.replace("/* PRODUCTION_DROP */", drop)
fixture = fixture.replace("/* PRODUCTION_OPERATIONS */", clear_load + blit)
with tempfile.TemporaryDirectory(prefix="ut3-vk-present-") as temp:
    source, binary = Path(temp) / "test.c", Path(temp) / "test"
    source.write_text(fixture)
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-function", "-Wno-unused-variable", "-Wno-missing-field-initializers",
                    "-ffunction-sections", "-Wl,--gc-sections", "-I" + str(backend), "-I" + str(host),
                    "-I" + str(_SL5 / "reference/dxvk/include/vulkan/include"), str(source),
                    "-o", str(binary)], check=True)
    run(binary)
