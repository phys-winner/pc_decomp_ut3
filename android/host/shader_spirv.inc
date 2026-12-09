/* MojoShader's patch table owns process pointers. Store offsets and fixups in
 * the archive and rebuild the table against a writable copy of the module. */
#define __MOJOSHADER_INTERNAL__
#include "mojoshader_internal.h"
#undef __MOJOSHADER_INTERNAL__
#include "spirv/spirv.h"

enum { UT3_SPV_SEMANTICS = MOJOSHADER_USAGE_TOTAL * 16, UT3_SPV_OUTPUTS = 32 };
typedef struct {
    uint32_t words, stage, semantics, outputs;
    uint32_t point_var, point_load, pvec2i, vec2, pvec4i;
    uint32_t vec4, ivec4, uvec4, pvec4, pivec4, puvec4;
} shader_spv_header;
typedef struct { uint32_t semantic, varying, input_type, loads; } shader_spv_semantic;

static uint32_t *pack_spirv(const MOJOSHADER_parseData *p, uint32_t *bytes)
{
    if (!p || p->error_count || p->output_len < (int)sizeof(SpirvPatchTable) + 20 ||
        p->output_count < 0 || p->output_count > UT3_SPV_OUTPUTS) return NULL;
    size_t code_bytes = p->output_len - sizeof(SpirvPatchTable);
    if (code_bytes & 3) return NULL;
    SpirvPatchTable table;
    memcpy(&table, p->output + code_bytes, sizeof table);
    shader_spv_header h = {
        code_bytes / 4, p->shader_type, 0, p->output_count,
        table.pointcoord_var_offset, table.pointcoord_load_offset, table.tid_pvec2i, table.tid_vec2, table.tid_pvec4i,
        table.tid_vec4, table.tid_ivec4, table.tid_uvec4, table.tid_vec4_p, table.tid_ivec4_p, table.tid_uvec4_p
    };
    uint64_t size = sizeof h + code_bytes + h.outputs * sizeof(uint32_t);
    for (unsigned u = 0; u < MOJOSHADER_USAGE_TOTAL; ++u)
        for (unsigned i = 0; i < 16; ++i) {
            uint32_t loads = table.attrib_type_load_offsets[u][i].num_loads;
            if (table.attrib_offsets[u][i] || table.attrib_type_offsets[u][i] || loads) {
                ++h.semantics;
                size += sizeof(shader_spv_semantic) + 2ull * loads * sizeof(uint32_t);
            }
        }
    if (size > UINT32_MAX) return NULL;
    uint32_t *stored = malloc((size_t)size);
    if (!stored) return NULL;
    memcpy(stored, &h, sizeof h);
    uint32_t *out = stored + sizeof h / 4;
    memcpy(out, p->output, code_bytes);
    out += h.words;
    for (unsigned i = 0; i < h.outputs; ++i) {
        const MOJOSHADER_attribute *a = &p->outputs[i];
        if ((unsigned)a->usage >= MOJOSHADER_USAGE_TOTAL || (unsigned)a->index >= 16) {
            free(stored);
            return NULL;
        }
        *out++ = a->usage * 16u + a->index;
    }
    for (unsigned u = 0; u < MOJOSHADER_USAGE_TOTAL; ++u)
        for (unsigned i = 0; i < 16; ++i) {
            uint32_t loads = table.attrib_type_load_offsets[u][i].num_loads;
            shader_spv_semantic a = {u * 16 + i, table.attrib_offsets[u][i], table.attrib_type_offsets[u][i], loads};
            if (!a.varying && !a.input_type && !loads) continue;
            if (a.varying && p->shader_type == MOJOSHADER_TYPE_VERTEX && u == MOJOSHADER_USAGE_POINTSIZE && !i)
                a.varying = 1;
            memcpy(out, &a, sizeof a);
            out += sizeof a / 4;
            if (loads) {
                memcpy(out, table.attrib_type_load_offsets[u][i].load_types, loads * sizeof *out);
                memcpy(out + loads, table.attrib_type_load_offsets[u][i].load_opcodes, loads * sizeof *out);
                out += 2u * loads;
            }
        }
    *bytes = (uint32_t)size;
    return stored;
}

