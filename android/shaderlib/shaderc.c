/* PC-side translation of local SM3 bytecode using the Android GLSL path. */
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mojoshader.h"
#include "../host/shader_archive.inc"
#include "../host/shader_glsl.inc"
#include "../host/shader_spirv.inc"

extern const uint64_t d3d_shipped_pairs[][3];
extern const uint32_t d3d_shipped_pair_count;

static int write_one(FILE *out, const void *data, size_t bytes)
{
    return fwrite(data, 1, bytes, out) == bytes;
}

static int binding_name(char name[UT3_ARCHIVE_NAME], const char *source)
{
    if (!source) return 1;
    size_t size = strlen(source) + 1;
    if (size > UT3_ARCHIVE_NAME) return 0;
    memcpy(name, source, size);
    return 1;
}

static int write_record(FILE *out, const MOJOSHADER_parseData *p, const void *source, uint32_t bytes)
{
    shader_archive_record rec = {bytes, p->uniform_count, p->constant_count, p->sampler_count,
                                 p->attribute_count, p->instruction_count};
    if (!write_one(out, &rec, sizeof rec)) return 0;
    for (int i = 0; i < p->uniform_count; ++i) {
        const MOJOSHADER_uniform *u = &p->uniforms[i];
        shader_archive_uniform row = {u->type, u->index, u->array_count, u->constant, {0}};
        if (!binding_name(row.name, u->name) || !write_one(out, &row, sizeof row)) return 0;
    }
    for (int i = 0; i < p->constant_count; ++i) {
        const MOJOSHADER_constant *c = &p->constants[i];
        shader_archive_constant row = {c->type, c->index, {0}};
        memcpy(row.value, &c->value, sizeof row.value);
        if (!write_one(out, &row, sizeof row)) return 0;
    }
    for (int i = 0; i < p->sampler_count; ++i) {
        const MOJOSHADER_sampler *s = &p->samplers[i];
        shader_archive_binding row = {s->type, s->index, {0}};
        if (s->texbem || !binding_name(row.name, s->name) || !write_one(out, &row, sizeof row)) return 0;
    }
    for (int i = 0; i < p->attribute_count; ++i) {
        const MOJOSHADER_attribute *a = &p->attributes[i];
        shader_archive_binding row = {a->usage, a->index, {0}};
        if (!binding_name(row.name, a->name) || !write_one(out, &row, sizeof row)) return 0;
    }
    return write_one(out, source, bytes);
}

static int translate(FILE *out, shader_archive_entry *entry, const char *profile, const uint8_t *code,
                     uint32_t size, int pixel, uint64_t hash, uint32_t mask, const MOJOSHADER_parseData *original)
{
    unsigned count = 0;
    MOJOSHADER_swizzle swizzles[16];
    for (int i = 0; mask && i < original->attribute_count && i < 16; ++i)
        if (mask & (1u << i))
            swizzles[count++] = (MOJOSHADER_swizzle){original->attributes[i].usage, original->attributes[i].index, {2, 1, 0, 3}};
    const MOJOSHADER_parseData *p = original;
    if (!p || mask) p = MOJOSHADER_parse(profile, "main", code, size, swizzles, count, NULL, 0, NULL, NULL, NULL);
    int ok = 0;
    if (p && !p->error_count) {
        void *translated;
        uint32_t bytes = 0;
        if (!strcmp(profile, MOJOSHADER_PROFILE_GLSLES3)) {
            translated = patch_source(p->output, pixel);
            if (translated) bytes = (uint32_t)strlen(translated) + 1;
        } else {
            translated = pack_spirv(p, &bytes);
        }
        long at = ftell(out);
        if (translated && at >= 0 && write_one(out, "\0\0\0", (4 - ((unsigned long)at & 3)) & 3)) {
            at = ftell(out);
            if (at >= 0 && write_record(out, p, translated, bytes)) {
                long end = ftell(out);
                if (end > at) {
                    *entry = (shader_archive_entry){hash, size, mask, (uint32_t)at, (uint32_t)(end - at)};
                    ok = 1;
                }
            }
        }
        free(translated);
    } else {
        fprintf(stderr, "SM3 %016llx/%u: %s\n", (unsigned long long)hash, mask,
                p && p->error_count ? p->errors[0].error : "parser allocation failed");
    }
    if (p != original) MOJOSHADER_freeParseData(p);
    return ok;
}

