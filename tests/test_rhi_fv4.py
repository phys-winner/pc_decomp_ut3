"""V4 sampler cache, draw-frequency policy, GLSL and software GLES pixels."""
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
host = ROOT / "android/host"
gl = (host / "d3d9_gl.c").read_text()
gles_draw = (host / "rhi_gles_draw.inc").read_text() if (host / "rhi_gles_draw.inc").exists() else gl
vk = (host / "rhi_vk_draw.inc").read_text()
source = (ROOT / "tests/test_rhi_fv4.c").read_text()
sampling = gl[gl.index("static char *rhi_gl_sampling_source("):gl.index("static EGLDisplay egl_display")]
samplers = gl[gl.index("typedef struct { uint32_t key[9]"):gl.index("/* What each texture unit")]
frequency = "v->frequencies" if gles_draw != gl else "d->st.stream_freq"
instances_begin = gles_draw.index("    uint32_t instances = (" + frequency + "[0]")
instances_end = gles_draw.index("if (" + frequency + "[stream] & 0x80000000u) { instances = 1; break; }", instances_begin)
instances = gles_draw[instances_begin:gles_draw.index("\n", instances_end)].replace(frequency, "d->st.stream_freq")
source = source.replace("/* SAMPLING */", sampling).replace("/* SAMPLERS */", samplers)
source = source.replace("/* INSTANCES */", instances)
assert "int instanced = !!(s->stream_freq[stream] & 0x80000000u)" in vk
assert "int per_instance = !!(frequency & 0x80000000u)" in vk
assert "instanced ? rhi_draw_instance_last(instances, s->stream_freq[stream]) : last" in vk
assert frequency + "[e->stream] & 0x3FFFFFFFu : 0u;" in gles_draw

with tempfile.TemporaryDirectory(prefix="ut3-fv4-") as temp:
    source_path, binary = Path(temp) / "test.c", Path(temp) / "test"
    source_path.write_text(source)
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-function", str(source_path), "-lEGL", "-lGLESv2", "-lm",
                    "-o", str(binary)], check=True)
    env = dict(os.environ, EGL_PLATFORM="surfaceless", LIBGL_ALWAYS_SOFTWARE="1")
    subprocess.run([str(binary), temp], check=True, env=env, timeout=30)
    for shader in ("pixel.frag", "vertex.vert", "projected.frag", "shadow.frag"):
        subprocess.run(["glslangValidator", str(Path(temp) / shader)], check=True)
    vk_fixture = (ROOT / "tests/test_rhi_fv4_vk.c").read_text()
    vk_sampler = vk[vk.index("typedef struct vk_sampler {"):vk.index("static vk_descriptors *descriptor_pools")]
    vk_sampler += "static vk_sampler *samplers;\n"
    vk_sampler += vk[vk.index("static VkSamplerAddressMode vk_address("):vk.index("static int vk_target_alias(")]
    source_path.write_text(vk_fixture.replace("/* VK_SAMPLER */", vk_sampler))
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-I" + str(_SL5 / "reference/dxvk/include/vulkan/include"),
                    str(source_path), "-lm", "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True)

print("PASS FV4 sampler eviction, single-instance fetch policy, GLSL validation, GLES mip-bias and vertex-sRGB pixels")
