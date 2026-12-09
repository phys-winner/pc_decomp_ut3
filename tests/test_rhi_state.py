"""Compile production state decoding, registry, legacy adapters and RHI hooks."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
host = ROOT / "android/host"
device = (host / "d3d9_device.c").read_text()
native = (host / "rhi_native.inc").read_text()
adapters = device[device.index("static int sampler_slot("):device.index("/* COM, native RHI and D3DX")]
hooks = native[native.index("/* Render-state lists:"):native.index("/* 01596D70 /")]
if '/* Keep the port7 binder' in hooks:
    hooks = hooks[:hooks.index('/* Keep the port7 binder')]
lifetime = native[native.index("#define RHI_STATE_LIFETIME"):native.index("#undef RHI_STATE_LIFETIME")]
scissor = device[device.index("static void api_set_scissor("):device.index("COM_METHOD(dev, SetScissorRect")]
scissor += native[native.index("static void rhi_set_scissor("):native.index("static void rhi_set_render_target(")]
apply = device[device.index("static inline int next_flag("):device.index("/* State block application")]
apply += device[device.index("void d3d_stateblock_apply("):device.index("    int constants = 0;")] + "}\n"
resource = (host / "d3d9_resource.c").read_text()
capture = "static void d3d_stateblock_capture(d3d_stateblock *sb) {\n d3d_state *src = &sb->dev->st, *s = &sb->state;\n"
capture += resource[resource.index("    for (int i = 0; i < 16; ++i) if (sb->rec_stream[i]) {"):resource.index("    for (int i = 0; i < 256; ++i) if (sb->rec_vs_f[i])")] + "}\n"
capture += device[device.index("static void rhi_stateblock_capture("):device.index("COM_METHOD(rhi_sb, Capture")]
# This fixture isolates state capture; native buffer ownership has its own
# production-kernel fixture in test_rhi_buffer.py.
capture = capture.replace("rhi_buffer_ref_set(", "d3d_ref_set(")
apply = apply.replace("rhi_buffer_ref_set(", "d3d_ref_set(")
adapters = adapters.replace('rhi_buffer_ref_set(', 'd3d_ref_set(').replace('rhi_buffer_resolve_slot(n, buffer)', 'host_or_null(buffer)').replace('rhi_buffer_resolve(', 'host_or_null(')
vk = (host / "rhi_vk_draw.inc").read_text()
vk = vk[vk.index("static void vk_blend_preset("):vk.index("static VkPipeline vk_pipeline_for(")]
gl = (host / "rhi_gles_draw.inc").read_text()
gl = gl[gl.index("typedef struct {\n    uint32_t rs[33]"):gl.index("    ui_rect(d, v->viewport, key.viewport);")]
gl = gl[:gl.index("static int rhi_gles_raster_dirty")] + gl[gl.index("static raster_state_key rhi_gles_raster_key("):]
gl = gl.replace("static raster_state_key rhi_gles_raster_key(const RhiGlesResources *v)",
                "static raster_state_key capture_gl_state_key(d3d_device *d)")
gl = gl.replace("    d3d_device *d = v->shared;\n", "")
gl = gl.replace("v->raster", "d->st.rs").replace("v->depth", "d->ds")
gl += "return key; }\n"
fixture = (ROOT / "tests/test_rhi_state.c").read_text()
fixture = fixture.replace("/* ADAPTERS */", "void *rhi_shader_decl_payload(uint32_t guest) { return guest ? &objects[guest] : NULL; }\nint rhi_shader_decl_known(uint32_t guest) { return guest != 0; }\nstatic void rhi_native_bad_decl(void) {}\n" + adapters).replace("/* HOOKS */", hooks)
fixture = fixture.replace("/* LIFETIME */", lifetime)
fixture = fixture.replace("/* SCISSOR */", scissor).replace("/* APPLY */", apply)
fixture = fixture.replace("/* CAPTURE */", capture)
fixture = fixture.replace("/* BACKENDS */", vk + gl)
with tempfile.TemporaryDirectory(prefix="ut3-rhi-state-") as temp:
    source, binary = Path(temp) / "test.c", Path(temp) / "test"
    source.write_text(fixture)
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-function", "-Wno-unused-variable", "-pthread",
                    "-I" + str(host), str(source), str(host / "rhi_context.c"),
                    "-lm", "-o", str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=30)
