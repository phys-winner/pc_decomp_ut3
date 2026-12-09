static VkFormat vk_format_of(GLenum format)
{
    switch (format) {
    case GL_R8: return VK_FORMAT_R8_UNORM;
    case GL_RG8: return VK_FORMAT_R8G8_UNORM;
    case GL_RGB8: return VK_FORMAT_R8G8B8_UNORM;
    case GL_RGBA8: return VK_FORMAT_R8G8B8A8_UNORM;
    case GL_RGB565: return VK_FORMAT_R5G6B5_UNORM_PACK16;
    case GL_RGB5_A1: return VK_FORMAT_R5G5B5A1_UNORM_PACK16;
    case GL_RGBA4: return VK_FORMAT_R4G4B4A4_UNORM_PACK16;
    case GL_RGB10_A2: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    case GL_RG8_SNORM: return VK_FORMAT_R8G8_SNORM;
    case GL_RGBA8_SNORM: return VK_FORMAT_R8G8B8A8_SNORM;
    case GL_R16F: return VK_FORMAT_R16_SFLOAT;
    case GL_RG16F: return VK_FORMAT_R16G16_SFLOAT;
    case GL_RGBA16F: return VK_FORMAT_R16G16B16A16_SFLOAT;
    case GL_R32F: return VK_FORMAT_R32_SFLOAT;
    case GL_RG32F: return VK_FORMAT_R32G32_SFLOAT;
    case GL_RGBA32F: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case GL_DEPTH_COMPONENT16: return VK_FORMAT_D16_UNORM;
    case GL_DEPTH_COMPONENT24: return VK_FORMAT_X8_D24_UNORM_PACK32;
    case GL_DEPTH_COMPONENT32F: return VK_FORMAT_D32_SFLOAT;
    case GL_DEPTH24_STENCIL8: return VK_FORMAT_D24_UNORM_S8_UINT;
    case GL_COMPRESSED_RGB8_ETC2: return VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK;
    case GL_COMPRESSED_RGBA8_ETC2_EAC: return VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK;
    case GL_COMPRESSED_RGBA_ASTC_4x4_KHR: return VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
    case GL_COMPRESSED_RGBA_ASTC_5x5_KHR: return VK_FORMAT_ASTC_5x5_UNORM_BLOCK;
    case GL_COMPRESSED_RGBA_ASTC_6x6_KHR: return VK_FORMAT_ASTC_6x6_UNORM_BLOCK;
    default: return VK_FORMAT_UNDEFINED;
    }
}

static VkFormat vk_srgb_of(VkFormat format)
{
    switch (format) {
    case VK_FORMAT_R8G8B8A8_UNORM: return VK_FORMAT_R8G8B8A8_SRGB;
    case VK_FORMAT_R8G8B8_UNORM: return VK_FORMAT_R8G8B8_SRGB;
    case VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK: return VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK;
    case VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK: return VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK;
    case VK_FORMAT_ASTC_4x4_UNORM_BLOCK: return VK_FORMAT_ASTC_4x4_SRGB_BLOCK;
    case VK_FORMAT_ASTC_5x5_UNORM_BLOCK: return VK_FORMAT_ASTC_5x5_SRGB_BLOCK;
    case VK_FORMAT_ASTC_6x6_UNORM_BLOCK: return VK_FORMAT_ASTC_6x6_SRGB_BLOCK;
    case VK_FORMAT_BC1_RGBA_UNORM_BLOCK: return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
    case VK_FORMAT_BC2_UNORM_BLOCK: return VK_FORMAT_BC2_SRGB_BLOCK;
    case VK_FORMAT_BC3_UNORM_BLOCK: return VK_FORMAT_BC3_SRGB_BLOCK;
    /* BC4/BC5 (ATI1/ATI2) carry no colour: no sRGB view. */
    default: return VK_FORMAT_UNDEFINED;
    }
}

/* The aggregate textureCompressionBC feature is not asked for: PowerVR reports it false and still
 * samples BC1-BC5, and a format's own properties are valid without the feature (vk_block_format). */
static VkFormat vk_bc_of(const d3d_format *format)
{
    switch (format->conv) {
    case CONV_DXT1: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    case CONV_DXT3: return VK_FORMAT_BC2_UNORM_BLOCK;
    case CONV_DXT5: return VK_FORMAT_BC3_UNORM_BLOCK;
    case CONV_ATI1: return VK_FORMAT_BC4_UNORM_BLOCK;
    case CONV_ATI2: return VK_FORMAT_BC5_UNORM_BLOCK;
    default: return VK_FORMAT_UNDEFINED;
    }
}

