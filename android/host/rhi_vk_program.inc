typedef struct {
    uint16_t type, count, index;
} vk_uniform_ref;

typedef struct {
    uint8_t usage, index, location, type;
} vk_vertex_attribute;

typedef struct vk_program {
    struct vk_program *next;
    d3d_shader *vs, *ps;
    VkShaderModule modules[2];
    VkDescriptorSetLayout sets[4];
    VkPipelineLayout layout;
    uint64_t descriptor_serial;
    VkDescriptorSet descriptors[4];
    VkDescriptorImageInfo textures[20];
    VkBuffer uniform_buffers[2];
    const RhiConstants *constant_owner;
    vk_vertex_attribute inputs[32];
    uint32_t inputs_count;
    struct {
        vk_uniform_ref uniform[288];
        uint32_t uniform_count, uniform_bytes, sampler_mask, sampler_types;
        uint8_t *uniform_data; /* packed backend cache, never authoritative registers */
        uint64_t seen, serial;
        uint32_t offset;
    } stage[2];
    struct vk_pipeline *pipelines;
    struct vk_pipeline *last_pipeline;
    void *failed_key; /* cold failure/backoff memo; never part of either pipeline cache */
    uint32_t pipeline_retry, pipeline_backoff;
} vk_program;

typedef struct {
    shader_spv_module module;
    const MOJOSHADER_parseData *meta;
    void *payload;
    int from_archive;
} vk_spirv_source;

static shader_archive_map spirv_archive;
static vk_program *vk_programs[512];
static uint64_t vk_archive_hits, vk_shader_misses;
static d3d_shader vk_screen_vertex;
static const MOJOSHADER_parseData *vk_screen_bytecode;

static int vk_prepare_screen_vertex(void)
{
    static const char text[] =
        "vs_3_0\n"
        "dcl_position0 v0\ndcl_texcoord0 v1\ndcl_color0 v2\ndcl_color1 v3\n"
        "dcl_position0 o0\ndcl_texcoord0 o1\ndcl_color0 o2\ndcl_color1 o3\n"
        "def c1, 0, 1, 0, 0\n"
        "abs r2.x, v0.w\nslt r2.x, c1.x, r2.x\nadd r2.x, c1.y, -r2.x\n"
        "add r2.x, r2.x, v0.w\nrcp r1.w, r2.x\n"
        "mad r0.xy, v0, c0, c0.zwzw\nmov r0.z, v0.z\n"
        "mul o0.xyz, r0, r1.w\nmov o0.w, r1.w\n"
        "mov o1, v1\nmov o2, v2\nmov o3, v3\n";
    vk_screen_bytecode = MOJOSHADER_assemble("positiont.asm", text, sizeof text - 1,
        NULL, 0, NULL, 0, NULL, 0, NULL, NULL, NULL, NULL, NULL);
    if (!vk_screen_bytecode || vk_screen_bytecode->error_count) {
        if (vk_screen_bytecode && vk_screen_bytecode->error_count)
            void_log("[vk] screen vertex shader: %s", vk_screen_bytecode->errors[0].error);
        return 0;
    }
    vk_screen_vertex.size = vk_screen_bytecode->output_len;
    vk_screen_vertex.bytecode = (uint8_t *)vk_screen_bytecode->output;
    return 1;
}

static void vk_free_source(vk_spirv_source *s)
{
    free(s->module.allocation);
    if (s->from_archive) archive_metadata_free(s->meta);
    else MOJOSHADER_freeParseData(s->meta);
    free(s->payload);
    memset(s, 0, sizeof *s);
}

static void vk_compare_source(d3d_shader *shader, uint32_t bgra,
                              const MOJOSHADER_parseData *base, const vk_spirv_source *actual);

