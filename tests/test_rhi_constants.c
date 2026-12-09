/* Real tracking/queue/upload functions are inserted by test_rhi_constants.py. */
#include "rhi_constants.inc"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
int rhi_trace_enabled;
typedef int d3d_surface;
typedef struct {
    uint32_t other[32];
    union { RhiConstantData constants; struct {
        float vs_f[256][4]; int32_t vs_i[16][4], vs_b[16];
        float ps_f[224][4]; int32_t ps_i[16][4], ps_b[16];
    }; };
    uint32_t viewport[4];
    void *textures[20]; uint32_t ss[20][14];
} d3d_state;
typedef struct {
    d3d_state st;
    RhiConstants *constants;
    d3d_surface *rt[4], *ds, *backbuffer;
    uint32_t pp[14], frame;
    int fbo_dirty;
} d3d_device;
#define D3D_RT_STATE_PIECES ((uint32_t)((sizeof(d3d_state) + 63u) / 64u))
#define D3D_RT_DIRTY_WORDS ((D3D_RT_STATE_PIECES + 31u) / 32u)
typedef void (*d3d_rt_fn)(void *);
static struct { d3d_rt_fn fn; void *data; uint32_t size; } records[64];
static unsigned record_count, inline_mode, state_check = 1;
static void *d3d_rt_begin(d3d_rt_fn fn, uint32_t size)
{
    assert(record_count < 64);
    records[record_count].fn = fn;
    return records[record_count].data = malloc(size);
}
static void d3d_rt_commit_size(uint32_t size)
{
    records[record_count].size = size;
    if (inline_mode) { records[record_count].fn(records[record_count].data); free(records[record_count].data); }
    else ++record_count;
}
static void d3d_rt_call(d3d_rt_fn fn, const void *args, uint32_t size)
{ memcpy(d3d_rt_begin(fn, size), args, size); d3d_rt_commit_size(size); }
static void drain(void)
{
    for (unsigned i = 0; i < record_count; ++i) { records[i].fn(records[i].data); free(records[i].data); }
    record_count = 0;
}
static void void_log(const char *format, ...) { (void)format; abort(); }
void d3d_bound_check(d3d_device *d) { (void)d; }
void rhi_gles_state_changed(uint32_t offset, uint32_t bytes) { (void)offset; (void)bytes; }
static unsigned constant_bank_visits;
/* Count actual consumer bank probes; a skipped loop cannot hide behind an
 * unchanged generation or the absence of writes. */
#define rhi_constant_offset(bank) (constant_bank_visits++, rhi_constant_offset(bank))
/* PRODUCTION_QUEUE */
#undef rhi_constant_offset

static void check_decode_span(uint32_t off, uint32_t len, unsigned banks)
{
    uint8_t bytes[128] = {0};
    assert(len + 8 <= sizeof bytes);
    uint16_t header[2] = {(uint16_t)(off / 4), (uint16_t)(len / 4)};
    memcpy(bytes, header, 4);
    for (uint32_t i = 0; i < len; ++i) bytes[4 + i] = (uint8_t)(off + i + 37);
    constant_bank_visits = 0;
    assert(d3d_rt_apply_draw_state(bytes) == bytes + len + 8);
    assert(constant_bank_visits == banks);
    assert(!memcmp((uint8_t *)&mirror.st + off, bytes + 4, len));
    constant_bank_visits = 0;
    assert(d3d_rt_apply_draw_state(bytes) == bytes + len + 8);
    assert(constant_bank_visits == banks); /* identical bytes are still replayed after backend reset */
    /* Shadow parity uses byte copies and never visits register banks. */
    d3d_device shadow = {0};
    constant_bank_visits = 0;
    assert(d3d_rt_decode_draw_state(&shadow, bytes) == bytes + len + 8);
    assert(!constant_bank_visits);
    assert(!memcmp((uint8_t *)&shadow.st + off, bytes + 4, len));
}

