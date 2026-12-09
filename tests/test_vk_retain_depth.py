"""Exercise production depth retention, raster state and pass ends with mock Vulkan."""
from pathlib import Path
import subprocess
import tempfile
import os

ROOT = Path(__file__).resolve().parents[1]
host = ROOT / "android/host"
draw = (host / "rhi_vk_draw.inc").read_text()
context = (host / "rhi_vk_context.inc").read_text()
queries = (host / "rhi_vk_queries.inc").read_text()


def function(source, signature):
    start = source.index(signature)
    opening = source.index("{", start)
    depth, end = 1, opening + 1
    while depth:
        depth += (source[end] == "{") - (source[end] == "}")
        end += 1
    return source[start:end]


# Reuse the present suite's Vulkan driver mocks, with a separate scenario.
fixture = (ROOT / "tests/test_rhi_vk_present.c").read_text()
fixture = fixture[:fixture.index("int main(")]
fixture = fixture.replace("/* PRODUCTION_STATE */", context[
    context.index("enum { VK_FRAME_COUNT"):context.index("static VkDeviceSize vk_align")])
fixture = fixture.replace("/* PRODUCTION_SUBMIT */", context[
    context.index("static void vk_submit("):context.index("static void *vk_stage(")])
fixture = fixture.replace("/* PRODUCTION_DROP */", context[
    context.index("static void vk_drop_swapchain("):context.index("static void vk_context_destroy(")])