static int vk_load_source(d3d_shader *shader, uint32_t bgra, const MOJOSHADER_parseData *base, vk_spirv_source *out)
{
    open_shader_archive(&spirv_archive, "stock-shaders.utsp", UT3_SPIRV_ARCHIVE);
    void *storage;
    const shader_archive_record *r = shader_record(&spirv_archive, shader, bgra, &storage);
    if (r) {
        MOJOSHADER_parseData *p = archive_metadata(r, shader->pixel, storage);
        if (p) {
            out->module.pd = *p;
            if (unpack_spirv(p->output, (size_t)p->output_len, &out->module)) {
                out->meta = p;
                out->from_archive = 1;
                ++vk_archive_hits;
                rhi_shader_archive_event(1);
                if (rhi_shader_qa_enabled()) vk_compare_source(shader, bgra, base, out);
                return 1;
            }
            archive_metadata_free(p);
        } else free(storage);
    }
    rhi_shader_archive_event(0);
    /* Not in the shipped archive: translated here. Stock game shaders never come this way
     * (tools/check_shader_archives.py); the port's own screen-space vertex shader, a D3DCOLOR input
     * layout no recorded pair used, a mod's material or Exact mode do. Each one is named in the log. */
    if (vk_shader_misses++ < 64)
        void_log("[vk] shader translated on the device: %s %016llx, %u bytes, variant %x%s",
            shader->pixel ? "pixel" : "vertex", (unsigned long long)shader_code_hash(shader->bytecode, shader->size),
            shader->size, bgra, shader == &vk_screen_vertex ? " (the port's screen-space vertex shader)" : "");
    MOJOSHADER_swizzle swizzles[16];
    uint32_t count = 0;
    for (int i = 0; bgra && i < 16 && i < base->attribute_count; ++i)
        if (bgra & (1u << i))
            swizzles[count++] = (MOJOSHADER_swizzle){base->attributes[i].usage, base->attributes[i].index, {2, 1, 0, 3}};
    const uint8_t *code = shader->parse_code ? shader->parse_code : shader->bytecode;
    uint32_t code_size = shader->parse_code ? shader->parse_size : shader->size;
    out->meta = MOJOSHADER_parse(MOJOSHADER_PROFILE_SPIRV, "main", code, code_size, swizzles, count, NULL, 0, NULL, NULL, NULL);
    if (out->meta && out->meta->error_count && strstr(out->meta->errors[0].error, "without a CTAB")) {
        uint32_t bytes;
        uint8_t *patched = d3d_shader_synthetic_ctab(code, code_size, shader->pixel, &bytes);
        if (patched) {
            MOJOSHADER_freeParseData(out->meta);
            out->meta = MOJOSHADER_parse(MOJOSHADER_PROFILE_SPIRV, "main", patched, bytes,
                swizzles, count, NULL, 0, NULL, NULL, NULL);
            free(patched);
        }
    }
    uint32_t bytes = 0;
    out->payload = pack_spirv(out->meta, &bytes);
    if (out->payload) {
        out->module.pd = *out->meta;
        if (unpack_spirv(out->payload, bytes, &out->module)) {
            if (rhi_shader_qa_enabled()) vk_compare_source(shader, bgra, base, out);
            return 1;
        }
    }
    if (out->meta && out->meta->error_count)
        void_log("[vk] SM3 translation failed (%s): %s", shader->pixel ? "pixel" : "vertex", out->meta->errors[0].error);
    vk_free_source(out);
    return 0;
}

static int vk_input_location(const shader_spv_module *module, unsigned usage, unsigned index)
{
    if (usage >= MOJOSHADER_USAGE_TOTAL || index >= 16) return -1;
    const SpirvPatchTable *table = spirv_table(module);
    uint32_t declaration = table->attrib_type_offsets[usage][index];
    const uint32_t *code = (const uint32_t *)module->pd.output;
    size_t words = (module->pd.output_len - sizeof *table) / 4;
    if (!declaration || declaration + 1u >= words) return -1;
    uint32_t id = code[declaration + 1u];
    for (size_t i = 5; i < words;) {
        uint32_t count = code[i] >> 16;
        if (!count || count > words - i) return -1;
        if (count == 4 && (code[i] & 0xffff) == SpvOpDecorate &&
            code[i+1] == id && code[i+2] == SpvDecorationLocation)
            return code[i + 3] < vk.props.limits.maxVertexInputAttributes ? (int)code[i + 3] : -1;
        i += count;
    }
    return -1;
}

/* First-link QA reads actual backend reflection, not a second GLSL archive
 * lookup. Decode bytecode independently; never create a second driver module
 * or count these diagnostic translations as renderer archive loads. */