static void test_decode_guard(void)
{
    /* Exact nonintersection on either side, including touching endpoints. */
    check_decode_span(0, 4, 0);
    check_decode_span(CONSTANTS_LO - 4, 4, 0);
    check_decode_span(CONSTANTS_HI, 4, 0);
    for (unsigned bank = 0; bank < 6; ++bank) {
        uint32_t begin = CONSTANTS_LO + (uint32_t)rhi_constant_offset(bank);
        uint32_t width = rhi_constant_width(bank);
        check_decode_span(begin, width, 6);
        check_decode_span(begin + width * (rhi_constant_limit(bank) - 1), width, 6);
        if (bank) {
            uint32_t previous = rhi_constant_width(bank - 1);
            check_decode_span(begin - previous, previous + width, 6);
        }
    }
    /* Mixed constant/nonconstant patches preserve bytes on both sides. */
    check_decode_span(CONSTANTS_LO - 4, 20, 6);
    check_decode_span(CONSTANTS_HI - 4, 8, 6);
    puts("PASS constants consumer guard: unrelated spans skip banks; all bank/outer edges and shadow parity");
}

typedef unsigned GLuint;
typedef int GLint;
typedef struct { int unused; } d3d_shader;
enum { MOJOSHADER_UNIFORM_FLOAT, MOJOSHADER_UNIFORM_INT, MOJOSHADER_UNIFORM_BOOL };
static float gpu[1024];
static unsigned gl_calls, gl_bytes;
static GLint glGetUniformLocation(GLuint program, const char *name)
{ (void)program; const char *p = strchr(name, '['); return p ? atoi(p + 1) : 0; }
static void glUniform4fv(GLint loc, int count, const float *v)
{ ++gl_calls; gl_bytes += count * 16; memcpy(gpu + loc * 4, v, count * 16); }
static void glUniform4iv(GLint loc, int count, const int32_t *v)
{ (void)loc; (void)v; ++gl_calls; gl_bytes += count * 16; }
static void glUniform1iv(GLint loc, int count, const int32_t *v)
{ (void)loc; (void)v; ++gl_calls; gl_bytes += count * 4; }
static void glUniform2f(GLint loc, float x, float y) { (void)loc; (void)x; (void)y; }
static void glUniform1i(GLint loc, int v) { (void)loc; (void)v; }
static void glUniform1f(GLint loc, float v) { (void)loc; (void)v; }
#define void_fatal(message) do { (void)(message); abort(); } while (0)
/* PRODUCTION_UPLOAD */

