"""Exercise production native/legacy buffer kernels and RHI hooks."""
from pathlib import Path
import os
import subprocess
import tempfile
from rh10_integration import candidate_sources

ROOT = Path(__file__).resolve().parents[1]
def _sl5_root():
    for cand in Path(__file__).resolve().parents:
        if (cand / 'generated/ut3/functions_0692.c').is_file():
            return cand
    raise SystemExit('generated tree not found')
_SL5 = _sl5_root()
with tempfile.TemporaryDirectory(prefix="ut3-rhi-buffer-") as temp:
    binary = Path(temp) / "test"
    device = (ROOT / 'android/host/d3d9_device.c').read_text()
    if '#define RHI_BUFFER_HOOKS' not in device:
        device = candidate_sources()[ROOT / "android/host/d3d9_device.c"]
    def function(signature):
        begin = device.index(signature)
        end = device.index("{", begin) + 1
        depth = 1
        while depth:
            depth += (device[end] == "{") - (device[end] == "}")
            end += 1
        return device[begin:end] + "\n"
    consumers = "\n".join(function(signature) for signature in (
        "void d3d_state_release(", "static inline uint32_t api_set_stream_source(",
        "static inline uint32_t api_set_stream_source_freq(", "static inline uint32_t api_set_indices(",
        "static inline void unbind_up_stream(", "COM_METHOD(dev, GetStreamSource,", "COM_METHOD(dev, GetIndices,"))
    fixture = Path(temp) / "test.c"
    fixture.write_text((ROOT / "tests/test_rhi_buffer.c").read_text().replace("/* PRODUCTION_CONSUMERS */", consumers))
    flags = ["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror"]
    if os.environ.get("RH10_SANITIZE"):
        flags += ["-fsanitize=address,undefined", "-fno-omit-frame-pointer", "-fno-pie", "-no-pie"]
    subprocess.run([*flags,
                    "-Wno-unused-function", "-Wno-unused-variable", "-pthread",
                    "-I" + str(ROOT / "android/host"), str(fixture),
                    str(ROOT / "android/host/rhi_context.c"), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)

    resources = (ROOT / "android/host/rhi_vk_resources.inc").read_text()
    kernels = resources[resources.index("static vk_buffer *vk_allocate_geometry("):]
    context = (ROOT / "android/host/rhi_vk_context.inc").read_text()
    defer = context[context.index("static void vk_run_cleanup("):context.index("static int vk_device_extension(")]
    source = Path(temp) / "vk.c"
    source.write_text((ROOT / "tests/test_rhi_buffer_vk.c").read_text().replace(
        "/* PRODUCTION_DEFER */", defer).replace("/* PRODUCTION_BUFFERS */", kernels))
    subprocess.run([*flags,
                    "-Wno-unused-function", "-Wno-missing-field-initializers",
                    "-I" + str(_SL5 / "reference/dxvk/include/vulkan/include"),
                    str(source), "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