static void vk_compare_source(d3d_shader *shader, uint32_t bgra,
                              const MOJOSHADER_parseData *base, const vk_spirv_source *actual)
{
    MOJOSHADER_swizzle swizzles[16];
    unsigned count = 0;
    for (int i = 0; bgra && base && i < 16 && i < base->attribute_count; ++i)
        if (bgra & (1u << i))
            swizzles[count++] = (MOJOSHADER_swizzle){base->attributes[i].usage, base->attributes[i].index, {2,1,0,3}};
    const MOJOSHADER_parseData *candidate = MOJOSHADER_parse(MOJOSHADER_PROFILE_SPIRV, "main",
        shader->bytecode, shader->size, swizzles, count, NULL, 0, NULL, NULL, NULL);
    if (candidate && candidate->error_count && strstr(candidate->errors[0].error, "without a CTAB")) {
        uint32_t bytes;
        uint8_t *patched = d3d_shader_synthetic_ctab(shader->bytecode, shader->size, shader->pixel, &bytes);
        MOJOSHADER_freeParseData(candidate);
        candidate = patched ? MOJOSHADER_parse(MOJOSHADER_PROFILE_SPIRV, "main", patched, bytes,
            swizzles, count, NULL, 0, NULL, NULL, NULL) : NULL;
        free(patched);
    }
    int match = candidate && rhi_shader_reflection_equal(&actual->module.pd, candidate);
    if (match) {
        shader_spv_module expected = {.pd = *candidate};
        const SpirvPatchTable *a = spirv_table(&actual->module), *b = spirv_table(&expected);
        const uint32_t *ac = (const uint32_t *)actual->module.pd.output, *bc = (const uint32_t *)candidate->output;
        for (unsigned u = 0; match && u < MOJOSHADER_USAGE_TOTAL; ++u)
            for (unsigned i = 0; match && i < 16; ++i) {
                uint32_t x = a->attrib_offsets[u][i], y = b->attrib_offsets[u][i];
                match = vk_input_location(&actual->module, u, i) == vk_input_location(&expected, u, i) &&
                    ((!x && !y) || (x == 1 && y == 1) || (x > 1 && y > 1 && ac[x] == bc[y]));
            }
    }
    rhi_shader_compare(match);
    MOJOSHADER_freeParseData(candidate);
}

static const d3d_vertex_element *vk_find_element(const d3d_decl *decl, unsigned usage, unsigned index)
{
    if (!decl) return NULL;
    for (int i = 0; i < decl->count; ++i) {
        const d3d_vertex_element *e = &decl->elements[i];
        if ((e->usage == usage || (!usage && e->usage == 9)) && e->usage_index == index &&
            e->type < 17 && e->stream < 16) return e;
    }
    return NULL;
}

static unsigned vk_program_slot(const d3d_shader *v, const d3d_shader *p)
{
    uintptr_t hash = ((uintptr_t)v >> 4) ^ (((uintptr_t)p >> 4) * 251u);
    return (unsigned)hash % (sizeof vk_programs / sizeof vk_programs[0]);
}

static int vk_program_matches(const vk_program *p, const d3d_decl *decl)
{
    for (uint32_t i = 0; i < p->inputs_count; ++i) {
        const vk_vertex_attribute *a = &p->inputs[i];
        const d3d_vertex_element *e = vk_find_element(decl, a->usage, a->index);
        if (a->type != (e ? e->type : 0xff)) return 0;
    }
    return 1;
}

static VkShaderModule vk_shader_module(const MOJOSHADER_parseData *p)
{
    if (__builtin_expect(rhi_trace_enabled, 0)) rhi_shader_count(RHI_SHADER_COMPILES);
    VkShaderModuleCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = (size_t)p->output_len, .pCode = (const uint32_t *)p->output};
    VkShaderModule module = VK_NULL_HANDLE;
    if (vkCreateShaderModule(vk.device, &ci, NULL, &module) != VK_SUCCESS) return VK_NULL_HANDLE;
    return module;
}

static void vk_program_dispose(void *object);