static int vk_format_features(VkFormat format, VkFormatFeatureFlags needed)
{
    if (format == VK_FORMAT_UNDEFINED) return 0;
    VkFormatProperties features;
    vkGetPhysicalDeviceFormatProperties(vk.physical, format, &features);
    return (features.optimalTilingFeatures & needed) == needed;
}

/* A block format this driver samples with linear filtering, together with the sRGB sibling the
 * image's second view uses (D3DSAMP_SRGBTEXTURE): what the launcher's driver check reports too. */
static int vk_block_format(VkFormat format)
{
    const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    /* Developer A/B of the decoded-DXT path on a BC driver: userdata/vulkan-no-bc hides BC1-BC7. */
    static int hide_bc = -1;
    if (format >= VK_FORMAT_BC1_RGB_UNORM_BLOCK && format <= VK_FORMAT_BC7_SRGB_BLOCK) {
        if (hide_bc < 0) {
            char path[1100];
            snprintf(path, sizeof path, "%s/vulkan-no-bc", void_data_dir());
            hide_bc = access(path, F_OK) == 0;
            if (hide_bc) void_log("[vk] developer switch vulkan-no-bc: BC formats hidden");
        }
        if (hide_bc) return 0;
    }
    VkFormat srgb = vk_srgb_of(format);
    return vk_format_features(format, need) && (srgb == VK_FORMAT_UNDEFINED || vk_format_features(srgb, need));
}

static VkFormat vk_texture_format(const d3d_format *f, const d3d_native_format *native, int volume)
{
    if (native) return vk_format_of(native->internal);
    VkFormat format = vk_format_of(f->internal), bc = vk_bc_of(f);
    if (!volume && vk_block_format(bc)) return bc;
    if (f->depth && !vk_format_features(format, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT))
        format = f->stencil ? VK_FORMAT_D32_SFLOAT_S8_UINT : VK_FORMAT_D32_SFLOAT;
    if (format == VK_FORMAT_R8G8B8_UNORM) format = VK_FORMAT_R8G8B8A8_UNORM;
    return format;
}

static VkComponentSwizzle vk_component(GLint value)
{
    switch (value) {
    case GL_RED: return VK_COMPONENT_SWIZZLE_R;
    case GL_GREEN: return VK_COMPONENT_SWIZZLE_G;
    case GL_BLUE: return VK_COMPONENT_SWIZZLE_B;
    case GL_ALPHA: return VK_COMPONENT_SWIZZLE_A;
    case GL_ZERO: return VK_COMPONENT_SWIZZLE_ZERO;
    case GL_ONE: return VK_COMPONENT_SWIZZLE_ONE;
    default: return VK_COMPONENT_SWIZZLE_IDENTITY;
    }
}

