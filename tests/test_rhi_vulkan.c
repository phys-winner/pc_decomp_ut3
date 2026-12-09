/* Real Vulkan readback and precise occlusion. Uses the archive linker's SM3
 * fixture, including a vertex attribute consumed as integer data. */
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../android/host/d3d9_internal.h"
#include "../android/host/d3d9_thread.inc"

_Noreturn void void_fatal(const char *text, ...)
{
    va_list args;
    va_start(args, text);
    vfprintf(stderr, text, args);
    va_end(args);
    fputc('\n', stderr);
    exit(1);
}

#include "../android/host/rhi_vk_context.inc"
#include "../android/host/rhi_vk_targets.inc"
#include "../android/host/rhi_vk_queries.inc"

enum { SIDE = 128, VISIBLE_SAMPLES = 6328 };

static VkShaderModule read_shader(const char *path)
{
    FILE *file = fopen(path, "rb");
    assert(file && !fseek(file, 0, SEEK_END));
    long bytes = ftell(file);
    assert(bytes >= 20 && bytes <= 1 << 20 && !fseek(file, 0, SEEK_SET));
    uint32_t *code = malloc((size_t)bytes);
    assert(code && fread(code, 1, (size_t)bytes, file) == (size_t)bytes && !fclose(file));
    VkShaderModuleCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = (size_t)bytes, .pCode = code};
    VkShaderModule shader;
    vk_require(vkCreateShaderModule(vk.device, &ci, NULL, &shader), "fixture shader");
    free(code);
    return shader;
}

typedef struct { float pos[4]; uint8_t color[4]; } vertex;

static VkPipeline make_pipeline(VkRenderPass pass, VkPipelineLayout layout, VkShaderModule vs, VkShaderModule ps,
                                uint32_t alpha, float reference)
{
    struct { uint32_t func; float ref; } args = {alpha, reference};
    const VkSpecializationMapEntry entries[] = {{0, 0, 4}, {1, 4, 4}};
    VkSpecializationInfo spec = {2, entries, sizeof args, &args};
    VkPipelineShaderStageCreateInfo stages[] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs, .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = ps, .pName = "main", .pSpecializationInfo = &spec},
    };
    VkVertexInputAttributeDescription attributes[] = {
        {0, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 0}, {1, 0, VK_FORMAT_R8G8B8A8_UINT, 16},
    };
    VkVertexInputBindingDescription binding = {0, sizeof(vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkPipelineVertexInputStateCreateInfo vertex_state = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        .vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &binding,
        .vertexAttributeDescriptionCount = 2, .pVertexAttributeDescriptions = attributes};
    VkPipelineInputAssemblyStateCreateInfo ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
        .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
    VkViewport viewport = {0.5f, SIDE + 0.5f, SIDE, -SIDE, 0, 1};
    VkRect2D clip = {{0, 0}, {SIDE, SIDE}};
    VkPipelineViewportStateCreateInfo vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
        .viewportCount = 1, .pViewports = &viewport, .scissorCount = 1, .pScissors = &clip};
    VkPipelineRasterizationStateCreateInfo raster = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
        .polygonMode = VK_POLYGON_MODE_FILL, .lineWidth = 1.0f};
    VkPipelineMultisampleStateCreateInfo samples = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
    VkPipelineDepthStencilStateCreateInfo depth = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
        .depthTestEnable = VK_TRUE, .depthWriteEnable = VK_TRUE, .depthCompareOp = VK_COMPARE_OP_LESS};
    VkPipelineColorBlendAttachmentState write = {.colorWriteMask = 15};
    VkPipelineColorBlendStateCreateInfo blend = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
        .attachmentCount = 1, .pAttachments = &write};
    VkGraphicsPipelineCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
        .stageCount = 2, .pStages = stages, .pVertexInputState = &vertex_state, .pInputAssemblyState = &ia,
        .pViewportState = &vp, .pRasterizationState = &raster, .pMultisampleState = &samples,
        .pDepthStencilState = &depth, .pColorBlendState = &blend, .layout = layout, .renderPass = pass};
    VkPipeline pipeline;
    vk_require(vkCreateGraphicsPipelines(vk.device, VK_NULL_HANDLE, 1, &ci, NULL, &pipeline), "fixture pipeline");
    return pipeline;
}