static int vk_program_layout(vk_program *program, const vk_spirv_source source[2])
{
    for (unsigned stage = 0; stage < 2; ++stage) {
        const MOJOSHADER_parseData *p = &source[stage].module.pd;
        if (p->uniform_count > 288 || p->sampler_count > (stage ? 16 : 4)) return 0;
        VkShaderStageFlagBits flags = stage ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
        VkDescriptorSetLayoutBinding samplers[16];
        for (int i = 0; i < p->sampler_count; ++i) {
            const MOJOSHADER_sampler *s = &p->samplers[i];
            if (s->index < 0 || s->index >= (stage ? 16 : 4) || (unsigned)s->type > MOJOSHADER_SAMPLER_VOLUME)
                return 0;
            samplers[i] = (VkDescriptorSetLayoutBinding){s->index, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, flags, NULL};
            program->stage[stage].sampler_mask |= 1u << s->index;
            program->stage[stage].sampler_types |= (unsigned)s->type << (2 * s->index);
        }
        VkDescriptorSetLayoutCreateInfo si = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = p->sampler_count, .pBindings = samplers};
        if (vkCreateDescriptorSetLayout(vk.device, &si, NULL, &program->sets[2 * stage]) != VK_SUCCESS) return 0;
        for (unsigned type = MOJOSHADER_UNIFORM_FLOAT; type <= MOJOSHADER_UNIFORM_BOOL; ++type)
            for (int i = 0; i < p->uniform_count; ++i) {
                const MOJOSHADER_uniform *u = &p->uniforms[i];
                if ((unsigned)u->type != type || u->constant) continue;
                int count = u->array_count ? u->array_count : 1;
                int limit = type == MOJOSHADER_UNIFORM_FLOAT ? (stage ? 224 : 256) : 16;
                if (u->index < 0 || count < 1 || u->index > limit - count) return 0;
                program->stage[stage].uniform[program->stage[stage].uniform_count++] =
                    (vk_uniform_ref){type, count, u->index};
                program->stage[stage].uniform_bytes += (uint32_t)count * 16;
            }
        VkDescriptorSetLayoutBinding uniform = {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1, flags, NULL};
        if (program->stage[stage].uniform_bytes) {
            program->stage[stage].uniform_data = calloc(1, program->stage[stage].uniform_bytes);
            if (!program->stage[stage].uniform_data) return 0;
        }
        si.bindingCount = program->stage[stage].uniform_bytes ? 1 : 0;
        si.pBindings = &uniform;
        if (vkCreateDescriptorSetLayout(vk.device, &si, NULL, &program->sets[2 * stage + 1]) != VK_SUCCESS) return 0;
    }
    VkPipelineLayoutCreateInfo ci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 4, .pSetLayouts = program->sets};
    return vkCreatePipelineLayout(vk.device, &ci, NULL, &program->layout) == VK_SUCCESS;
}

static vk_program *vk_program_link(d3d_shader *vs, d3d_shader *ps, const d3d_decl *decl)
{
    if (!vs || !ps) return NULL;
    unsigned slot = vk_program_slot(vs, ps);
    for (vk_program *p = vk_programs[slot]; p; p = p->next)
        if (p->vs == vs && p->ps == ps && vk_program_matches(p, decl)) return p;
    vk_spirv_source source[2] = {0};
    if (!vk_load_source(vs, 0, NULL, &source[0]) || !vk_load_source(ps, 0, NULL, &source[1])) goto failed;
    vk_program *p = calloc(1, sizeof *p);
    if (!p) goto failed;
    p->vs = vs;
    p->ps = ps;
    uint32_t bgra = 0;
    MOJOSHADER_vertexAttribute types[32];
    const MOJOSHADER_parseData *v = &source[0].module.pd;
    if (v->attribute_count > 32) goto invalid;
    for (int i = 0; i < v->attribute_count; ++i) {
        const MOJOSHADER_attribute *a = &v->attributes[i];
        int location = vk_input_location(&source[0].module, a->usage, a->index);
        if (location < 0) goto invalid;
        const d3d_vertex_element *e = vk_find_element(decl, a->usage, a->index);
        unsigned type = e ? e->type : 0xff;
        p->inputs[p->inputs_count++] = (vk_vertex_attribute){a->usage, a->index, location, type};
        if (type == 4 && i < 16) bgra |= 1u << i;
        int integer = type == 13 ? MOJOSHADER_VERTEXELEMENTFORMAT_BYTE4 : type;
        types[i] = (MOJOSHADER_vertexAttribute){a->usage, integer, a->index};
    }
    if (bgra) {
        vk_spirv_source variant = {0};
        if (!vk_load_source(vs, bgra, v, &variant)) goto invalid;
        vk_free_source(&source[0]);
        source[0] = variant;
        source[0].module.pd.outputs = source[0].module.outputs;
    }
    if (!link_spirv(&source[0].module, &source[1].module, types, p->inputs_count)) goto invalid;
    p->modules[0] = vk_shader_module(&source[0].module.pd);
    p->modules[1] = vk_shader_module(&source[1].module.pd);
    if (!p->modules[0] || !p->modules[1] || !vk_program_layout(p, source)) goto invalid;
    vk_free_source(&source[0]);
    vk_free_source(&source[1]);
    p->next = vk_programs[slot];
    vk_programs[slot] = p;
    return p;
invalid:
    vk_program_dispose(p);
failed:
    vk_free_source(&source[0]);
    vk_free_source(&source[1]);
    return NULL;
}

static vk_program *vk_program_for_resources(const RhiVkResources *v)
{
    const d3d_decl *decl = v->state->decl;
    d3d_shader *vs = v->state->vs;
    for (int i = 0; decl && i < decl->count; ++i)
        if (decl->elements[i].usage == 9 && decl->elements[i].usage_index == 0) {
            vs = &vk_screen_vertex;
            break;
        }
    return vk_program_link(vs, v->state->ps, decl);
}