static vk_image *vk_storage(const d3d_format *f, const d3d_native_format *native, uint32_t usage,
                           VkExtent3D extent, uint32_t levels, uint32_t faces, uint32_t multisample, int volume)
{
    if (!f || !f->internal) return NULL;
    VkFormat format = vk_texture_format(f, native, volume);
    VkSampleCountFlagBits samples = multisample ? multisample : VK_SAMPLE_COUNT_1_BIT;
    VkImageUsageFlags role = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    if (samples == VK_SAMPLE_COUNT_1_BIT) role |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (f->depth) {
        aspect = VK_IMAGE_ASPECT_DEPTH_BIT | (f->stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
        role |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    } else if (usage & D3DUSAGE_RENDERTARGET) {
        role |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    GLint sw[4];
    d3d_storage_swizzle(f, usage, sw);
    VkComponentMapping mapping = {vk_component(sw[0]), vk_component(sw[1]), vk_component(sw[2]), vk_component(sw[3])};
    if (f->depth) mapping = (VkComponentMapping){VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R,
                                                  VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_R};
    return vk_make_image(format, vk_srgb_of(format), aspect, extent, levels, faces, volume, samples, role, mapping);
}

void d3d_vk_surface_create(d3d_surface *s)
{
    uint32_t usage = s->usage | (!s->fmt->depth && s->fmt->render_target ? D3DUSAGE_RENDERTARGET : 0);
    SURF_RT(s)->vk = vk_storage(s->fmt, NULL, usage, (VkExtent3D){s->width, s->height, 1}, 1, 1, s->multisample, 0);
    if (!SURF_RT(s)->vk)
        void_fatal("Vulkan cannot create surface %ux%u format %08x", s->width, s->height, s->format);
}

void d3d_vk_surface_free(d3d_surface *s) { vk_remove_image(SURF_RT(s)->vk); }

void d3d_vk_texture_create(d3d_texture *t)
{
    if (TEX_RT(t)->vk) vk_remove_image(TEX_RT(t)->vk);
    TEX_RT(t)->vk = vk_storage(t->fmt, TEX_RT(t)->rt_native, t->usage,
        (VkExtent3D){t->width, t->height, t->depth}, t->levels, (uint32_t)t->faces, 0, t->rtype == D3DRTYPE_VOLUMETEXTURE);
    if (!TEX_RT(t)->vk)
        void_fatal("Vulkan cannot create texture %ux%u format %08x", t->width, t->height, t->format);
}

void d3d_vk_texture_free(d3d_texture *t) { vk_remove_image(TEX_RT(t)->vk); }

static vk_attachment vk_surface(d3d_surface *s)
{
    if (!s) return (vk_attachment){0};
    if (s->container) return (vk_attachment){.image = TEX_RT(s->container)->vk, .level = s->level, .layer = s->face};
    return (vk_attachment){.image = SURF_RT(s)->vk};
}

static void vk_upload(vk_attachment a, uint32_t x, uint32_t y, VkExtent3D extent,
                      const void *data, size_t bytes)
{
    if (!a.image || !bytes) return;
    if (vk.gpu_profile && vk_bound_pass) ++vk.work.upload_breaks;
    vk_end_pass();
    vk_image *image = a.image;
    VkImageAspectFlags aspect = image->aspect;
    if (aspect & VK_IMAGE_ASPECT_STENCIL_BIT) aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
    if (image->layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL)
        vk_image_barrier(vk_begin(), image->handle, (VkImageSubresourceRange){image->aspect, a.level, 1, a.layer, 1},
            image->layout, image->layout);
    else
        vk_transition(image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkCommandBuffer cmd = vk_begin();
    VkBuffer staging;
    VkDeviceSize offset;
    void *dst = vk_stage(bytes, 64, &staging, &offset);
    if (!dst) void_fatal("Vulkan staging allocation failed for %zu bytes", bytes);
    memcpy(dst, data, bytes);
    VkBufferImageCopy region = {.bufferOffset = offset,
        .imageSubresource = {aspect, a.level, a.layer, 1},
        .imageOffset = {(int32_t)x, (int32_t)y, 0}, .imageExtent = extent};
    vkCmdCopyBufferToImage(cmd, staging, image->handle, image->layout, 1, &region);
}

void d3d_vk_upload_native(d3d_texture *t, uint32_t face, uint32_t level, uint32_t w, uint32_t h,
                          const void *data, uint32_t size)
{
    vk_upload((vk_attachment){.image = TEX_RT(t)->vk, .level = level, .layer = face}, 0, 0, (VkExtent3D){w, h, 1}, data, size);
}

static void vk_upload_guest(vk_attachment target, const d3d_format *format, uint32_t usage,
    uint32_t x, uint32_t y, VkExtent3D extent, const uint8_t *data, uint32_t pitch)
{
    if (!target.image) return;
    uint32_t rows = d3d_format_rows(format, extent.height);
    if (format->block_bytes && target.image->format == vk_bc_of(format)) {
        uint32_t expected = d3d_format_pitch(format, extent.width);
        if (pitch == expected) {
            vk_upload(target, x, y, extent, data, (size_t)rows * pitch);
            return;
        }
        uint8_t *packed = malloc((size_t)rows * expected);
        if (!packed) void_fatal("Vulkan block upload allocation failed");
        for (uint32_t row = 0; row < rows; ++row)
            memcpy(packed + (size_t)row * expected, data + (size_t)row * pitch, expected);
        vk_upload(target, x, y, extent, packed, (size_t)rows * expected);
        free(packed);
        return;
    }
    size_t pixels = (size_t)extent.width * extent.height;
    int rgb_to_rgba = format->internal == GL_RGB8 && target.image->format == VK_FORMAT_R8G8B8A8_UNORM;
    size_t slice = pixels * (rgb_to_rgba ? 4 : format->gl_bits / 8);
    uint8_t *volume = extent.depth > 1 || rgb_to_rgba ? malloc(slice * extent.depth) : NULL;
    if (!volume && (extent.depth > 1 || rgb_to_rgba)) void_fatal("Vulkan pixel conversion allocation failed");
    for (uint32_t z = 0; z < extent.depth; ++z) {
        void *owned;
        size_t bytes;
        const uint8_t *converted = d3d_format_convert(format, data + (size_t)z * pitch * rows,
            extent.width, extent.height, pitch, &owned, &bytes, !!(usage & D3DUSAGE_RENDERTARGET));
        if (rgb_to_rgba) {
            uint8_t *dst = volume + z * slice;
            for (size_t i = 0; i < pixels; ++i) {
                memcpy(dst + 4 * i, converted + 3 * i, 3);
                dst[4 * i + 3] = 255;
            }
        } else if (volume) {
            memcpy(volume + z * slice, converted, bytes);
        } else {
            vk_upload(target, x, y, extent, converted, bytes);
        }
        if (rhi_texture_trace_uploads && owned) rhi_texture_event(RHI_TEX_CONVERT, 1);
        free(owned);
    }
    if (volume) vk_upload(target, x, y, extent, volume, slice * extent.depth);
    free(volume);
}

void d3d_vk_upload_texture(d3d_texture *t, uint32_t face, uint32_t level, uint32_t x, uint32_t y,
                           uint32_t w, uint32_t h, const uint8_t *data, uint32_t pitch)
{
    uint32_t depth = t->depth >> level;
    VkExtent3D extent = {w, h, depth ? depth : 1};
    vk_upload_guest((vk_attachment){.image = TEX_RT(t)->vk, .level = level, .layer = face}, t->fmt, t->usage, x, y, extent, data, pitch);
}

void d3d_vk_upload_surface(d3d_surface *s, uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                           const uint8_t *data, uint32_t pitch)
{
    vk_upload_guest(vk_surface(s), s->fmt, s->usage | (!s->fmt->depth && s->fmt->render_target ? D3DUSAGE_RENDERTARGET : 0),
        x, y, (VkExtent3D){w, h, 1}, data, pitch);
}

static vk_buffer *vk_allocate_geometry(uint32_t size, int index)
{
    vk_buffer *storage = calloc(1, sizeof *storage);
    if (!storage || !vk_make_buffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT |
          (index ? VK_BUFFER_USAGE_INDEX_BUFFER_BIT : VK_BUFFER_USAGE_VERTEX_BUFFER_BIT),
          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, storage)) void_fatal("Vulkan cannot allocate buffer of %u bytes", size);
    return storage;
}
void d3d_vk_buffer_create(d3d_buffer *b) { BUF_RT(b)->vk = vk_allocate_geometry(b->size, b->index); }

static void vk_remove_buffer(void *object)
{
    vk_buffer_dispose(object);
    free(object);
}

void d3d_vk_buffer_free(d3d_buffer *b)
{
    if (!BUF_RT(b)->vk) return;
    if (vk.gpu_profile && vk_bound_pass) ++vk.work.release_breaks;
    vk_end_pass();
    vk_defer(vk_remove_buffer, BUF_RT(b)->vk);
    BUF_RT(b)->vk = NULL;
}

static void vk_upload_geometry(vk_buffer *storage, int index, uint32_t offset, uint32_t bytes, const void *src)
{
    if (!storage || !bytes) return;
    if (vk.gpu_profile) {
        vk.work.geometry_breaks += vk_bound_pass != VK_NULL_HANDLE;
        vk.work.geometry_bytes += bytes;
    }
    vk_end_pass();
    VkCommandBuffer cmd = vk_begin();
    VkBuffer staged;
    VkDeviceSize at;
    void *mapped = vk_stage(bytes, 4, &staged, &at);
    if (!mapped) void_fatal("Vulkan staging allocation failed for buffer");
    memcpy(mapped, src, bytes);
    VkAccessFlags use = index ? VK_ACCESS_INDEX_READ_BIT : VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT;
    VkBufferMemoryBarrier barrier = {.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .srcAccessMask = use | VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = storage->handle, .offset = offset, .size = bytes};
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 1, &barrier, 0, NULL);
    VkBufferCopy region = {at, offset, bytes};
    vkCmdCopyBuffer(cmd, staged, storage->handle, 1, &region);
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = use;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
        0, 0, NULL, 1, &barrier, 0, NULL);
}
void d3d_vk_buffer_upload(d3d_buffer *b, uint32_t offset, uint32_t bytes, const void *src)
{
    if (offset > b->size || bytes > b->size - offset) void_fatal("Vulkan buffer upload outside allocation");
    vk_upload_geometry(BUF_RT(b)->vk, b->index, offset, bytes, src);
}
