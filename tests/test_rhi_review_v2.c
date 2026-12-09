/* Test production code extracted by test_rhi_review_v2.py. */
#include "rhi_constants.inc"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

int rhi_trace_enabled = 1;
typedef unsigned GLuint;
typedef int GLint;
typedef struct { int unused; } d3d_shader;
enum { MOJOSHADER_UNIFORM_FLOAT, MOJOSHADER_UNIFORM_INT, MOJOSHADER_UNIFORM_BOOL };
typedef struct { int type, index, array_count, constant; } MOJOSHADER_uniform;
typedef struct { int uniform_count; MOJOSHADER_uniform *uniforms; } MOJOSHADER_parseData;
/* PRODUCTION_MAP */

typedef struct { union { RhiConstantData constants; struct {
    float vs_f[256][4]; int32_t vs_i[16][4], vs_b[16];
    float ps_f[224][4]; int32_t ps_i[16][4], ps_b[16];
}; }; } d3d_state;
typedef struct {
    d3d_state state;
    uint8_t rec_vs_f[256], rec_ps_f[224], rec_vs_i[16], rec_ps_i[16], rec_vs_b[16], rec_ps_b[16];
} d3d_stateblock;
typedef struct d3d_device {
    d3d_state st;
    d3d_stateblock *recording;
    RhiConstants *constants;
    int constants_dirty;
} d3d_device;
static d3d_device *g_d3d_device;
static uint32_t memory[4096], args[5];
#define GPTR(a) ((uint8_t *)memory + (a))
#define MEM16(a) (*(uint16_t *)GPTR(a))
#define MEM32(a) (*(uint32_t *)GPTR(a))
#define ARG(i) args[i]
#define DEV g_d3d_device
#define D3D_OK 0
#define D3DERR_INVALIDCALL 0x8876086cu
#define COM_METHOD(c, n, a) static uint32_t c##_##n(void)
#define D3DX_LOG(...) ((void)0)
/* PRODUCTION_SETTER */

static void apply(d3d_device *d, d3d_stateblock *sb)
{
    d3d_state *s = &sb->state;
#define FOR_FLAGS(i, f, n) for (int i = 0; i < (n); ++i) if ((f)[i])
    /* PRODUCTION_APPLY */
    (void)constants;
}
typedef struct { unsigned pixel, blob; int count; } ctable_t;
static ctable_t table;
#define CT (&table)
static uint32_t ct_info(ctable_t *t, int i) { (void)t; (void)i; return 64; }
static uint32_t ct_type(ctable_t *t, int i) { (void)t; (void)i; return 128; }
static int ct_handle_index(ctable_t *t, uint32_t h) { (void)t; return h == 1 ? 0 : -1; }
/* PRODUCTION_D3DX */