fixture = fixture.replace("/* PRODUCTION_OPERATIONS */", "")
fixture += r'''
static const char *void_data_dir(void) { return getenv("VK_TEST_DATA"); }
typedef struct { void *vk; } d3d_texture;
#define TEX_RT(t) (t)
typedef struct { uint32_t rs[210]; d3d_texture *textures[20]; } d3d_state;
typedef struct { d3d_surface *ds; d3d_state st; } d3d_device;
typedef struct { struct { uint32_t sampler_mask; } stage[2]; } vk_program;
enum { VK_DRIVER_SYSTEM };
static int vk_driver_mode;
'''
fixture += draw[draw.index("typedef struct {"):draw.index("typedef struct vk_pipeline {")]
fixture += function(queries, "static int vk_userdata_switch(") + "\n"
fixture += function(queries, "static int vk_queries_off(") + "\n"
fixture += function(queries, "static int vk_query_pass(") + "\n"
fixture += function(draw, "static int vk_retain_depth(") + "\n"
fixture += function(draw, "static void vk_retain_draw_depth(") + "\n"
fixture += function(draw, "static void vk_blend_preset(") + "\n"
fixture += draw[draw.index("enum {\n    VK_RS_DEPTH"):draw.index("static VkPipeline vk_pipeline_for(")]
fixture += r'''
int main(int argc, char **argv)
{
    assert(argc == 5);
    int enabled = atoi(argv[1]);
    assert(vk_retain_depth() == enabled);
    vk.props.vendorID = atoi(argv[4]) ? 0x5143 : 0x13b5;
    vk.props.deviceID = 6u << 24;
    assert(vk_queries_off() == atoi(argv[2]));
    assert(vk_query_pass() == atoi(argv[3]));
    assert(vk_userdata_switch("absent", -1) == -1);
    assert(vk_userdata_switch("zero", 1) == 0);
    assert(vk_userdata_switch("one", 0) == 1);
    assert(vk_userdata_switch("empty", 0) == 1);
    vk_image color = image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT);
    vk_image depth = image(VK_FORMAT_D24_UNORM_S8_UINT, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT);
    vk_targets target = {.color = {{.image = &color}}, .depth = {.image = &depth}, .width = 128, .height = 128};
    vk_targets logical = target;
    logical.depth = (vk_attachment){0};
    vk_program program = {0};
    d3d_device device = {0};
    device.st.rs[7] = device.st.rs[14] = device.st.rs[52] = 1;
    device.st.rs[195] = 0x3f800000u;
    assert(vk_begin_pass(&target));
    unsigned ends_before = pass_ends, begins_before = pass_begins;
    uint64_t loads_before = vk.work.loads, stores_before = vk.work.stores;
    vk_targets selected = logical;
    vk_retain_draw_depth(&selected, &program, &device.st);
    assert((selected.depth.image == &depth) == enabled);
    assert(vk_begin_pass(&selected));
    assert(pass_ends == ends_before + !enabled);
    assert(pass_begins == begins_before + !enabled);
    vk_pipeline_key key = {0};
    vk_raster_key(&key, &device, &selected);
    assert(!key.states[VK_RS_DEPTH] && !key.states[VK_RS_DEPTH_WRITE] && !key.states[VK_RS_STENCIL]);
    assert(!key.states[VK_RS_DEPTH_BIAS]);
    d3d_surface depth_surface = {.image = &depth};
    device.ds = &depth_surface;
    assert(vk_begin_pass(&target));
    key = (vk_pipeline_key){0};
    vk_raster_key(&key, &device, &target);
    assert(key.states[VK_RS_DEPTH] && key.states[VK_RS_DEPTH_WRITE] && key.states[VK_RS_STENCIL]);
    d3d_surface system_depth = {0};
    device.ds = &system_depth;
    key = (vk_pipeline_key){0};
    vk_raster_key(&key, &device, &target);
    assert(!key.states[VK_RS_DEPTH] && !key.states[VK_RS_DEPTH_WRITE] &&
        !key.states[VK_RS_STENCIL] && !key.states[VK_RS_DEPTH_BIAS]);
    device.ds = &depth_surface;
    assert(pass_ends == ends_before + 2 * !enabled);
    if (enabled) assert(vk.work.loads == loads_before && vk.work.stores == stores_before);
    else {
        assert(vk.work.pass_ends[VK_BREAK_DEPTH] == 2);
        assert(vk.work.loads == loads_before + 4 && vk.work.stores == stores_before + 4);
    }

    /* FV7b: a fresh same-sized colour target cannot carry unused retained
     * D24S8 into a new pass. Present saves two LOADs and two STOREs, while
     * the original pass still stores both aspects for a later logical rebind. */
    vk_image fresh = image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT);
    fresh.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    selected = logical; selected.color[0].image = &fresh;
    loads_before = vk.work.loads; stores_before = vk.work.stores;
    uint64_t color_breaks = vk.work.pass_ends[VK_BREAK_COLOR];
    uint64_t present_breaks = vk.work.pass_ends[VK_BREAK_PRESENT];
    assert(last_attachments[1].storeOp == VK_ATTACHMENT_STORE_OP_STORE &&
        last_attachments[1].stencilStoreOp == VK_ATTACHMENT_STORE_OP_STORE);
    vk_retain_draw_depth(&selected, &program, &device.st);
    assert(!selected.depth.image);
    assert(vk_begin_pass(&selected));
    assert(last_attachment_count == 1);
    vk_end_frame_pass(NULL);
    assert(vk.work.loads == loads_before + 1 && vk.work.stores == stores_before + 1);
    assert(vk.work.pass_ends[VK_BREAK_COLOR] == color_breaks + 1 &&
        vk.work.pass_ends[VK_BREAK_PRESENT] == present_breaks + 1);
    assert(vk_begin_pass(&target));
    assert(last_attachments[1].loadOp == VK_ATTACHMENT_LOAD_OP_LOAD &&
        last_attachments[1].stencilLoadOp == VK_ATTACHMENT_LOAD_OP_LOAD);
    /* Every colour view component and the exact extent must continue. */
    for (unsigned change = 0; change < 5; ++change) {
        selected = logical;
        if (change == 0) selected.color[0].level = 1;
        if (change == 1) selected.color[0].layer = 1;
        if (change == 2) selected.color[0].srgb = 1;
        if (change == 3) selected.color[1] = selected.color[0];
        if (change == 4) selected.width = 64;
        vk_retain_draw_depth(&selected, &program, &device.st);
        assert(!selected.depth.image);
    }

    /* Active fragment AND vertex sampling must not become an attachment alias. */
    d3d_texture texture = {.vk = &depth};
    for (unsigned stage = 0; stage < 2; ++stage) {
        program.stage[stage].sampler_mask = 1;
        device.st.textures[stage ? 0 : 16] = &texture;
        selected = logical;
        vk_retain_draw_depth(&selected, &program, &device.st);
        assert(!selected.depth.image);
        ends_before = pass_ends;
        vk_transition(&depth, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        assert(pass_ends == ends_before + 1 && !vk_bound_pass);
        assert(depth.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        assert(vk_begin_pass(&selected));
        program.stage[stage].sampler_mask = 0;
        device.st.textures[stage ? 0 : 16] = NULL;
        assert(vk_begin_pass(&target));
    }
    assert(vk.work.pass_ends[VK_BREAK_UPLOAD_TRANSITION] == 2);

    /* Larger framebuffer cannot retain undersized depth. */
    vk_image large = image(VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT);
    large.extent.width = 256;
    selected = logical; selected.color[0].image = &large; selected.width = 256;
    vk_retain_draw_depth(&selected, &program, &device.st);
    assert(!selected.depth.image);
    ends_before = pass_ends;
    assert(vk_begin_pass(&selected));
    assert(pass_ends == ends_before + 1 && vk.work.pass_ends[VK_BREAK_COLOR] == color_breaks + 2);
    assert(vk_begin_pass(&target));
    /* Even a small colour target requires identical sample counts. */
    color.samples = VK_SAMPLE_COUNT_2_BIT;
    selected = logical;
    vk_retain_draw_depth(&selected, &program, &device.st);
    assert(!selected.depth.image);
    ends_before = pass_ends;
    /* FV7: caps expose 1x only; invalid explicit samples cannot open a pass. */
    assert(!vk_begin_pass(&selected));
    assert(pass_ends == ends_before);
    color.samples = VK_SAMPLE_COUNT_1_BIT;
    assert(vk_begin_pass(&target));
    /* Mip extent matters, and an ended pass must never retain stale depth. */
    vk_bound_targets.depth.level = 1;
    selected = logical;
    vk_retain_draw_depth(&selected, &program, &device.st);
    assert(!selected.depth.image);
    vk_bound_targets.depth.level = 0;
    vk_end_pass_reason(VK_BREAK_QUERY);
    assert(vk.work.pass_ends[VK_BREAK_QUERY] == 1);
    selected = logical;
    vk_retain_draw_depth(&selected, &program, &device.st);
    assert(!selected.depth.image);

    /* Clears use logical targets and cannot clear retained depth/stencil. */
    assert(vk_begin_pass(&target));
    VkClearValue values[6] = {0};
    assert(vk_clear_whole(&logical, 1, values));
    assert(!vk_bound_targets.depth.image && vk_pending_clear == 1);
    vk_end_frame_pass(NULL);
    assert(vk.work.pass_ends[VK_BREAK_PRESENT] == present_breaks + 2);
    assert(last_attachment_count == 1);
    assert(vk_begin_pass(&target)); vk_end_pass();
    assert(vk.work.pass_ends[VK_BREAK_OTHER] == 1);
    /* No-op ends/unopened binds count no GPU pass breaks. */
    ends_before = pass_ends; vk_end_pass_reason(VK_BREAK_QUERY);
    vk_bind_targets(&target); vk_end_pass_reason(VK_BREAK_QUERY);
    assert(ends_before == pass_ends && vk.work.pass_ends[VK_BREAK_QUERY] == 1);
    uint64_t total = 0;
    for (unsigned i = 0; i < VK_BREAK_COUNT; ++i) total += vk.work.pass_ends[i];
    assert(total == pass_ends && pass_begins == pass_ends && vk.work.passes == pass_begins);
    vk_targets_destroy(); free(color.attachments); free(depth.attachments); free(large.attachments); free(fresh.attachments);
    puts("PASS depth retention, logical depth/stencil state, sampling, extent/samples, clears and pass-break reasons");
    return 0;
}
'''

