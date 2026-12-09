static void vk_clear_area(const VkClearAttachment *a, uint32_t count, int32_t x, int32_t y,
                           int32_t right, int32_t bottom)
{
    if (x < right && y < bottom) {
        VkClearRect rect = {{{x, y}, {(uint32_t)(right - x), (uint32_t)(bottom - y)}}, 0, 1};
        vkCmdClearAttachments(vk_current()->commands, count, a, 1, &rect);
    }
}

/* A full-target clear before the pass opens is a load op. Anything else stays vkCmdClearAttachments. */
static int vk_clear_load_op(const vk_targets *targets, const VkClearAttachment *a, uint32_t count,
                            const int32_t bounds[4], uint32_t n, const int32_t *rects)
{
    if (!count || bounds[0] != 0 || bounds[1] != 0 || bounds[2] != (int32_t)targets->width ||
        bounds[3] != (int32_t)targets->height) return 0;
    if (n && rects && (n != 1 || rects[0] > 0 || rects[1] > 0 || rects[2] < bounds[2] || rects[3] < bounds[3]))
        return 0;
    uint32_t mask = 0;
    VkClearValue values[6] = {0};
    for (uint32_t i = 0; i < count; ++i) {
        if (a[i].aspectMask & VK_IMAGE_ASPECT_COLOR_BIT) {
            uint32_t slot = a[i].colorAttachment;
            if (slot >= 4) continue;
            mask |= 1u << slot;
            values[slot] = a[i].clearValue;
        }
        if (a[i].aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) {
            mask |= 1u << 4;
            values[4] = a[i].clearValue;
        }
        if (a[i].aspectMask & VK_IMAGE_ASPECT_STENCIL_BIT) {
            mask |= 1u << 5;
            values[5] = a[i].clearValue;
        }
    }
    return mask && vk_clear_whole(targets, mask, values);
}

static void vk_clear_rects(const vk_targets *targets, const VkClearAttachment *a, uint32_t count,
                           const int32_t bounds[4], uint32_t n, const int32_t *rects, int in_pass)
{
    if (!in_pass && vk_clear_load_op(targets, a, count, bounds, n, rects)) return;
    if (!count || !vk_begin_pass(targets)) return;
    const int32_t x = bounds[0], y = bounds[1], right = bounds[2], bottom = bounds[3];
    if (!n || !rects) { vk_clear_area(a, count, x, y, right, bottom); return; }
    for (uint32_t i = 0; i < n; ++i, rects += 4)
        vk_clear_area(a, count, rects[0] > x ? rects[0] : x, rects[1] > y ? rects[1] : y,
            rects[2] < right ? rects[2] : right, rects[3] < bottom ? rects[3] : bottom);
}

/* PowerVR can ignore an in-pass depth/stencil clear when a color attachment is bound. */
static int vk_probe_mixed_depth_clear(void)
{
    const VkFormat format = vk_texture_format(d3d_format_find(75 /* D3DFMT_D24S8 */), NULL, 0);
    const VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT |
        VK_FORMAT_FEATURE_TRANSFER_SRC_BIT;
    if (!vk_format_features(format, needed)) return -1;

    const VkExtent3D extent = {32, 32, 1};
    const VkImageAspectFlags depth_stencil = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    vk_image *color = vk_make_image(VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_UNDEFINED, VK_IMAGE_ASPECT_COLOR_BIT,
        extent, 1, 1, 0, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, (VkComponentMapping){0});
    vk_image *depth = vk_make_image(format, VK_FORMAT_UNDEFINED, depth_stencil, extent, 1, 1, 0,
        VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
        (VkComponentMapping){0});
    vk_buffer readback;
    if (!color || !depth || !vk_make_buffer(8, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &readback)) {
        if (color) vk_dispose_image(color);
        if (depth) vk_dispose_image(depth);
        return -1;
    }

    const int32_t bounds[] = {0, 0, (int32_t)extent.width, (int32_t)extent.height};
    vk_targets targets = {.color = {{.image = color}}, .width = extent.width, .height = extent.height};
    const VkClearAttachment black = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT};
    vk_clear_rects(&targets, &black, 1, bounds, 0, NULL, 1);
    targets.color[0].image = NULL;
    targets.depth.image = depth;
    VkClearAttachment clear = {.aspectMask = depth_stencil, .clearValue.depthStencil = {0.25f, 11}};
    vk_clear_rects(&targets, &clear, 1, bounds, 0, NULL, 1);
    targets.color[0].image = color;
    clear.clearValue.depthStencil = (VkClearDepthStencilValue){1.0f, 3};
    vk_clear_rects(&targets, &clear, 1, bounds, 0, NULL, 1);

    vk_transition(depth, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    const VkBufferImageCopy regions[] = {
        {.imageSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1}, .imageExtent = {1, 1, 1}},
        {.bufferOffset = 4, .imageSubresource = {VK_IMAGE_ASPECT_STENCIL_BIT, 0, 0, 1}, .imageExtent = {1, 1, 1}},
    };
    vkCmdCopyImageToBuffer(vk_begin(), depth->handle, depth->layout, readback.handle, 2, regions);
    vk_frame *frame = vk_current();
    vk_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
    vk_wait_frame(frame);
    const uint8_t *bytes = vk_buffer_map(&readback);
    uint32_t z;
    memcpy(&z, bytes, sizeof z);
    int depth_ok = format == VK_FORMAT_D24_UNORM_S8_UINT ? (z & 0xffffffu) == 0xffffffu : z == 0x3f800000u;
    const int stencil_ok = bytes[4] == clear.clearValue.depthStencil.stencil;
    if (!depth_ok || !stencil_ok)
        void_log("[vk] mixed clear readback: format %u, depth 0x%08x, stencil %u", format, z, bytes[4]);
    vk_buffer_dispose(&readback);
    vk_remove_image(depth);
    vk_remove_image(color);
    return depth_ok && stencil_ok;
}