static void test_map(void)
{
    MOJOSHADER_uniform uniforms[289];
    for (unsigned stage = 0; stage < 2; ++stage) {
        program_t p = {0};
        unsigned floats = stage ? 224 : 256, total = floats + 32;
        for (unsigned k = 0; k < total; ++k)
            uniforms[k] = (MOJOSHADER_uniform){k < floats ? 0 : k < floats + 16 ? 1 : 2,
                k < floats ? k : (k - floats) % 16, 0, 0};
        MOJOSHADER_parseData pd = {(int)total, uniforms};
        umap_t *map = stage ? p.ps_map : p.vs_map;
        unsigned capacity = stage ? sizeof p.ps_map / sizeof *map : sizeof p.vs_map / sizeof *map;
        int n, f, i, b;
        assert(build_map(&pd, stage, map, capacity, &n, &f, &i, &b));
        assert(n == (int)total && f == (int)floats && i == 16 && b == 16);
        assert(map[floats].type == 1 && map[total - 1].type == 2 && map[total - 1].index == 15);
        /* Building the adjacent PS map cannot corrupt the VS's 257th entry. */
        if (!stage) {
            MOJOSHADER_parseData pixel = {1, uniforms};
            assert(build_map(&pixel, 1, p.ps_map, 256, &n, &f, &i, &b));
            assert(p.vs_map[256].type == 1 && p.vs_map[256].index == 0);
        }
        uniforms[total] = (MOJOSHADER_uniform){2, 0, 0, 0};
        pd.uniform_count++;
        assert(!build_map(&pd, stage, map, capacity, &n, &f, &i, &b));
        pd.uniform_count = 1;
        const MOJOSHADER_uniform invalid[] = {{3, 0, 1, 0}, {-1, 0, 1, 0},
            {0, -1, 1, 0}, {0, (int)floats, 1, 0}, {0, 0, -1, 0},
            {0, 0, INT_MAX, 0}, {1, 15, 2, 0}, {2, 16, 1, 0}};
        for (unsigned k = 0; k < sizeof invalid / sizeof *invalid; ++k) {
            uniforms[0] = invalid[k];
            assert(!build_map(&pd, stage, map, capacity, &n, &f, &i, &b));
        }
        uniforms[0] = (MOJOSHADER_uniform){0, 0, (int)floats, 0};
        uniforms[1] = (MOJOSHADER_uniform){0, 0, 1, 0};
        pd.uniform_count = 2;
        assert(!build_map(&pd, stage, map, capacity, &n, &f, &i, &b));
        assert(!build_map(&pd, stage, map, 0, &n, &f, &i, &b));
    }
}
static void test_recording(void)
{
    d3d_device d = {0};
    d3d_stateblock sb = {0};
    d.constants = rhi_context_constants(&d, &d.st.constants);
    g_d3d_device = &d;
    float f[4] = {1, 2, 3, 4};
    int32_t ints[4] = {16777217, INT32_MAX, INT32_MIN, -16777217}, boolean = -7;
    RhiConstantCounters before, after;
    rhi_constants_counters(&before);
    d.recording = &sb;
    for (table.pixel = 0; table.pixel < 2; ++table.pixel) {
        write_f(&table, 3, f, 1); write_i(&table, 4, ints, 1); write_b(&table, 5, &boolean, 1);
    }
    RhiConstantData zero = {0};
    assert(!memcmp(&d.st.constants, &zero, sizeof zero));
    assert(!rhi_constants_pending(d.constants));
    assert(sb.rec_vs_f[3] && sb.rec_ps_f[3] && sb.rec_vs_i[4] && sb.rec_ps_i[4]);
    assert(sb.rec_vs_b[5] && sb.rec_ps_b[5]);
    rhi_constants_counters(&after);
    assert(after.set_calls - before.set_calls == 6 && after.bytes_set - before.bytes_set == 72);
    assert(after.bytes_changed == before.bytes_changed);
    d.recording = NULL;
    /* Intervening COM calls change live bytes, then Apply restores all banks. */
    memcpy(GPTR(1024), ints, sizeof ints);
    assert(!api_set_vs_constants(&d, 3, 1024, 1));
    assert(!api_set_ps_constants(&d, 3, 1024, 1));
    d.constants_dirty = 0;
    uint64_t unchanged = d.constants->generation;
    assert(!api_set_vs_constants(&d, 3, 1024, 1));
    assert(!api_set_ps_constants(&d, 3, 1024, 1));
    assert(!d.constants_dirty && d.constants->generation == unchanged);
    memset(GPTR(1024), 0x5a, 16);
    args[1] = 4; args[2] = 1024; args[3] = 1;
    assert(!dev_SetVertexShaderConstantI() && !dev_SetPixelShaderConstantI());
    args[1] = 5;
    assert(!dev_SetVertexShaderConstantB() && !dev_SetPixelShaderConstantB());
    rhi_constants_counters(&before);
    apply(&d, &sb);
    assert(!memcmp(&d.st.constants, &sb.state.constants, sizeof zero));
    rhi_constants_counters(&after);
    assert(after.set_calls == before.set_calls && after.bytes_set == before.bytes_set);
    assert(after.bytes_changed - before.bytes_changed == 72);
    before = after;
    /* ALL block, as used by postfx: equal Apply must report no fake setters. */
    memset(sb.rec_vs_f, 1, sizeof sb.rec_vs_f); memset(sb.rec_ps_f, 1, sizeof sb.rec_ps_f);
    memset(sb.rec_vs_i, 1, sizeof sb.rec_vs_i); memset(sb.rec_ps_i, 1, sizeof sb.rec_ps_i);
    memset(sb.rec_vs_b, 1, sizeof sb.rec_vs_b); memset(sb.rec_ps_b, 1, sizeof sb.rec_ps_b);
    apply(&d, &sb);
    rhi_constants_counters(&after);
    assert(!memcmp(&before, &after, sizeof before));
    rhi_context_forget(&d);
}
static void test_integer_packing(void)
{
    d3d_device d = {0};
    d.constants = rhi_context_constants(&d, &d.st.constants);
    g_d3d_device = &d;
    MEM16(68) = 1; MEM16(70) = 2; MEM16(72) = 1; /* INT4, register 2, one register */
    MEM16(128) = 0; MEM16(132) = 1; MEM16(134) = 1; MEM16(136) = 1;
    args[2] = 1;
    const int32_t values[] = {16777217, -16777217, INT32_MAX, INT32_MIN};
    for (table.pixel = 0; table.pixel < 2; ++table.pixel) {
        int32_t (*live)[4] = table.pixel ? d.st.ps_i : d.st.vs_i;
        for (unsigned k = 0; k < 4; ++k) {
            args[3] = (uint32_t)values[k];
            assert(!ct_SetInt() && live[2][0] == values[k]);
        }
        /* Vector padding and scalar arrays use CTAB register layout. */
        MEM16(128) = 1; MEM16(134) = 4;
        memcpy(GPTR(1024), values, sizeof values);
        args[3] = 1024; args[4] = 4;
        assert(!ct_SetIntArray() && !memcmp(live[2], values, sizeof values));
        MEM16(128) = 0; MEM16(134) = 1; MEM16(136) = 4; MEM16(72) = 4;
        assert(!ct_SetIntArray());
        for (unsigned k = 0; k < 4; ++k)
            assert(live[2 + k][0] == values[k] && !live[2 + k][1] && !live[2 + k][2] && !live[2 + k][3]);
        MEM16(136) = 1; MEM16(72) = 1;
    }
    rhi_context_forget(&d);
}
int main(void)
{
    test_map(); test_recording(); test_integer_packing();
    puts("V2 map bounds, recording, int32 precision and Apply accounting: PASS");
    return 0;
}