static int build(FILE *input, FILE *output, int spirv)
{
    uint32_t count;
    if (fread(&count, sizeof count, 1, input) != 1 || !count || count > 1000000) return 0;
    uint32_t capacity = count + d3d_shipped_pair_count;
    shader_archive_entry *index = calloc(capacity, sizeof *index);
    if (!index) return 0;
    shader_archive_header header = {{0}, 0, 0};
    memcpy(header.magic, spirv ? UT3_SPIRV_ARCHIVE : UT3_GLSL_ARCHIVE, sizeof header.magic);
    const char *profile = spirv ? MOJOSHADER_PROFILE_SPIRV : MOJOSHADER_PROFILE_GLSLES3;
    int ok = fseek(output, (long)(sizeof header + capacity * sizeof *index), SEEK_SET) == 0;
    for (uint32_t i = 0; ok && i < count; ++i) {
        uint32_t n;
        if (fread(&n, sizeof n, 1, input) != 1 || n < 12 || n > 4 * 1024 * 1024 || (n & 3)) { ok = 0; break; }
        uint8_t *code = malloc(n);
        if (!code || fread(code, 1, n, input) != n || code[0] || code[1] != 3 || code[3] != 255 ||
            (code[2] != 254 && code[2] != 255)) { free(code); ok = 0; break; }
        int pixel = code[2] == 255;
        uint64_t hash = shader_code_hash(code, n);
        const MOJOSHADER_parseData *p = MOJOSHADER_parse(profile, "main", code, n, NULL, 0, NULL, 0, NULL, NULL, NULL);
        ok = translate(output, &index[header.count++], profile, code, n, pixel, hash, 0, p);
        if (ok && !pixel) {
            uint32_t used[32], used_count = 0;
            for (uint32_t pair = 0; ok && pair < d3d_shipped_pair_count; ++pair) {
                if (d3d_shipped_pairs[pair][0] != hash) continue;
                uint32_t mask = (uint32_t)(d3d_shipped_pairs[pair][2] >> 8);
                if (!mask) continue;
                int present = 0;
                for (uint32_t k = 0; k < used_count; ++k) if (used[k] == mask) present = 1;
                if (present) continue;
                if (used_count == sizeof used / sizeof *used || header.count >= capacity) { ok = 0; break; }
                used[used_count++] = mask;
                ok = translate(output, &index[header.count++], profile, code, n, pixel, hash, mask, p);
            }
        }
        MOJOSHADER_freeParseData(p);
        free(code);
    }
    if (ok) ok = fgetc(input) == EOF && !ferror(input);
    if (ok) {
        qsort(index, header.count, sizeof *index, shader_archive_compare);
        for (uint32_t i = 1; ok && i < header.count; ++i)
            ok = shader_archive_compare(&index[i - 1], &index[i]) < 0;
    }
    if (ok) ok = fseek(output, 0, SEEK_SET) == 0 && write_one(output, &header, sizeof header) &&
                 write_one(output, index, header.count * sizeof *index);
    if (ok) printf("%u SM3 shaders, %u entries including input variants\n", count, header.count);
    free(index);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc != 4 || (strcmp(argv[1], "gles") && strcmp(argv[1], "spirv"))) {
        fputs("usage: ut3-shaderc gles|spirv <SM3 corpus> <archive>\n", stderr);
        return 2;
    }
    FILE *input = fopen(argv[2], "rb");
    if (!input) { perror(argv[2]); return 1; }
    FILE *output = fopen(argv[3], "wb");
    if (!output) { perror(argv[3]); fclose(input); return 1; }
    int ok = build(input, output, !strcmp(argv[1], "spirv"));
    if (fclose(output)) ok = 0;
    fclose(input);
    if (!ok) {
        fputs("Failed to build a complete shader archive\n", stderr);
        remove(argv[3]);
    }
    return ok ? 0 : 1;
}