int main(int argc, char **argv)
{
    assert(argc == 3);
    assert(vk_context_init(NULL, 1));
    vk_end_queries = vk_split_query;
    vk.recycle = vk_read_queries;
    printf("Vulkan GPU %s API %u.%u\n", vk.props.deviceName,
        VK_API_VERSION_MAJOR(vk.props.apiVersion), VK_API_VERSION_MINOR(vk.props.apiVersion));
    VkExtent3D extent = {SIDE, SIDE, 1};
    vk_image *color = vk_make_image(VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_UNDEFINED, VK_IMAGE_ASPECT_COLOR_BIT,
        extent, 1, 1, 0, VK_SAMPLE_COUNT_1_BIT,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, (VkComponentMapping){0});
    vk_image *depth = vk_make_image(VK_FORMAT_D16_UNORM, VK_FORMAT_UNDEFINED, VK_IMAGE_ASPECT_DEPTH_BIT,
        extent, 1, 1, 0, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, (VkComponentMapping){0});
    vk_buffer pixels = {0};
    assert(color && depth && vk_make_buffer(SIDE * SIDE * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &pixels));
    vk_targets target = {.color = {{.image = color}}, .depth = {.image = depth}, .width = SIDE, .height = SIDE};
    VkPipelineLayoutCreateInfo li = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    VkPipelineLayout layout;
    vk_require(vkCreatePipelineLayout(vk.device, &li, NULL, &layout), "fixture layout");
    VkShaderModule vs = read_shader(argv[1]), ps = read_shader(argv[2]);
    /* DXVK oracle's (8,8), (120,8), (8,120) in 128x128 screen coordinates. */
    const vertex triangle[] = {
        {{-.875f, .875f, .5f, 1}, {1, 0, 1, 1}}, {{.875f, .875f, .5f, 1}, {1, 0, 1, 1}},
        {{-.875f, -.875f, .5f, 1}, {1, 0, 1, 1}},
    };
    VkPipeline pipeline = VK_NULL_HANDLE, alpha_pipeline = VK_NULL_HANDLE;
    d3d_query_rt queries[3] = {{.q.type = 9}, {.q.type = 9}, {.q.type = 9}};
    for (unsigned pass = 0; pass < 3; ++pass) {
        vk_frame *frame = vk_current();
        VkCommandBuffer cmd = vk_begin();
        VkBuffer vb;
        VkDeviceSize offset;
        void *mapped = vk_stage(sizeof triangle, 4, &vb, &offset);
        assert(mapped);
        memcpy(mapped, triangle, sizeof triangle);
        VkRenderPass rp = vk_begin_pass(&target);
        assert(rp);
        if (!pipeline) {
            pipeline = make_pipeline(rp, layout, vs, ps, 0, 0);
            alpha_pipeline = make_pipeline(rp, layout, vs, ps, 2, 255);
        }
        VkClearAttachment attachments[] = {
            {VK_IMAGE_ASPECT_COLOR_BIT, 0, {.color = {{0, 0, 0, 1}}}},
            {VK_IMAGE_ASPECT_DEPTH_BIT, 0, {.depthStencil = {1, 0}}},
        };
        VkClearRect rect = {{{0, 0}, {SIDE, SIDE}}, 0, 1};
        vkCmdClearAttachments(cmd, 2, attachments, 1, &rect);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &offset);
        for (unsigned i = 0; i < 3; ++i) {
            if (i == 2) {
                vkCmdClearAttachments(cmd, 1, &attachments[1], 1, &rect);
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, alpha_pipeline);
            }
            assert(!d3d_vk_query_issue(&queries[i].q, 2));
            vk_query_before_draw();
            vkCmdDraw(cmd, 3, 1, 0, 0);
            if (i == 0 && pass == 2) {
                vk_end_pass();
                assert(vk_begin_pass(&target) == rp);
                vk_query_before_draw();
                vkCmdDraw(cmd, 3, 1, 0, 0);
                assert(((vk_occlusion *)queries[i].vk)->pending == 2);
            }
            assert(d3d_vk_query_issue(&queries[i].q, 1));
            uint32_t pending = 0xa5a55a5a;
            assert(!d3d_vk_query_ready(&queries[i].q, &pending) && pending == 0xa5a55a5a);
        }
        vk_transition(color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = extent};
        vkCmdCopyImageToBuffer(cmd, color->handle, color->layout, pixels.handle, 1, &region);
        vk_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
        vk_wait_frame(frame);
        vk_read_queries(frame);
        for (unsigned i = 0; i < 3; ++i) {
            uint32_t samples;
            assert(d3d_vk_query_ready(&queries[i].q, &samples));
            if (samples != (i == 0 ? VISIBLE_SAMPLES : 0))
                void_fatal("Occlusion case %u returned %u samples", i, samples);
        }
        const uint8_t *rgba = vk_buffer_map(&pixels);
        unsigned colored = 0;
        for (unsigned i = 0; i < SIDE * SIDE * 4; i += 4) {
            assert((rgba[i] == 0 || rgba[i] == 255) && rgba[i + 1] == 0 && rgba[i + 2] == rgba[i] && rgba[i + 3] == 255);
            colored += rgba[i] == 255;
        }
        assert(colored == VISIBLE_SAMPLES);
    }
    assert(vk.work.query_resets == VK_FRAME_COUNT * VK_QUERY_CAPACITY + 3u);
    for (unsigned i = 0; i < 3; ++i) d3d_vk_query_free(&queries[i].q);
    vkDestroyPipeline(vk.device, alpha_pipeline, NULL);
    vkDestroyPipeline(vk.device, pipeline, NULL);
    vkDestroyShaderModule(vk.device, vs, NULL);
    vkDestroyShaderModule(vk.device, ps, NULL);
    vkDestroyPipelineLayout(vk.device, layout, NULL);
    vk_remove_image(color);
    vk_remove_image(depth);
    vk_targets_destroy();
    vk_buffer_dispose(&pixels);
    vk_context_destroy();
    puts("PASS Vulkan pixel readback, precise 6328/0/0 samples (visible/depth/alpha), pending bytes, frame and pool reuse");
    return 0;
}
