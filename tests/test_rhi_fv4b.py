"""Exercise production Vulkan selection with optional features and 1.0/1.1 loaders."""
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
context = (Path(os.environ.get("FV7_BASELINE", ROOT / "android/host")) / "rhi_vk_context.inc").read_text()
state = context[context.index("enum { VK_FRAME_COUNT"):context.index("static VkDeviceSize vk_align")]
init = context[context.index("static int vk_context_init("):context.index("/* Render-thread time blocked")]
fixture = (ROOT / "tests/test_rhi_fv4b.c").read_text()
fixture = fixture.replace("/* STATE */", state).replace("/* INIT */", init)
with tempfile.TemporaryDirectory(prefix="ut3-fv4b-") as temp:
    source, binary = Path(temp) / "test.c", Path(temp) / "test"
    source.write_text(fixture)
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-variable", "-Wno-missing-field-initializers",
                    "-I" + str(_SL5 / "reference/dxvk/include/vulkan/include"),
                    str(source), "-o", str(binary)], check=True)
    run(binary)
    run(binary, env=dict(os.environ, W6_NO_PRECISE="1"))