void d3d_vk_clear(d3d_device *device, uint32_t n, const int32_t *rects, uint32_t flags,
                  uint32_t color, float z, uint32_t stencil)
{
    vk_targets targets = vk_device_targets(device);
    VkClearAttachment a[5] = {0};
    uint32_t count = 0;
    if (flags & 1)
        for (unsigned i = 0; i < 4; ++i) if (targets.color[i].image) {
            a[count] = (VkClearAttachment){.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .colorAttachment = i};
            vk_argb(color, a[count++].clearValue.color.float32);
        }
    if ((flags & 6) && targets.depth.image) {
        VkImageAspectFlags aspect = ((flags & 2) ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) |
            ((flags & 4) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
        aspect &= targets.depth.image->aspect;
        if (aspect) a[count++] = (VkClearAttachment){.aspectMask = aspect, .clearValue.depthStencil = {z, stencil}};
    }
    if (!count) return;
    const uint32_t *v = device->st.viewport;
    VkRect2D clip = vk_draw_clip(&device->st, &targets);
    int32_t x = clip.offset.x > (int32_t)v[0] ? clip.offset.x : (int32_t)v[0];
    int32_t y = clip.offset.y > (int32_t)v[1] ? clip.offset.y : (int32_t)v[1];
    int32_t right = clip.offset.x + (int32_t)clip.extent.width, bottom = clip.offset.y + (int32_t)clip.extent.height;
    if ((int32_t)(v[0] + v[2]) < right) right = (int32_t)(v[0] + v[2]);
    if ((int32_t)(v[1] + v[3]) < bottom) bottom = (int32_t)(v[1] + v[3]);
    const int32_t bounds[] = {x, y, right, bottom};
    if (vk.separate_depth_clear && (a[count - 1].aspectMask & (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT))) {
        vk_targets depth_only = {.depth = targets.depth, .width = targets.width, .height = targets.height};
        vk_clear_rects(&depth_only, &a[--count], 1, bounds, n, rects, 1);
    }
    /* Full clears become load ops. separate_depth_clear and partial rects stay in the pass. */
    vk_clear_rects(&targets, a, count, bounds, n, rects, vk.separate_depth_clear);
}

/* Direct native clear consumer. No device COM thunk or second state mirror. */
int rhi_vk_clear_record(d3d_device *device, const RhiClearRecord *record, const int32_t *rects)
{
    uint32_t n = record->count, flags = record->flags, color = record->color, stencil = record->stencil;
    float z = record->z;
    RhiAttachmentRecord attachments = {.depth = device->ds, .backbuffer = device->backbuffer};
    memcpy(attachments.color, device->rt, sizeof attachments.color);
    vk_targets targets = {0};
    for (unsigned i = 0; i < 4; ++i) targets.color[i] = vk_surface(attachments.color[i]);
    if (targets.color[0].image && targets.color[0].image->srgb_format)
        targets.color[0].srgb = !!device->st.rs[194];
    targets.depth = vk_surface(attachments.depth);
    d3d_surface *extent = attachments.color[0] ? attachments.color[0] : attachments.depth;
    if (extent) { targets.width = extent->width; targets.height = extent->height; }
    VkClearAttachment a[5] = {0};
    uint32_t count = 0;
    if (flags & 1)
        for (unsigned i = 0; i < 4; ++i) if (targets.color[i].image) {
            a[count] = (VkClearAttachment){.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .colorAttachment = i};
            vk_argb(color, a[count++].clearValue.color.float32);
        }
    if ((flags & 6) && targets.depth.image) {
        VkImageAspectFlags aspect = ((flags & 2) ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) |
            ((flags & 4) ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
        aspect &= targets.depth.image->aspect;
        if (aspect) a[count++] = (VkClearAttachment){.aspectMask = aspect, .clearValue.depthStencil = {z, stencil}};
    }
    if (!count) return 1;
    const uint32_t *v = device->st.viewport;
    VkRect2D clip = vk_draw_clip(&device->st, &targets);
    int32_t x = clip.offset.x > (int32_t)v[0] ? clip.offset.x : (int32_t)v[0];
    int32_t y = clip.offset.y > (int32_t)v[1] ? clip.offset.y : (int32_t)v[1];
    int32_t right = clip.offset.x + (int32_t)clip.extent.width, bottom = clip.offset.y + (int32_t)clip.extent.height;
    if ((int32_t)(v[0] + v[2]) < right) right = (int32_t)(v[0] + v[2]);
    if ((int32_t)(v[1] + v[3]) < bottom) bottom = (int32_t)(v[1] + v[3]);
    const int32_t bounds[] = {x, y, right, bottom};
    if (vk.separate_depth_clear && (a[count - 1].aspectMask & (VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT))) {
        vk_targets depth_only = {.depth = targets.depth, .width = targets.width, .height = targets.height};
        vk_clear_rects(&depth_only, &a[--count], 1, bounds, n, rects, 1);
    }
    /* Retain only the physical depth attachment, never add it to the logical
     * clear aspects. Clear has no sampled inputs. The existing retain-depth
     * switch, colour-view/extent checks and pass-break reasons remain in force. */
    if (!targets.depth.image && count) {
        if (vk_retain_clear_depth(&targets, vk_retain_depth())) rhi_target_count(RHI_TARGET_PASS_AVOIDED);
    }
    if (!vk.separate_depth_clear && vk_clear_load_op(&targets, a, count, bounds, n, rects)) {
        rhi_target_count(RHI_TARGET_LOAD_FOLD);
        return 1;
    }
    vk_clear_rects(&targets, a, count, bounds, n, rects, 1);
    return 1;
}

void d3d_vk_fill(d3d_surface *dst, const uint32_t *r, uint32_t color)
{
    vk_targets target = {.color = {vk_surface(dst)}, .width = dst->width, .height = dst->height};
    if (!r[0] && !r[1] && r[2] == dst->width && r[3] == dst->height && vk_direct_target)
        vk_direct_target(target.color[0]);
    if (!target.color[0].image || !target.color[0].image->attachments || !vk_begin_pass(&target)) return;
    VkClearAttachment a = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT};
    vk_argb(color, a.clearValue.color.float32);
    vk_clear_area(&a, 1, (int32_t)r[0], (int32_t)r[1], (int32_t)r[2], (int32_t)r[3]);
}

void d3d_vk_blit(d3d_surface *src, const uint32_t *sr, d3d_surface *dst, const uint32_t *dr, uint32_t filter)
{
    vk_attachment from = vk_surface(src), to = vk_surface(dst);
    if (!from.image || !to.image || from.image == to.image) return;
    if (from.image->aspect != to.image->aspect) return;
    VkImageAspectFlags aspect = from.image->aspect;
    uint32_t w = sr[2] - sr[0], h = sr[3] - sr[1];
    int copy = from.image->format == to.image->format && from.image->samples == to.image->samples &&
        w == dr[2] - dr[0] && h == dr[3] - dr[1];
    if (!copy && ((aspect != VK_IMAGE_ASPECT_COLOR_BIT && from.image->format != to.image->format) ||
        from.image->samples != VK_SAMPLE_COUNT_1_BIT || to.image->samples != VK_SAMPLE_COUNT_1_BIT ||
        !vk_format_features(from.image->format, VK_FORMAT_FEATURE_BLIT_SRC_BIT) ||
        !vk_format_features(to.image->format, VK_FORMAT_FEATURE_BLIT_DST_BIT))) {
        static unsigned ignored;
        if (ignored++ < 8) void_log("[vk] unsupported blit %08x -> %08x", src->format, dst->format);
        return;
    }
    /* The old backbuffer is dead on a full overwrite. Subsequent HUD passes
     * can render into this same acquired image, avoiding the final display blit. */
    if (!dr[0] && !dr[1] && dr[2] == dst->width && dr[3] == dst->height && vk_direct_target)
        vk_direct_target(to);
    vk_end_pass();
    vk_transition(from.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    vk_transition(to.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkCommandBuffer cmd = vk_begin();
    if (copy) {
        VkImageCopy copies[] = {
            {.srcSubresource = {aspect & ~VK_IMAGE_ASPECT_STENCIL_BIT, from.level, from.layer, 1},
             .srcOffset = {(int32_t)sr[0], (int32_t)sr[1], 0},
             .dstSubresource = {aspect & ~VK_IMAGE_ASPECT_STENCIL_BIT, to.level, to.layer, 1},
             .dstOffset = {(int32_t)dr[0], (int32_t)dr[1], 0}, .extent = {w, h, 1}},
            {.srcSubresource = {VK_IMAGE_ASPECT_STENCIL_BIT, from.level, from.layer, 1},
             .srcOffset = {(int32_t)sr[0], (int32_t)sr[1], 0},
             .dstSubresource = {VK_IMAGE_ASPECT_STENCIL_BIT, to.level, to.layer, 1},
             .dstOffset = {(int32_t)dr[0], (int32_t)dr[1], 0}, .extent = {w, h, 1}}
        };
        vkCmdCopyImage(cmd, from.image->handle, from.image->layout, to.image->handle, to.image->layout,
            aspect & VK_IMAGE_ASPECT_STENCIL_BIT ? 2 : 1, copies);
        return;
    }
    VkImageBlit region = {.srcSubresource = {aspect, from.level, from.layer, 1},
        .srcOffsets = {{(int32_t)sr[0], (int32_t)sr[1], 0}, {(int32_t)sr[2], (int32_t)sr[3], 1}},
        .dstSubresource = {aspect, to.level, to.layer, 1},
        .dstOffsets = {{(int32_t)dr[0], (int32_t)dr[1], 0}, {(int32_t)dr[2], (int32_t)dr[3], 1}}};
    int linear = filter == 2 && aspect == VK_IMAGE_ASPECT_COLOR_BIT &&
        vk_format_features(from.image->format, VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);
    if (aspect & VK_IMAGE_ASPECT_STENCIL_BIT) {
        region.srcSubresource.aspectMask = region.dstSubresource.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
        vkCmdBlitImage(cmd, from.image->handle, from.image->layout, to.image->handle, to.image->layout, 1, &region, VK_FILTER_NEAREST);
        region.srcSubresource.aspectMask = region.dstSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    }
    vkCmdBlitImage(cmd, from.image->handle, from.image->layout, to.image->handle, to.image->layout, 1, &region,
        linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
}

void d3d_vk_mips(d3d_texture *t)
{
    vk_image *im = TEX_RT(t)->vk;
    if (!im || im->levels < 2 || im->aspect != VK_IMAGE_ASPECT_COLOR_BIT ||
        !vk_format_features(im->format, VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
                                      VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)) return;
    vk_end_pass();
    vk_transition(im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkCommandBuffer cb = vk_begin();
    VkExtent3D src = im->extent;
    for (uint32_t level = 1; level < im->levels; ++level) {
        VkExtent3D dst = {src.width > 1 ? src.width / 2 : 1, src.height > 1 ? src.height / 2 : 1,
                          src.depth > 1 ? src.depth / 2 : 1};
        vk_image_barrier(cb, im->handle, (VkImageSubresourceRange){im->aspect, level - 1, 1, 0, im->layers},
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkImageBlit region = {.srcSubresource = {im->aspect, level - 1, 0, im->layers},
            .srcOffsets = {{0, 0, 0}, {(int32_t)src.width, (int32_t)src.height, (int32_t)src.depth}},
            .dstSubresource = {im->aspect, level, 0, im->layers},
            .dstOffsets = {{0, 0, 0}, {(int32_t)dst.width, (int32_t)dst.height, (int32_t)dst.depth}}};
        vkCmdBlitImage(cb, im->handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            im->handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region, VK_FILTER_LINEAR);
        src = dst;
    }
    vk_image_barrier(cb, im->handle, (VkImageSubresourceRange){im->aspect, 0, im->levels - 1, 0, im->layers},
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    vk_image_barrier(cb, im->handle, (VkImageSubresourceRange){im->aspect, im->levels - 1, 1, 0, im->layers},
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    im->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

int d3d_vk_read(d3d_surface *surface, const uint32_t *rect, float *out)
{
    vk_attachment a = vk_surface(surface);
    vk_image *im = a.image;
    if (!im || !surface->fmt || surface->fmt->block_bytes || im->extent.depth > 1 || im->samples != VK_SAMPLE_COUNT_1_BIT)
        return 0;
    const d3d_format *format = surface->fmt;
    uint32_t w = rect[2] - rect[0], h = rect[3] - rect[1];
    int rgb_as_rgba = format->internal == GL_RGB8 && im->format == VK_FORMAT_R8G8B8A8_UNORM;
    int depth = !!(im->aspect & VK_IMAGE_ASPECT_DEPTH_BIT);
    uint32_t pixel_bytes = depth ? (im->format == VK_FORMAT_D16_UNORM ? 2 : 4) : rgb_as_rgba ? 4 : format->gl_bits / 8;
    vk_buffer buffer = {0};
    if (!w || !h || !vk_make_buffer((VkDeviceSize)w * h * pixel_bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &buffer)) return 0;
    vk_end_pass();
    vk_transition(im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkCommandBuffer cmd = vk_begin();
    VkBufferImageCopy region = {
        .imageSubresource = {depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, a.level, a.layer, 1},
        .imageOffset = {(int32_t)rect[0], (int32_t)rect[1], 0}, .imageExtent = {w, h, 1}};
    vkCmdCopyImageToBuffer(cmd, im->handle, im->layout, buffer.handle, 1, &region);
    vk_frame *frame = vk_current();
    vk_submit(VK_NULL_HANDLE, VK_NULL_HANDLE);
    vk_wait_frame(frame);
    vk_read_queries(frame);
    const void *pixels = vk_buffer_map(&buffer);
    if (!depth) {
        d3d_gl_layout_to_rgba(rgb_as_rgba ? GL_RGBA : format->format, format->type, pixels, w * h, out);
        GLint sw[4];
        d3d_storage_swizzle(format, surface->usage | (!surface->container ? D3DUSAGE_RENDERTARGET : 0), sw);
        d3d_swizzle_rgba(sw, out, w * h);
    } else {
        for (uint32_t i = 0; i < w * h; ++i) {
            float z = im->format == VK_FORMAT_D16_UNORM ? ((const uint16_t *)pixels)[i] / 65535.0f :
                im->format == VK_FORMAT_D32_SFLOAT || im->format == VK_FORMAT_D32_SFLOAT_S8_UINT ?
                    ((const float *)pixels)[i] : (((const uint32_t *)pixels)[i] & 0xffffffu) / 16777215.0f;
            for (unsigned j = 0; j < 4; ++j) out[4 * i + j] = z;
        }
    }
    vk_buffer_dispose(&buffer);
    return 1;
}

/* RH15 typed transfer kernel. Image-wide layouts match the canonical tracker;
 * face/mip selection lives in the command, and same-image transfers use GENERAL
 * so the single image never has contradictory tracked source/dest layouts. */
/* Query state and physical depth retention are consumer-owned. Keeping the
 * UP payload lets the original draw remain inside an already compatible pass. */
int rhi_vk_copy_keep_draw(d3d_device *device)
{
    if (vk_logical_query) return 1;
    if (!vk_pass_open) return 0;
    vk_targets target=vk_device_targets(device);
    if (!target.depth.image && !device->st.rs[7] && !device->st.rs[52])
        (void)vk_retain_clear_depth(&target,1);
    return vk_same_targets(&vk_bound_targets,&target);
}
int rhi_vk_copy_record(const RhiCopyRecord *a)
{
    vk_attachment from=vk_surface(a->src),to=vk_surface(a->dst);
    if (!from.image || !to.image || from.image->aspect != to.image->aspect) return 0;
    vk_image *s=from.image,*d=to.image;
    uint32_t w=a->sr[2]-a->sr[0],h=a->sr[3]-a->sr[1];
    int same=s==d;
    if (same && from.level==to.level && from.layer==to.layer)
        return !memcmp(a->sr,a->dr,sizeof a->sr);
    int size=w==a->dr[2]-a->dr[0] && h==a->dr[3]-a->dr[1];
    int copy=size && s->format==d->format && s->samples==d->samples;
    int resolve=size && s->format==d->format && s->samples!=VK_SAMPLE_COUNT_1_BIT &&
        d->samples==VK_SAMPLE_COUNT_1_BIT && s->aspect==VK_IMAGE_ASPECT_COLOR_BIT;
    PFN_vkCmdResolveImage resolve_image=NULL;
    if (resolve) {
        resolve_image=(PFN_vkCmdResolveImage)vkGetDeviceProcAddr(vk.device,"vkCmdResolveImage");
        if (!resolve_image) return 0;
    }
    if (!copy && !resolve && (s->samples!=VK_SAMPLE_COUNT_1_BIT || d->samples!=VK_SAMPLE_COUNT_1_BIT ||
        (s->aspect!=VK_IMAGE_ASPECT_COLOR_BIT && s->format!=d->format) ||
        !vk_format_features(s->format,VK_FORMAT_FEATURE_BLIT_SRC_BIT) ||
        !vk_format_features(d->format,VK_FORMAT_FEATURE_BLIT_DST_BIT))) return 0;
    /* Retain the existing direct-display ownership protocol. */
    if (!a->dr[0] && !a->dr[1] && a->dr[2]==a->dst->width && a->dr[3]==a->dst->height && vk_direct_target)
        vk_direct_target(to);
    vk_end_pass();
    VkImageLayout before_s=s->layout,before_d=d->layout;
    vk_transition(s,same?VK_IMAGE_LAYOUT_GENERAL:VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    if (!same) vk_transition(d,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkCommandBuffer cmd=vk_begin();
    /* An unchanged layout still needs a dependency for earlier transfer writes. */
    if (before_s==s->layout) vk_image_barrier(cmd,s->handle,(VkImageSubresourceRange){s->aspect,0,s->levels,0,s->layers},s->layout,s->layout);
    if (!same && before_d==d->layout) vk_image_barrier(cmd,d->handle,(VkImageSubresourceRange){d->aspect,0,d->levels,0,d->layers},d->layout,d->layout);
    if (resolve) {
        VkImageResolve r={.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,from.level,from.layer,1},
            .srcOffset={(int32_t)a->sr[0],(int32_t)a->sr[1],0},
            .dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,to.level,to.layer,1},
            .dstOffset={(int32_t)a->dr[0],(int32_t)a->dr[1],0},.extent={w,h,1}};
        resolve_image(cmd,s->handle,s->layout,d->handle,d->layout,1,&r);
    } else for (unsigned bit=1;bit<=VK_IMAGE_ASPECT_STENCIL_BIT;bit<<=1) {
        if (!(s->aspect&bit)) continue;
        if (copy) {
            VkImageCopy r={.srcSubresource={bit,from.level,from.layer,1},
                .srcOffset={(int32_t)a->sr[0],(int32_t)a->sr[1],0},
                .dstSubresource={bit,to.level,to.layer,1},
                .dstOffset={(int32_t)a->dr[0],(int32_t)a->dr[1],0},.extent={w,h,1}};
            vkCmdCopyImage(cmd,s->handle,s->layout,d->handle,d->layout,1,&r);
        } else {
            VkImageBlit r={.srcSubresource={bit,from.level,from.layer,1},
                .srcOffsets={{(int32_t)a->sr[0],(int32_t)a->sr[1],0},{(int32_t)a->sr[2],(int32_t)a->sr[3],1}},
                .dstSubresource={bit,to.level,to.layer,1},
                .dstOffsets={{(int32_t)a->dr[0],(int32_t)a->dr[1],0},{(int32_t)a->dr[2],(int32_t)a->dr[3],1}}};
            int linear=bit==VK_IMAGE_ASPECT_COLOR_BIT && a->filter==2 &&
                vk_format_features(s->format,VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);
            vkCmdBlitImage(cmd,s->handle,s->layout,d->handle,d->layout,1,&r,linear?VK_FILTER_LINEAR:VK_FILTER_NEAREST);
        }
    }
    /* Return to the tracked consumer layout, with transfer write/read visibility.
     * UNDEFINED is an allocation state and is never a legal restore target. */
    if (before_s!=VK_IMAGE_LAYOUT_UNDEFINED) vk_transition(s,before_s);
    if (!same && before_d!=VK_IMAGE_LAYOUT_UNDEFINED) vk_transition(d,before_d);
    if (!copy && !resolve) rhi_copy_event(RHI_COPY_BLITS,1);
    return 1;
}
