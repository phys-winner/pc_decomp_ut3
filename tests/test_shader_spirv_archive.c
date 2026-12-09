#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mojoshader.h"
#include "../android/host/shader_spirv.inc"

static void check(int condition, const char *what)
{
    if (!condition) {
        fprintf(stderr, "FAIL %s\n", what);
        exit(1);
    }
}

static const MOJOSHADER_parseData *module(const void *bytecode, unsigned size)
{
    const MOJOSHADER_parseData *p = MOJOSHADER_parse(MOJOSHADER_PROFILE_SPIRV, "main",
        bytecode, size, NULL, 0, NULL, 0, NULL, NULL, NULL);
    if (p->error_count) fprintf(stderr, "%s\n", p->errors[0].error);
    check(!p->error_count, "generate SPIR-V");
    return p;
}

static const MOJOSHADER_parseData *assemble_vertex(const char *text)
{
    const MOJOSHADER_parseData *bc = MOJOSHADER_assemble("fixture.asm", text, (unsigned)strlen(text),
        NULL, 0, NULL, 0, NULL, 0, NULL, NULL, NULL, NULL, NULL);
    if (bc->error_count) fprintf(stderr, "%s\n", bc->errors[0].error);
    check(!bc->error_count, "assemble SM3");
    const MOJOSHADER_parseData *p = module(bc->output, bc->output_len);
    MOJOSHADER_freeParseData(bc);
    return p;
}

int main(int argc, char **argv)
{
    check(argc == 3, "two output paths");
    const MOJOSHADER_parseData *v = assemble_vertex(
        "vs_3_0\ndcl_position0 v0\ndcl_texcoord0 v1\ndcl_position0 o0\ndcl_texcoord0 o1\nmov o0, v0\nmov o1, v1\n");
    /* ps_3_0; dcl_texcoord0 v0; mov oC0,v0. MojoShader's assembler zeroes
     * the semantic field of all pixel-stage declarations. */
    const uint32_t fragment[] = {0xffff0300, 0x0200001f, 0x80000005, 0x900f0000,
                                 0x02000001, 0x800f0800, 0x90e40000, 0xffff};
    const MOJOSHADER_parseData *p = module(fragment, sizeof fragment);
    check(p->attribute_count == 1 && p->attributes[0].usage == MOJOSHADER_USAGE_TEXCOORD,
          "fragment input matches vertex output");
    uint32_t vs_bytes, ps_bytes;
    uint32_t *vs = pack_spirv(v, &vs_bytes), *ps = pack_spirv(p, &ps_bytes);
    shader_spv_module vm = {*v}, pm = {*p};
    check(vs && ps, "archive serialization");
    check(!unpack_spirv(vs, vs_bytes - 4, &vm), "truncated archive payload");
    check(!unpack_spirv(ps, ps_bytes, &vm), "shader stage mismatch");
    check(unpack_spirv(vs, vs_bytes, &vm) && unpack_spirv(ps, ps_bytes, &pm), "archive rehydration");
    MOJOSHADER_vertexAttribute input[] = {
        {MOJOSHADER_USAGE_POSITION, MOJOSHADER_VERTEXELEMENTFORMAT_VECTOR4, 0},
        {MOJOSHADER_USAGE_TEXCOORD, MOJOSHADER_VERTEXELEMENTFORMAT_BYTE4, 0},
    };
    int strip = MOJOSHADER_linkSPIRVShaders(v, p, input, 2);
    check(link_spirv(&vm, &pm, input, 2), "link stage pair with integer input");
    check(strip > 0 && vm.pd.output_len == v->output_len - strip && pm.pd.output_len == p->output_len - strip,
          "strip the patch table");
    check(!memcmp(vm.pd.output, v->output, vm.pd.output_len) &&
          !memcmp(pm.pd.output, p->output, pm.pd.output_len), "identical live and archived linkage");
    const MOJOSHADER_parseData *parts[] = {&vm.pd, &pm.pd};
    for (unsigned i = 0; i < 2; ++i) {
        FILE *f = fopen(argv[i + 1], "wb");
        check(f && fwrite(parts[i]->output, 1, parts[i]->output_len, f) == parts[i]->output_len &&
              !fclose(f), "save linked module for spirv-val");
    }
    free(vm.allocation);
    free(pm.allocation);
    free(vs);
    free(ps);
    MOJOSHADER_freeParseData(v);
    MOJOSHADER_freeParseData(p);
    puts("PASS pointer-free SPIR-V archive, validation and integer input linkage");
    return 0;
}