typedef struct {
    MOJOSHADER_parseData pd;
    MOJOSHADER_attribute outputs[UT3_SPV_OUTPUTS];
    void *allocation;
} shader_spv_module;

static int spirv_offset(uint32_t at, uint32_t words) { return at >= 5 && at < words; }

static int unpack_spirv(const void *source, size_t bytes, shader_spv_module *m)
{
    shader_spv_header h;
    if (!source || bytes < sizeof h || (bytes & 3u) || ((uintptr_t)source & 3u)) return 0;
    memcpy(&h, source, sizeof h);
    if (h.stage != (uint32_t)m->pd.shader_type || h.words < 5 ||
        h.words > (INT32_MAX - sizeof(SpirvPatchTable)) / 4 || h.outputs > UT3_SPV_OUTPUTS ||
        h.semantics > UT3_SPV_SEMANTICS || (uint64_t)h.words + h.outputs > (bytes - sizeof h) / 4) return 0;
    const uint32_t *code = (const uint32_t *)source + sizeof h / 4;
    const uint32_t *at = code + h.words, *end = (const uint32_t *)source + bytes / 4;
    if (code[0] != SpvMagicNumber || code[4] ||
        (h.point_var && (!spirv_offset(h.point_var, h.words - 1) ||
                        (code[h.point_var] & 0xffffu) != SpvOpVariable)) ||
        (h.point_load && (!spirv_offset(h.point_load, h.words - 1) ||
                         (code[h.point_load] & 0xffffu) != SpvOpLoad)) ||
        h.pvec2i >= code[3] || h.vec2 >= code[3] || h.pvec4i >= code[3] ||
        h.vec4 >= code[3] || h.ivec4 >= code[3] || h.uvec4 >= code[3] ||
        h.pvec4 >= code[3] || h.pivec4 >= code[3] || h.puvec4 >= code[3]) return 0;
    for (unsigned i = 0; i < h.outputs; ++i) {
        uint32_t key = *at++;
        if (key >= UT3_SPV_SEMANTICS) return 0;
        m->outputs[i] = (MOJOSHADER_attribute){key / 16, key % 16, NULL};
    }
    SpirvPatchTable table = {0};
    table.pointcoord_var_offset = h.point_var;
    table.pointcoord_load_offset = h.point_load;
    table.tid_pvec2i = h.pvec2i;
    table.tid_vec2 = h.vec2;
    table.tid_pvec4i = h.pvec4i;
    table.tid_vec4 = h.vec4;
    table.tid_ivec4 = h.ivec4;
    table.tid_uvec4 = h.uvec4;
    table.tid_vec4_p = h.pvec4;
    table.tid_ivec4_p = h.pivec4;
    table.tid_uvec4_p = h.puvec4;
    for (unsigned i = 0, last = 0; i < h.semantics; ++i) {
        shader_spv_semantic p;
        if ((size_t)(end - at) < sizeof p / 4) return 0;
        memcpy(&p, at, sizeof p);
        at += sizeof p / 4;
        if (p.semantic >= UT3_SPV_SEMANTICS || (i && p.semantic <= last) ||
            p.loads > (size_t)(end - at) / 2) return 0;
        last = p.semantic;
        unsigned u = p.semantic / 16, ix = p.semantic % 16;
        int point_size = h.stage == MOJOSHADER_TYPE_VERTEX && u == MOJOSHADER_USAGE_POINTSIZE && ix == 0;
        if (p.varying && !(p.varying == 1 && point_size) &&
            (!spirv_offset(p.varying, h.words) || code[p.varying - 1] != SpvDecorationLocation)) return 0;
        if ((p.loads && !p.input_type) ||
            (p.input_type && (!spirv_offset(p.input_type, h.words) || !(h.vec4 && h.pvec4)))) return 0;
        for (unsigned j = 0; j < p.loads; ++j)
            if (!spirv_offset(at[j], h.words) || !spirv_offset(at[p.loads + j], h.words)) return 0;
        table.attrib_offsets[u][ix] = p.varying;
        table.attrib_type_offsets[u][ix] = p.input_type;
        table.attrib_type_load_offsets[u][ix].num_loads = p.loads;
        table.attrib_type_load_offsets[u][ix].load_types = (uint32_t *)at;
        table.attrib_type_load_offsets[u][ix].load_opcodes = (uint32_t *)(at + p.loads);
        at += 2u * p.loads;
    }
    if (at != end) return 0;
    size_t code_bytes = h.words * sizeof *code;
    size_t total = code_bytes + sizeof table;
    uint8_t *allocation = malloc(total + 4);
    if (!allocation) return 0;
    /* The code needs four-byte alignment, the reconstructed table needs eight. */
    uint8_t *buffer = allocation + (code_bytes & 4u);
    memcpy(buffer, code, code_bytes);
    memcpy(buffer + code_bytes, &table, sizeof table);
    m->allocation = allocation;
    m->pd.output = (const char *)buffer;
    m->pd.output_len = (int)total;
    m->pd.output_count = h.outputs;
    m->pd.outputs = m->outputs;
    return 1;
}