with tempfile.TemporaryDirectory(prefix="ut3-vk-retain-") as temp:
    temp = Path(temp)
    source, binary = temp / "test.c", temp / "test"
    source.write_text(fixture)
    subprocess.run(["cc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-function", "-Wno-unused-variable", "-Wno-missing-field-initializers",
                    "-ffunction-sections", "-Wl,--gc-sections", "-I" + str(host),
                    "-I" + str(ROOT / "reference/dxvk/include/vulkan/include"), str(source),
                    "-o", str(binary)], check=True)
    for name, value in (("zero", "0"), ("one", "1"), ("empty", "")):
        (temp / name).write_text(value)
    for setting, expected in (("1", 1), ("0", 0), ("", 1), (None, 1)):
        switch = temp / "vulkan-retain-depth"
        if setting is None:
            switch.unlink()
        else:
            switch.write_text(setting)
        subprocess.run([str(binary), str(expected), "0", "0", "0"], env=dict(os.environ, VK_TEST_DATA=str(temp)),
                       check=True, timeout=30)
    for off, enable, disable, vendor, expected_off, expected_pass in (
            ("1", None, None, 0, 1, 0), ("0", "1", None, 0, 0, 1),
            (None, "0", None, 1, 0, 0), (None, "1", "1", 0, 0, 0),
            (None, None, "0", 0, 0, 0), (None, None, None, 1, 0, 1),
            (None, None, "1", 1, 0, 0)):
        for name, value in (("vulkan-no-queries", off), ("vulkan-query-pass", enable),
                            ("vulkan-no-query-pass", disable)):
            path = temp / name
            if value is None:
                path.unlink(missing_ok=True)
            else:
                path.write_text(value)
        subprocess.run([str(binary), "1", str(expected_off), str(expected_pass), str(vendor)],
                       env=dict(os.environ, VK_TEST_DATA=str(temp)), check=True, timeout=30)

# Keep the production draw/clear wiring under test as well as the helper bodies.
body = function(draw, "int vk_draw_record_kernel(")
assert body.index("vk_retain_draw_depth(&targets, program, s);") < body.index("vk_draw_bindings(program")
assert "vk_retain_draw_depth" not in (host / "rhi_vk_operations.inc").read_text()
startup = function((host / "rhi_vulkan.c").read_text(), "static int vk_init_renderer(")
assert all(name + "();" in startup for name in ("vk_retain_depth", "vk_queries_off", "vk_query_pass"))