static void test_spans(void)
{
    RhiConstantData data = {0};
    RhiConstants c = {.data = &data, .generation = 1, .stage = {1, 1}};
    uint32_t source[12] = {0}; unsigned lo, hi;
    RhiConstantCounters off, after;
    rhi_constants_counters(&off);
    assert(!rhi_constants_write(&c, 0, 0, 3, source, 1));
    assert(c.generation == 1 && !rhi_constants_pending(&c));
    rhi_constants_counters(&after); assert(!memcmp(&off, &after, sizeof off));
    rhi_trace_enabled = 1;
    source[7] = 0x7fc01234; /* Payload in rounded final vector for NumBytes=17. */
    assert(rhi_constants_write(&c, 0, 30, (17 + 15) / 16, source, 1));
    assert(rhi_constants_span(&c, 0, 0, 256, 1, &lo, &hi) && lo == 31 && hi == 32);
    assert(((uint32_t *)data.vs_f)[31 * 4 + 3] == source[7]);
    uint64_t seen = c.stage[0];
    source[0] = 0x80000000; /* Signed zero must change bytes. */
    assert(rhi_constants_write(&c, 0, 30, 2, source, 1));
    assert(rhi_constants_span(&c, 0, 0, 256, seen, &lo, &hi) && lo == 30 && hi == 31);
    assert(!rhi_constants_write(&c, 0, 30, 2, source, 1));
    assert(!rhi_constants_write(&c, 0, UINT32_MAX, 2, source, 1));
    assert(!rhi_constants_write(&c, 3, 224, 1, source, 1));
    assert(!rhi_constants_write(&c, 5, 16, 0, NULL, 1));
    assert(rhi_constants_span(&c, 3, 10, 4, 0, &lo, &hi) && lo == 10 && hi == 14);
    assert(!rhi_constants_span(&c, 3, 0, 224, 1, &lo, &hi));
    for (unsigned bank = 0; bank < 6; ++bank) {
        unsigned last = rhi_constant_limit(bank) - 1;
        assert(rhi_constants_write(&c, bank, last, 1, source, 1));
        assert(rhi_constants_span(&c, bank, last, 1, 1, &lo, &hi) && lo == last && hi == last + 1);
    }
    rhi_constants_counters(&after);
    assert(after.set_calls > off.set_calls && after.bytes_changed < after.bytes_set);
}
static void test_queue(void)
{
    d3d_device d = {0};
    d.constants = rhi_context_constants(&d, &d.st.constants);
    uint32_t source[16]; for (unsigned i = 0; i < 16; ++i) source[i] = i + 1;
    for (inline_mode = 0; inline_mode < 2; ++inline_mode) {
        d3d_rt_device_reset(&d); d3d_rt_sync_state(&d); drain();
        assert(!d.constants->pending_summary);
        assert(!memcmp(&d.st, &mirror.st, sizeof d.st));
        /* Apply state S, reset the render mirror/backend state, then replay the
         * exact same producer bytes through the production state queue. */
        d.st.other[0] = 0x13579BDFu;
        d3d_rt_dirty_bits[0] |= 1u; d3d_rt_dirty_summary |= 1u;
        d3d_rt_sync_state(&d); drain();
        assert(mirror.st.other[0] == 0x13579BDFu);
        d3d_rt_device_reset(&d); d3d_rt_sync_state(&d); drain();
        assert(mirror.st.other[0] == 0x13579BDFu && !memcmp(&d.st, &mirror.st, sizeof d.st));
        /* Boundaries: bit 31/32, all-32 run, int/bool halves of word 8. */
        for (unsigned bank = 0; bank < 6; ++bank) {
            unsigned reg = rhi_constant_limit(bank) - 1;
            source[0]++;
            assert(rhi_constants_write(d.constants, bank, reg, 1, source, 1));
            assert(d.constants->pending_summary);
            d3d_rt_sync_state(&d);
            assert(!d.constants->pending_summary);
            if (!inline_mode) assert(records[0].size == rhi_constant_width(bank) + 8);
            drain();
            assert(!memcmp(&d.st, &mirror.st, sizeof d.st));
        }
        uint32_t vectors[32][4]; memset(vectors, 0x5A, sizeof vectors);
        rhi_constants_write(d.constants, 0, 16, 32, vectors, 1);
        d3d_rt_sync_state(&d);
        memset(vectors, 0xCC, sizeof vectors); /* Guest reuse cannot mutate queued bytes. */
        drain(); assert(!memcmp(&d.st, &mirror.st, sizeof d.st));
        d3d_rt_sync_state(&d); assert(!record_count);
        /* An unrelated state patch must not scan or clear constant masks when
         * the summary is clean. Poisoning tests that gate directly. */
        d.constants->pending[0][0] = 1;
        d.st.other[0]++;
        d3d_rt_dirty_bits[0] = 1;
        d3d_rt_dirty_summary = 1;
        d3d_rt_sync_state(&d);
        assert(d.constants->pending[0][0] == 1 && !d.constants->pending_summary);
        d.constants->pending[0][0] = 0;
        drain(); assert(!memcmp(&d.st, &mirror.st, sizeof d.st));
        /* Disjoint updates, reversions and bank boundaries against a byte oracle. */
        for (unsigned step = 0; step < 100; ++step) {
            unsigned bank = step % 6, reg = (step * 31) % rhi_constant_limit(bank);
            memset(source, step, sizeof source);
            rhi_constants_write(d.constants, bank, reg, 1, source, 1);
            if (step % 4 == 3) { d3d_rt_sync_state(&d); drain(); assert(!memcmp(&d.st, &mirror.st, sizeof d.st)); }
        }
    }
    rhi_context_forget(&d);
}
static void test_upload(void)
{
    float held[16 * 4] = {0}, pixel[4] = {0};
    GLint locs[17]; for (unsigned i = 0; i < 17; ++i) locs[i] = -2;
    program_t p = {.vs_map = {{0, 30, 2}, {0, 80, 2}}, .vs_map_count = 2, .vs_f_count = 4,
        .vs_f = held, .ps_f = pixel, .vs_f_loc = locs,
        .loc_vs_i = -1, .loc_vs_b = -1, .loc_ps_f = -1, .loc_ps_i = -1, .loc_ps_b = -1,
        .loc_half = -1, .loc_alpha_func = -1, .loc_alpha_ref = -1, .loc_srgb = -1};
    current_program = &p;
    unsigned calls = gl_calls;
    d3d_shader_upload(&mirror, 0, 0, 0, 0, 0);
    assert(gl_calls == calls + 1); /* Two maps still coalesce to one upload. */
    assert(!memcmp(held, mirror.st.vs_f[30], 32));
    calls = gl_calls;
    d3d_shader_upload(&mirror, 0, 0, 0, 0, 0); assert(gl_calls == calls);
    /* Reset the backend and replay identical S; GLES must upload it again. */
    uint32_t replay[4] = {0x101u, 0x202u, 0x303u, 0x404u};
    rhi_constants_write(mirror.constants, 0, 30, 1, replay, 0);
    d3d_shader_upload(&mirror, 0, 0, 0, 0, 0);
    uint64_t uploaded = p.uploaded_generation[0];
    rhi_constants_invalidate(mirror.constants);
    p.uploaded_generation[0] = 0; /* The reset backend lost its program upload shadow. */
    memset(held, 0, sizeof held); /* Recreated GLES program has default uniforms. */
    rhi_constants_write(mirror.constants, 0, 30, 1, replay, 0);
    calls = gl_calls; d3d_shader_upload(&mirror, 0, 0, 0, 0, 0);
    assert(gl_calls > calls && p.uploaded_generation[0] > uploaded);
    uint32_t values[4] = {1, 2, 3, 0x7fc01234};
    rhi_constants_write(mirror.constants, 0, 31, 1, values, 0);
    unsigned bytes = gl_bytes;
    d3d_shader_upload(&mirror, 0, 0, 0, 0, 0);
    assert(gl_bytes - bytes == 16 && !memcmp(held + 4, values, 16));
    uint64_t old = p.uploaded_generation[0];
    rhi_constants_write(mirror.constants, 0, 100, 1, values, 0);
    calls = gl_calls; d3d_shader_upload(&mirror, 0, 0, 0, 0, 0);
    assert(gl_calls == calls && p.uploaded_generation[0] > old);
    /* A dormant program must see changes made while another program is bound. */
    p.uploaded_generation[0] = old;
    values[0] = 9; rhi_constants_write(mirror.constants, 0, 30, 1, values, 0);
    d3d_shader_upload(&mirror, 0, 0, 0, 0, 0); assert(!memcmp(held, values, 16));
    /* Two dirty maps surround clean packed registers: preserve the gap while
     * issuing a single upload, including a non-consecutive source mapping. */
    uint32_t first[4] = {71, 72, 73, 74}, last[4] = {81, 82, 83, 84};
    float gap[8]; memcpy(gap, held + 4, sizeof gap);
    rhi_constants_write(mirror.constants, 0, 30, 1, first, 0);
    rhi_constants_write(mirror.constants, 0, 81, 1, last, 0);
    calls = gl_calls;
    d3d_shader_upload(&mirror, 0, 0, 0, 0, 0);
    assert(gl_calls == calls + 1 && !memcmp(held, first, 16));
    assert(!memcmp(held + 4, gap, sizeof gap) && !memcmp(held + 12, last, 16));
    assert(!memcmp(gpu, held, 64));
    int32_t desired[64] = {0}, cached[64] = {0}, ilocs[16];
    for (unsigned i = 0; i < 16; ++i) ilocs[i] = -2;
    desired[7 * 4 + 3] = 123;
    bytes = gl_bytes;
    upload_ints(0, "vs_uniforms_ivec4", 0, ilocs, cached, desired, 7, 8, 1);
    assert(gl_bytes - bytes == 16 && cached[31] == 123);
    desired[5] = 1; bytes = gl_bytes;
    upload_ints(0, "vs_uniforms_bool", 0, ilocs, cached, desired, 5, 6, 0);
    assert(gl_bytes - bytes == 4 && cached[5] == 1);
}
/* VULKAN_TEST */
int main(void)
{
    test_spans(); test_queue(); test_upload(); test_vk(); test_decode_guard();
    puts("rhi constants: span, byte identity, queue/inline, GLES/Vulkan generations and uploads PASS");
    return 0;
}