static const SpirvPatchTable *spirv_table(const shader_spv_module *m)
{
    return (const SpirvPatchTable *)(m->pd.output + m->pd.output_len - sizeof(SpirvPatchTable));
}

static int link_spirv(shader_spv_module *v, shader_spv_module *p,
                      const MOJOSHADER_vertexAttribute *inputs, int count)
{
    if (!v->allocation || !p->allocation || p->pd.attribute_count > 32 || count < 0 || count > 32) return 0;
    const SpirvPatchTable *vt = spirv_table(v), *pt = spirv_table(p);
    for (int i = 0; i < p->pd.attribute_count; ++i) {
        const MOJOSHADER_attribute *a = &p->pd.attributes[i];
        if (a->usage == MOJOSHADER_USAGE_UNKNOWN || a->usage == MOJOSHADER_USAGE_DEPTH) continue;
        if ((unsigned)a->usage >= MOJOSHADER_USAGE_TOTAL || (unsigned)a->index >= 16 ||
            !pt->attrib_offsets[a->usage][a->index] || vt->attrib_offsets[a->usage][a->index] == 1) return 0;
    }
    for (int i = 0; i < v->pd.output_count; ++i) {
        const MOJOSHADER_attribute *a = &v->pd.outputs[i];
        if (!a->index && (a->usage == MOJOSHADER_USAGE_POSITION || a->usage == MOJOSHADER_USAGE_POINTSIZE)) continue;
        if (!vt->attrib_offsets[a->usage][a->index]) return 0;
    }
    if (pt->attrib_offsets[MOJOSHADER_USAGE_TEXCOORD][0] &&
        !(pt->pointcoord_var_offset && pt->pointcoord_load_offset && pt->tid_pvec2i && pt->tid_vec2 &&
          pt->tid_pvec4i && pt->tid_vec4)) return 0;
    for (int i = 0; i < count; ++i)
        if ((unsigned)inputs[i].usage >= MOJOSHADER_USAGE_TOTAL || (unsigned)inputs[i].usageIndex >= 16) return 0;
    int strip = MOJOSHADER_linkSPIRVShaders(&v->pd, &p->pd, inputs, count);
    if (strip != (int)sizeof(SpirvPatchTable)) return 0;
    v->pd.output_len -= strip;
    p->pd.output_len -= strip;
    return 1;
}
