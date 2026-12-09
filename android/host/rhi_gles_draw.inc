/* GLES state and draw kernels. Included at their dependency boundaries in
 * d3d9_gl.c; both routes share caches, backing resources and retirement. */
#if defined(RHI_GLES_STATE_IMPL)
typedef struct {
    uint32_t rs[33], viewport[4], scissor[4];
    float range[2];
    uint32_t depth[3];
} raster_state_key;
static raster_state_key raster_state_held;

static int rhi_gles_raster_dirty = 1;
static const d3d_device *rhi_gles_raster_device;
static int rhi_gles_resources_dirty = 1;
static RhiGlesResources rhi_gles_bound_view;
static uint64_t rhi_gles_retirement;
static void rhi_gles_retire_state(void)
{
    raster_state_valid = 0;
    rhi_gles_resources_dirty = rhi_gles_raster_dirty = 1;
    ++rhi_gles_retirement;
}
static RhiGlesResources rhi_gles_resources(d3d_device *d)
{
    return (RhiGlesResources){d, d->st.rs, d->st.viewport, d->st.scissor, d->st.viewport_z,
        d->st.streams, d->st.stream_offset, d->st.stream_stride, d->st.stream_freq,
        d->st.indices, d->st.decl, d->st.vs, d->st.ps, d->ds};
}
static const RhiGlesResources *rhi_gles_bound_resources(d3d_device *d)
{
    if (rhi_gles_resources_dirty || rhi_gles_bound_view.shared != d) {
        rhi_gles_bound_view = rhi_gles_resources(d);
        rhi_gles_resources_dirty = 0;
    }
    return &rhi_gles_bound_view;
}
void rhi_gles_state_changed(uint32_t offset, uint32_t bytes)
{
    const uint32_t first = offsetof(d3d_state, viewport);
    const uint32_t end = offsetof(d3d_state, scissor) + sizeof(((d3d_state *)0)->scissor);
    if (offset < sizeof(((d3d_state *)0)->rs) ||
        (offset < end && offset + bytes > first) || offset >= sizeof(d3d_state))
        rhi_gles_raster_dirty = 1;
    if ((offset < offsetof(d3d_state, ps) + sizeof(((d3d_state *)0)->ps) &&
         offset + bytes > offsetof(d3d_state, indices)) || offset >= sizeof(d3d_state))
        rhi_gles_resources_dirty = 1;
}
static raster_state_key rhi_gles_raster_key(const RhiGlesResources *v)
{
    d3d_device *d = v->shared;
    const uint32_t *rs = v->raster;
    raster_state_key key = {
        { rs[7], rs[23], rs[14], rs[27], rs[19], rs[20], rs[171], rs[206], rs[207], rs[208], rs[209], rs[193],
          rs[22], rs[52], rs[56], rs[57], rs[58], rs[53], rs[54], rs[55], rs[185], rs[189], rs[186], rs[187],
          rs[188], rs[59], rs[168], rs[190], rs[191], rs[192], rs[174], rs[195], rs[175] },
        {0}, {0}, {0},
        { v->depth != NULL, v->depth && v->depth->fmt && v->depth->fmt->stencil,
          v->depth && v->depth->fmt && v->depth->fmt->bits == 16 }
    };
    ui_rect(d, v->viewport, key.viewport);
    ui_rect(d, v->scissor, key.scissor);
    memcpy(key.range, v->depth_range, sizeof key.range);
    return key;
}
/* Mode 2 records the same GL opcodes/arguments that the real emitter uses.
 * Passing NULL specializes every capture branch out of production GL calls. */
static uint64_t rhi_gles_float_bits(float value)
{
    uint32_t bits; memcpy(&bits, &value, sizeof bits); return bits;
}
static void rhi_gles_state_call(uint64_t *hash, uint32_t opcode, const uint64_t *args, unsigned count)
{
    *hash = (*hash ^ opcode) * UINT64_C(1099511628211);
    *hash = (*hash ^ count) * UINT64_C(1099511628211);
    for (unsigned i = 0; i < count; ++i) *hash = (*hash ^ args[i]) * UINT64_C(1099511628211);
}
#define RHI_GLES_STATE_WRAPPER(op, fn, params, call, ...) \
    static inline __attribute__((always_inline)) void rhi_gles_##fn params { \
        if (capture) { \
            const uint64_t values[] = {__VA_ARGS__}; \
            rhi_gles_state_call(capture, op, values, sizeof values / sizeof values[0]); \
        } else fn call; \
    }
RHI_GLES_STATE_WRAPPER(1, glEnable, (uint64_t *capture, GLenum cap), (cap), cap)
RHI_GLES_STATE_WRAPPER(2, glDisable, (uint64_t *capture, GLenum cap), (cap), cap)
RHI_GLES_STATE_WRAPPER(3, glDepthFunc, (uint64_t *capture, GLenum func), (func), func)
RHI_GLES_STATE_WRAPPER(4, glDepthMask, (uint64_t *capture, GLboolean flag), (flag), flag)
RHI_GLES_STATE_WRAPPER(5, glBlendFuncSeparate, (uint64_t *capture, GLenum sfactorRGB, GLenum dfactorRGB, GLenum sfactorAlpha, GLenum dfactorAlpha), (sfactorRGB, dfactorRGB, sfactorAlpha, dfactorAlpha), sfactorRGB, dfactorRGB, sfactorAlpha, dfactorAlpha)
RHI_GLES_STATE_WRAPPER(6, glBlendEquationSeparate, (uint64_t *capture, GLenum modeRGB, GLenum modeAlpha), (modeRGB, modeAlpha), modeRGB, modeAlpha)
RHI_GLES_STATE_WRAPPER(7, glBlendColor, (uint64_t *capture, GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha), (red, green, blue, alpha), rhi_gles_float_bits(red), rhi_gles_float_bits(green), rhi_gles_float_bits(blue), rhi_gles_float_bits(alpha))
RHI_GLES_STATE_WRAPPER(8, glFrontFace, (uint64_t *capture, GLenum mode), (mode), mode)
RHI_GLES_STATE_WRAPPER(9, glCullFace, (uint64_t *capture, GLenum mode), (mode), mode)
RHI_GLES_STATE_WRAPPER(10, glStencilFuncSeparate, (uint64_t *capture, GLenum face, GLenum func, GLint ref, GLuint mask), (face, func, ref, mask), face, func, ref, mask)
RHI_GLES_STATE_WRAPPER(11, glStencilOpSeparate, (uint64_t *capture, GLenum face, GLenum sfail, GLenum dpfail, GLenum dppass), (face, sfail, dpfail, dppass), face, sfail, dpfail, dppass)
RHI_GLES_STATE_WRAPPER(12, glStencilMask, (uint64_t *capture, GLuint mask), (mask), mask)
RHI_GLES_STATE_WRAPPER(13, glColorMaski, (uint64_t *capture, GLuint index, GLboolean r, GLboolean g, GLboolean b, GLboolean a), (index, r, g, b, a), index, r, g, b, a)
RHI_GLES_STATE_WRAPPER(14, glScissor, (uint64_t *capture, GLint x, GLint y, GLsizei width, GLsizei height), (x, y, width, height), x, y, width, height)
RHI_GLES_STATE_WRAPPER(15, glPolygonOffset, (uint64_t *capture, GLfloat factor, GLfloat units), (factor, units), rhi_gles_float_bits(factor), rhi_gles_float_bits(units))
RHI_GLES_STATE_WRAPPER(16, glViewport, (uint64_t *capture, GLint x, GLint y, GLsizei width, GLsizei height), (x, y, width, height), x, y, width, height)
RHI_GLES_STATE_WRAPPER(17, glDepthRangef, (uint64_t *capture, GLfloat n, GLfloat f), (n, f), rhi_gles_float_bits(n), rhi_gles_float_bits(f))
#undef RHI_GLES_STATE_WRAPPER
static inline __attribute__((always_inline)) void rhi_gles_raster_issue(
    const RhiGlesResources *v, const raster_state_key *key, uint64_t *capture)
{
    const uint32_t *rs = v->raster;
    /* Depth */
    if (rs[7] && v->depth) rhi_gles_glEnable(capture, GL_DEPTH_TEST); else rhi_gles_glDisable(capture, GL_DEPTH_TEST);
    rhi_gles_glDepthFunc(capture, compare(rs[23]));
    rhi_gles_glDepthMask(capture, rs[14] ? GL_TRUE : GL_FALSE);
    /* Blend */
    if (rs[27]) {
        rhi_gles_glEnable(capture, GL_BLEND);
        uint32_t src = rs[19], dst = rs[20];
        if (src == 12) { src = 5; dst = 6; } else if (src == 13) { src = 6; dst = 5; }
        uint32_t asrc = src, adst = dst, aop = rs[171];
        if (rs[206]) {
            asrc = rs[207]; adst = rs[208]; aop = rs[209];
            if (asrc == 12) { asrc = 5; adst = 6; } else if (asrc == 13) { asrc = 6; adst = 5; }
        }
        rhi_gles_glBlendFuncSeparate(capture, blend_factor(src, 0), blend_factor(dst, 0), blend_factor(asrc, 1), blend_factor(adst, 1));
        rhi_gles_glBlendEquationSeparate(capture, blend_op(rs[171]), blend_op(aop));
        uint32_t bf = rs[193];
        rhi_gles_glBlendColor(capture, ((bf >> 16) & 255) / 255.0f, ((bf >> 8) & 255) / 255.0f, (bf & 255) / 255.0f, (bf >> 24) / 255.0f);
    } else {
        rhi_gles_glDisable(capture, GL_BLEND);
    }
    /* Cull: D3D clockwise is GL counter-clockwise in the flipped targets. */
    rhi_gles_glFrontFace(capture, GL_CCW);
    if (rs[22] == 1) rhi_gles_glDisable(capture, GL_CULL_FACE);
    else { rhi_gles_glEnable(capture, GL_CULL_FACE); rhi_gles_glCullFace(capture, rs[22] == 2 ? GL_FRONT : GL_BACK); }
    /* Stencil */
    if (rs[52] && v->depth && v->depth->fmt && v->depth->fmt->stencil) {
        rhi_gles_glEnable(capture, GL_STENCIL_TEST);
        rhi_gles_glStencilFuncSeparate(capture, GL_FRONT, compare(rs[56]), (GLint)rs[57], rs[58]);
        rhi_gles_glStencilOpSeparate(capture, GL_FRONT, stencil_op(rs[53]), stencil_op(rs[54]), stencil_op(rs[55]));
        if (rs[185]) {
            rhi_gles_glStencilFuncSeparate(capture, GL_BACK, compare(rs[189]), (GLint)rs[57], rs[58]);
            rhi_gles_glStencilOpSeparate(capture, GL_BACK, stencil_op(rs[186]), stencil_op(rs[187]), stencil_op(rs[188]));
        } else {
            rhi_gles_glStencilFuncSeparate(capture, GL_BACK, compare(rs[56]), (GLint)rs[57], rs[58]);
            rhi_gles_glStencilOpSeparate(capture, GL_BACK, stencil_op(rs[53]), stencil_op(rs[54]), stencil_op(rs[55]));
        }
        rhi_gles_glStencilMask(capture, rs[59]);
    } else {
        rhi_gles_glDisable(capture, GL_STENCIL_TEST);
    }
    /* Colour write masks */
    static const int mask_state[4] = { 168, 190, 191, 192 };
    for (int i = 0; i < 4; ++i) {
        uint32_t m = rs[mask_state[i]];
        rhi_gles_glColorMaski(capture, (GLuint)i, (m & 1) != 0, (m & 2) != 0, (m & 4) != 0, (m & 8) != 0);
    }
    /* Scissor */
    if (rs[174]) {
        rhi_gles_glEnable(capture, GL_SCISSOR_TEST);
        rhi_gles_glScissor(capture, (GLint)key->scissor[0], (GLint)key->scissor[1], (GLsizei)key->scissor[2], (GLsizei)key->scissor[3]);
    } else {
        rhi_gles_glDisable(capture, GL_SCISSOR_TEST);
    }
    /* Depth bias */
    float bias = u2f(rs[195]), slope = u2f(rs[175]);
    if (bias != 0.0f || slope != 0.0f) {
        rhi_gles_glEnable(capture, GL_POLYGON_OFFSET_FILL);
        float scale = (v->depth && v->depth->fmt && v->depth->fmt->bits == 16) ? 65535.0f : 16777215.0f;
        rhi_gles_glPolygonOffset(capture, slope, bias * scale);
    } else {
        rhi_gles_glDisable(capture, GL_POLYGON_OFFSET_FILL);
    }
    /* Viewport */
    rhi_gles_glViewport(capture, (GLint)key->viewport[0], (GLint)key->viewport[1], (GLsizei)key->viewport[2], (GLsizei)key->viewport[3]);
    rhi_gles_glDepthRangef(capture, v->depth_range[0], v->depth_range[1]);
}
static uint64_t rhi_gles_capture_actual_state(const RhiGlesResources *v)
{
    raster_state_key key = rhi_gles_raster_key(v);
    uint64_t hash = UINT64_C(14695981039346656037);
    if (!raster_state_valid || memcmp(&key, &raster_state_held, sizeof key))
        rhi_gles_raster_issue(v, &key, &hash);
    return hash;
}
/* QA has its own held key and scalar view. Decoded values, rather than the
 * production dirty flags, determine its refresh decisions. All copies are QA-only. */
static struct {
    int valid;
    uint64_t retirement;
    const d3d_device *device;
    RhiGlesResources view;
    uint32_t rs[256], viewport[4], scissor[4];
    float range[2];
    raster_state_key held;
} rhi_gles_qa_state;
static int rhi_gles_compare_pending;
static uint64_t rhi_gles_capture_state(const RhiGlesResources *v)
{
    if (!rhi_gles_qa_state.valid && raster_state_valid) rhi_gles_qa_state.held = raster_state_held;
    int refresh = !rhi_gles_qa_state.valid || !raster_state_valid ||
        rhi_gles_qa_state.device != v->shared || rhi_gles_qa_state.retirement != rhi_gles_retirement;
    int dirty = refresh || memcmp(rhi_gles_qa_state.rs, v->raster, sizeof rhi_gles_qa_state.rs) ||
        memcmp(rhi_gles_qa_state.viewport, v->viewport, sizeof rhi_gles_qa_state.viewport) ||
        memcmp(rhi_gles_qa_state.scissor, v->scissor, sizeof rhi_gles_qa_state.scissor) ||
        memcmp(rhi_gles_qa_state.range, v->depth_range, sizeof rhi_gles_qa_state.range) ||
        rhi_gles_qa_state.view.depth != v->depth;
    /* The scalar binding refresh is independent of the production view. */
    if (refresh || rhi_gles_qa_state.view.indices != v->indices ||
        rhi_gles_qa_state.view.declaration != v->declaration ||
        rhi_gles_qa_state.view.vertex_shader != v->vertex_shader ||
        rhi_gles_qa_state.view.pixel_shader != v->pixel_shader || rhi_gles_qa_state.view.depth != v->depth)
        rhi_gles_qa_state.view = *v;
    uint64_t hash = UINT64_C(14695981039346656037);
    if (dirty) {
        raster_state_key key = rhi_gles_raster_key(&rhi_gles_qa_state.view);
        if (!raster_state_valid || (rhi_gles_qa_state.valid && refresh) || memcmp(&key, &rhi_gles_qa_state.held, sizeof key))
            rhi_gles_raster_issue(&rhi_gles_qa_state.view, &key, &hash);
        rhi_gles_qa_state.held = key;
    }
    memcpy(rhi_gles_qa_state.rs, v->raster, sizeof rhi_gles_qa_state.rs);
    memcpy(rhi_gles_qa_state.viewport, v->viewport, sizeof rhi_gles_qa_state.viewport);
    memcpy(rhi_gles_qa_state.scissor, v->scissor, sizeof rhi_gles_qa_state.scissor);
    memcpy(rhi_gles_qa_state.range, v->depth_range, sizeof rhi_gles_qa_state.range);
    rhi_gles_qa_state.retirement = rhi_gles_retirement;
    rhi_gles_qa_state.device = v->shared;
    rhi_gles_qa_state.valid = 1;
    return hash;
}
static void rhi_gles_apply_state(const RhiGlesResources *v, int direct)
{
    if (direct && raster_state_valid && !rhi_gles_raster_dirty && rhi_gles_raster_device == v->shared) return;
    raster_state_key key = rhi_gles_raster_key(v);
    rhi_gles_raster_dirty = 0;
    rhi_gles_raster_device = v->shared;
    if (raster_state_valid && !memcmp(&key, &raster_state_held, sizeof key)) return;
    /* UP/compat work also owns the shared GL suppression baseline. Restart
     * QA's independent history after an unobserved apply; its next candidate
     * seeds from the state actually held by GL, then audits changes normally. */
    if (__builtin_expect(rhi_gles_qa_state.valid, 0) && !rhi_gles_compare_pending)
        rhi_gles_qa_state.valid = 0;
    raster_state_held = key;
    raster_state_valid = 1;
    rhi_gles_raster_issue(v, &key, NULL);
}

void d3d_gl_apply_state(d3d_device *d)
{
    RhiGlesResources v = rhi_gles_resources(d);
    rhi_gles_apply_state(&v, 0);
}

#elif defined(RHI_GLES_DRAW_IMPL)
typedef struct {
    const void *vertices, *indices;
    uint32_t stride, vertex_bytes;
    int index32;
} RhiGlesUP;
static void rhi_gles_preview(void *out, size_t capacity, const void *data, uint64_t bytes, uint64_t offset)
{
    memset(out, 0, capacity);
    if (!data || offset >= bytes) return;
    uint64_t remaining = bytes - offset;
    memcpy(out, (const uint8_t *)data + offset, remaining < capacity ? (size_t)remaining : capacity);
}
static const d3d_vertex_element *rhi_gles_find_element(const RhiGlesResources *v, int usage, int index)
{
    d3d_decl *decl = v->declaration;
    if (!decl) return NULL;
    for (int i = 0; i < decl->count; ++i)
        if (decl->elements[i].usage == usage && decl->elements[i].usage_index == index &&
            decl->elements[i].type < 17 && decl->elements[i].stream < 16)
            return &decl->elements[i];
    /* POSITIONT feeds a POSITION input, as for pre-transformed vertices. */
    if (usage == 0) for (int i = 0; i < decl->count; ++i)
        if (decl->elements[i].usage == 9 && decl->elements[i].usage_index == index &&
            decl->elements[i].type < 17 && decl->elements[i].stream < 16) return &decl->elements[i];
    return NULL;
}

/* Final GL call values, with explicit fields to avoid padding in comparisons.
 * Scratch ring addresses belong to the shared uploader, not either route. */
enum { RHI_GL_ARRAYS, RHI_GL_ARRAYS_INSTANCED, RHI_GL_ELEMENTS,
       RHI_GL_ELEMENTS_RANGE, RHI_GL_ELEMENTS_INSTANCED };
typedef struct {
    uint32_t kind, mode, count, type, instances, first, last;
    int32_t base, start;
    uintptr_t offset;
} RhiGlesCall;
typedef struct {
    uint32_t first, last, sparse_count, compact_at, instances;
    int bounded, local, compact;
    int32_t base;
} RhiGlesGeometry;
static uint32_t rhi_gles_instances(const RhiGlesResources *v)
{
    uint32_t n = (v->frequencies[0] & 0x40000000u) ? v->frequencies[0] & 0x3FFFFFFFu : 0;
    if (!n) for (unsigned i = 0; i < 16; ++i)
        if (v->frequencies[i] & 0x80000000u) return 1;
    return n;
}
static inline __attribute__((always_inline)) RhiGlesCall rhi_gles_lower(const RhiDrawRecord *a, const RhiGlesResources *v,
    uint32_t count, const RhiGlesGeometry *g)
{
    RhiGlesCall c = {0};
    c.mode = gl_mode(a->primitive); c.count = count; c.instances = g->instances;
    if (a->flags & RHI_DRAW_INDEXED_BIT) {
        c.kind = c.instances ? RHI_GL_ELEMENTS_INSTANCED : g->bounded ? RHI_GL_ELEMENTS_RANGE : RHI_GL_ELEMENTS;
        c.base = g->base;
        int i32 = g->sparse_count || (v->indices && v->indices->format == 102);
        c.type = i32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;
        c.offset = g->compact ? g->compact_at : a->start * (i32 ? 4u : 2u);
        if (c.kind == RHI_GL_ELEMENTS_RANGE) {
            c.first = g->sparse_count ? 0 : g->first - a->base_vertex;
            c.last = g->sparse_count ? g->sparse_count - 1u : g->last - a->base_vertex;
        }
    } else {
        c.kind = c.instances ? RHI_GL_ARRAYS_INSTANCED : RHI_GL_ARRAYS;
        c.start = g->local ? 0 : (int32_t)a->start;
    }
    return c;
}
static RhiDrawRecord rhi_gles_compare_record;
static RhiGlesResources rhi_gles_compare_resources;
static uint64_t rhi_gles_compare_raster;
enum { RHI_GLES_SKIP_INDEX = 1, RHI_GLES_SKIP_PROGRAM = 2, RHI_GLES_SKIP_EMPTY = 3 };
static void rhi_gles_compare_skip(int reason)
{
    int missing = (rhi_gles_compare_record.flags & RHI_DRAW_INDEXED_BIT) && !rhi_gles_compare_resources.indices;
    /* Program creation is shared by the two routes; geometry rejection is not. */
    int expected = reason == RHI_GLES_SKIP_PROGRAM ? RHI_GLES_SKIP_PROGRAM :
        reason == RHI_GLES_SKIP_EMPTY ? (!rhi_draw_vertex_count(&rhi_gles_compare_record) ? RHI_GLES_SKIP_EMPTY : 0) :
        missing ? RHI_GLES_SKIP_INDEX : 0;
    draw_compare_result(reason, expected);
    rhi_gles_compare_pending = 0;
}
static void rhi_gles_compare_state(const RhiGlesResources *v)
{
    draw_compare_result(rhi_gles_capture_actual_state(v), rhi_gles_compare_raster);
    /* Also audit the production fast-return/view selection without updating
     * either production cache. A stale dirty flag must not hide in mode 2. */
    RhiGlesResources direct = rhi_gles_resources_dirty || rhi_gles_bound_view.shared != v->shared ?
        rhi_gles_resources(v->shared) : rhi_gles_bound_view;
    uint64_t fast = raster_state_valid && !rhi_gles_raster_dirty && rhi_gles_raster_device == v->shared ?
        UINT64_C(14695981039346656037) : rhi_gles_capture_actual_state(&direct);
    draw_compare_result(fast, rhi_gles_compare_raster);
    rhi_gles_compare_resources = rhi_gles_qa_state.view;
}
typedef struct {
    uint32_t bytes, at;
    uint64_t hash;
    int present;
} RhiGlesUpload;
static struct {
    RhiGlesGeometry geometry;
    uint32_t ends[16], lo[16], bytes[16], sparse_bytes[16], sparse_offsets[16];
    uint32_t *vertices, *indices, capacity;
    uint32_t count, ring_begin, ps, vs;
    int attr_count;
    const d3d_vertex_element *elements[16];
    RhiGlesUpload uploads[17], observed[17];
} rhi_gles_qa_geometry;
static uint64_t rhi_gles_bytes(uint64_t hash, const void *data, size_t bytes)
{
    const uint8_t *p = data;
    while (bytes--) hash = (hash ^ *p++) * UINT64_C(1099511628211);
    return hash;
}
static void rhi_gles_compare_upload(unsigned stream, uint32_t bytes, const void *data, uint32_t at)
{
    rhi_gles_qa_geometry.observed[stream] = (RhiGlesUpload){bytes, at,
        rhi_gles_bytes(UINT64_C(14695981039346656037), data, bytes), 1};
}
/* A side-effect-free reference planner. It does not use the original's bounds
 * cache, remap, local decision, stream offsets or allocator results. */
static void rhi_gles_compare_plan(int attr_count, const int *usage, const int *index, uint32_t ps, uint32_t vs)
{
    const RhiDrawRecord *a = &rhi_gles_compare_record;
    const RhiGlesResources *v = &rhi_gles_compare_resources;
    RhiGlesGeometry g = {0};
    uint32_t count = rhi_draw_vertex_count(a), ends[16] = {0}, lo[16] = {0}, bytes[16] = {0};
    int indexed = !!(a->flags & RHI_DRAW_INDEXED_BIT), streams = 0, dirty = 0;
    g.instances = rhi_gles_instances(v); g.base = (int32_t)a->base_vertex;
    rhi_gles_qa_geometry.count = count;
    rhi_gles_qa_geometry.ring_begin = ring_used;
    rhi_gles_qa_geometry.attr_count = attr_count;
    rhi_gles_qa_geometry.ps = ps; rhi_gles_qa_geometry.vs = vs;
    memset(rhi_gles_qa_geometry.uploads, 0, sizeof rhi_gles_qa_geometry.uploads);
    memset(rhi_gles_qa_geometry.observed, 0, sizeof rhi_gles_qa_geometry.observed);
    memset(rhi_gles_qa_geometry.sparse_bytes, 0, sizeof rhi_gles_qa_geometry.sparse_bytes);
    for (int i = 0; i < attr_count; ++i) {
        const d3d_vertex_element *e = rhi_gles_qa_geometry.elements[i] = rhi_gles_find_element(v, usage[i], index[i]);
        d3d_buffer *b = e ? v->streams[e->stream] : NULL;
        if (!b) continue;
        streams = 1; dirty |= !!b->dirty_pages;
        uint32_t end = e->offset + attr_bytes[e->type];
        if (ends[e->stream] < end) ends[e->stream] = end;
    }
    d3d_buffer *ib = v->indices;
    uint32_t unit = ib && ib->format == 102 ? 4u : 2u;
    uint64_t index_lo = (uint64_t)a->start * unit, index_hi = index_lo + (uint64_t)count * unit;
    if (streams && count) {
        if (!indexed) {
            uint64_t last = (uint64_t)a->start + count - 1u;
            if (last <= UINT32_MAX) { g.first = a->start; g.last = (uint32_t)last; g.bounded = 1; }
        } else if (ib && index_hi <= ib->size) {
            uint32_t low = UINT32_MAX, high = 0;
            const uint8_t *data = (const uint8_t *)GPTR(BUF_RT(ib)->rt_shadow) + index_lo;
            for (uint32_t i = 0; i < count; ++i) {
                uint32_t raw = 0; memcpy(&raw, data + (size_t)i * unit, unit);
                if (raw < low) low = raw;
                if (raw > high) high = raw;
            }
            int64_t first = (int64_t)low + (int32_t)a->base_vertex, last = (int64_t)high + (int32_t)a->base_vertex;
            if (first >= 0 && last <= UINT32_MAX) { g.first = (uint32_t)first; g.last = (uint32_t)last; g.bounded = 1; }
        }
    }
    int64_t base = indexed ? (int64_t)(int32_t)a->base_vertex - g.first : 0;
    g.local = dirty && g.bounded && base >= INT32_MIN && base <= INT32_MAX;
    if (g.local) for (unsigned s = 0; s < 16; ++s) if (ends[s]) {
        d3d_buffer *b = v->streams[s];
        int instance = g.instances && (v->frequencies[s] & 0x80000000u);
        uint32_t first = instance ? 0 : g.first;
        uint32_t last = instance ? rhi_draw_instance_last(g.instances, v->frequencies[s]) : g.last;
        uint64_t begin = v->offsets[s] + (uint64_t)first * v->strides[s];
        uint64_t end = v->offsets[s] + (uint64_t)last * v->strides[s] + ends[s];
        if (begin >= end || end > b->size) { g.local = 0; break; }
        lo[s] = (uint32_t)begin; bytes[s] = (uint32_t)(end - begin);
    }
    if (g.local) g.base = (int32_t)base;
    uint64_t old = 0, estimate = (uint64_t)count * 4u;
    int sparse = g.local && indexed && count && count <= SPARSE_MAX_INDICES &&
        (uint64_t)g.last - g.first + 1u > (uint64_t)count * 2u;
    for (unsigned s = 0; s < 16 && sparse; ++s) if (ends[s] &&
        !(g.instances && (v->frequencies[s] & 0x80000000u))) {
        d3d_buffer *b = v->streams[s]; uint32_t stride = v->strides[s];
        if (!stride || stride > INT32_MAX || ends[s] > stride) { sparse = 0; break; }
        estimate += (uint64_t)(count - 1u) * stride + ends[s];
        if (b->dirty_pages) old += bytes[s];
    }
    sparse = sparse && old > estimate * 2u && estimate <= SPARSE_MAX_BYTES;
    if (sparse) {
        if (rhi_gles_qa_geometry.capacity < count) {
            uint32_t *work = realloc(rhi_gles_qa_geometry.vertices, (size_t)count * 2u * sizeof *work);
            if (!work) sparse = 0;
            else { rhi_gles_qa_geometry.vertices = work; rhi_gles_qa_geometry.indices = work + count; rhi_gles_qa_geometry.capacity = count; }
        }
        /* QA uses a separate open-addressed table, stamped by this allocation. */
        uint32_t slots = 1; while (slots < count * 2u) slots *= 2u;
        uint32_t *table = sparse ? calloc(slots, sizeof *table) : NULL;
        if (!table) sparse = 0;
        const uint8_t *data = (const uint8_t *)GPTR(BUF_RT(ib)->rt_shadow) + index_lo;
        uint32_t unique = 0;
        for (uint32_t i = 0; sparse && i < count; ++i) {
            uint32_t raw = 0; memcpy(&raw, data + (size_t)i * unit, unit);
            uint32_t vertex = raw + a->base_vertex, at = (vertex * 2654435761u) & (slots - 1u);
            while (table[at] && rhi_gles_qa_geometry.vertices[table[at] - 1u] != vertex) at = (at + 1u) & (slots - 1u);
            if (!table[at]) { rhi_gles_qa_geometry.vertices[unique] = vertex; table[at] = ++unique; }
            rhi_gles_qa_geometry.indices[i] = table[at] - 1u;
        }
        free(table);
        if (sparse) { g.sparse_count = unique; g.base = 0; }
    }
    g.compact = indexed && ib && (g.sparse_count || (ib->dirty_pages && index_hi <= ib->size));
    rhi_gles_qa_geometry.geometry = g;
    memcpy(rhi_gles_qa_geometry.ends, ends, sizeof ends);
    memcpy(rhi_gles_qa_geometry.lo, lo, sizeof lo);
    memcpy(rhi_gles_qa_geometry.bytes, bytes, sizeof bytes);
}
static uint32_t rhi_gles_qa_alloc(uint32_t *used, uint32_t bytes)
{
    uint32_t at = (*used + 15u) & ~15u;
    if (!bytes || ring_state <= 0 || (uint64_t)at + bytes > RING_SEGMENT_BYTES) return UINT32_MAX;
    *used = at + bytes;
    return ring_segment * RING_SEGMENT_BYTES + at;
}
static void rhi_gles_compare_geometry(void)
{
    const RhiGlesResources *v = &rhi_gles_compare_resources;
    const RhiDrawRecord *a = &rhi_gles_compare_record;
    RhiGlesGeometry *g = &rhi_gles_qa_geometry.geometry;
    uint32_t used = rhi_gles_qa_geometry.ring_begin, total = 0, sparse_at = UINT32_MAX;
    if (g->sparse_count) {
        for (unsigned s = 0; s < 16; ++s) if (rhi_gles_qa_geometry.ends[s] &&
            !(g->instances && (v->frequencies[s] & 0x80000000u))) {
            total = (total + 15u) & ~15u;
            rhi_gles_qa_geometry.sparse_offsets[s] = total;
            uint32_t size = (g->sparse_count - 1u) * v->strides[s] + rhi_gles_qa_geometry.ends[s];
            rhi_gles_qa_geometry.sparse_bytes[s] = size; total += size;
        }
        sparse_at = rhi_gles_qa_alloc(&used, total);
    }
    for (unsigned s = 0; s < 16; ++s) if (g->local && rhi_gles_qa_geometry.ends[s]) {
        d3d_buffer *b = v->streams[s]; uint32_t size = rhi_gles_qa_geometry.sparse_bytes[s];
        uint64_t hash = UINT64_C(14695981039346656037);
        const uint8_t *data = GPTR(BUF_RT(b)->rt_shadow);
        if (size) {
            /* Hash only initialized vertex bytes: padding between vertices is not uploaded data. */
            for (uint32_t i = 0; i < g->sparse_count; ++i)
                hash = rhi_gles_bytes(hash, data + v->offsets[s] + (size_t)rhi_gles_qa_geometry.vertices[i] * v->strides[s], rhi_gles_qa_geometry.ends[s]);
        } else if (b->dirty_pages) {
            size = rhi_gles_qa_geometry.bytes[s];
            hash = rhi_gles_bytes(hash, data + rhi_gles_qa_geometry.lo[s], size);
        } else continue;
        uint32_t at = rhi_gles_qa_geometry.sparse_bytes[s] && sparse_at != UINT32_MAX ?
            sparse_at + rhi_gles_qa_geometry.sparse_offsets[s] : rhi_gles_qa_alloc(&used, size);
        rhi_gles_qa_geometry.uploads[s] = (RhiGlesUpload){size, at, hash, 1};
    }
    if (g->compact) {
        uint32_t size = rhi_gles_qa_geometry.count * (g->sparse_count ? 4u : v->indices->format == 102 ? 4u : 2u);
        const void *data = g->sparse_count ? (const void *)rhi_gles_qa_geometry.indices :
            (const uint8_t *)GPTR(BUF_RT(v->indices)->rt_shadow) + (size_t)a->start * (v->indices->format == 102 ? 4u : 2u);
        uint32_t at = rhi_gles_qa_alloc(&used, size);
        g->compact_at = at == UINT32_MAX ? 0 : at;
        rhi_gles_qa_geometry.uploads[16] = (RhiGlesUpload){size, at,
            rhi_gles_bytes(UINT64_C(14695981039346656037), data, size), 1};
    }
    for (unsigned s = 0; s < 17; ++s) {
        const RhiGlesUpload *want = &rhi_gles_qa_geometry.uploads[s], *have = &rhi_gles_qa_geometry.observed[s];
        draw_compare_result(have->present != want->present || (want->present &&
            (have->bytes != want->bytes || have->at != want->at || have->hash != want->hash)), 0);
    }
    uint32_t enabled = 0;
    for (int i = 0; i < rhi_gles_qa_geometry.attr_count; ++i) {
        const d3d_vertex_element *e = rhi_gles_qa_geometry.elements[i];
        d3d_buffer *b = e ? v->streams[e->stream] : NULL;
        if (!b) continue;
        enabled |= 1u << i;
        unsigned s = e->stream;
        const RhiGlesUpload *upload = &rhi_gles_qa_geometry.uploads[s];
        GLuint buffer = upload->present ? (upload->at != UINT32_MAX ? ring_buffer : stream_vbos[s]) : b->gl;
        uintptr_t offset = upload->present ? (upload->at != UINT32_MAX ? upload->at : 0) : v->offsets[s] +
            (g->local && !(g->instances && (v->frequencies[s] & 0x80000000u)) ? (uintptr_t)g->first * v->strides[s] : 0);
        offset += e->offset;
        const attr_state *c = &attr_cache[i]; const attr_format *f = &attr_formats[e->type];
        uint32_t divisor = g->instances && (v->frequencies[s] & 0x80000000u) ? v->frequencies[s] & 0x3FFFFFFFu : 0;
        draw_compare_result(c->buffer != buffer || c->offset != offset || c->stride != (GLsizei)v->strides[s] ||
            c->size != f->size || c->type != f->type || c->norm != f->norm || c->divisor != divisor, 0);
    }
    draw_compare_result(enabled_attribs, enabled);
    for (unsigned s = 0; s < 20; ++s) if (s < 16 ? rhi_gles_qa_geometry.ps & (1u << s) : rhi_gles_qa_geometry.vs & (1u << (s - 16))) {
        d3d_texture *t = v->shared->st.textures[s];
        draw_compare_result(unit_tex[s], t ? t->gl : 0);
        if (t && t->gl) {
            draw_compare_result(unit_target[s], t->target);
            int no_filter = t->fmt->depth || (t->fmt->is_float && t->fmt->gl_bits /
                (t->fmt->format == GL_RED ? 1 : t->fmt->format == GL_RG ? 2 : 4) >= 32);
            const uint32_t *ss = v->shared->st.ss[s];
            uint32_t mip = t->levels < 2 ? 0 : ss[7], lod = TEX_RT(t)->rt_lod;
            uint32_t key[9] = {ss[1],ss[2],ss[3],ss[4],no_filter ? 1 : ss[5],no_filter ? 1 : ss[6],
                no_filter ? !!mip : mip,ss[10],ss[9] > lod ? ss[9] : lod};
            int found = 0;
            for (int k = 0; k < sampler_count; ++k) if (sampler_cache[k].sampler == unit_sampler[s] &&
                !memcmp(sampler_cache[k].key, key, sizeof key)) { found = 1; break; }
            draw_compare_result(found, 1);
        }
    }
}
static void rhi_gles_compare_call(const RhiGlesCall *actual, const RhiGlesGeometry *geometry)
{
    (void)geometry; /* Observation only: the candidate never borrows geometry decisions. */
    rhi_gles_compare_geometry();
    RhiGlesGeometry expected = rhi_gles_qa_geometry.geometry;
    const RhiDrawRecord *a = &rhi_gles_compare_record;
    const RhiGlesResources *v = &rhi_gles_compare_resources;
    uint32_t count = rhi_draw_vertex_count(a);
    RhiGlesCall want = rhi_gles_lower(a, v, count, &expected);
    int equal = actual->kind == want.kind && actual->mode == want.mode && actual->count == want.count &&
        actual->type == want.type && actual->instances == want.instances && actual->first == want.first &&
        actual->last == want.last && actual->base == want.base && actual->start == want.start && actual->offset == want.offset;
    draw_compare_result(!equal, 0);
    rhi_gles_compare_pending = 0;
}
static inline __attribute__((always_inline)) void rhi_gles_issue(const RhiGlesCall *c)
{
    rhi_slice_gpu_draw();
    switch (c->kind) {
    case RHI_GL_ARRAYS: glDrawArrays(c->mode, c->start, (GLsizei)c->count); break;
    case RHI_GL_ARRAYS_INSTANCED: glDrawArraysInstanced(c->mode, c->start, (GLsizei)c->count, (GLsizei)c->instances); break;
    case RHI_GL_ELEMENTS: glDrawElementsBaseVertex(c->mode, (GLsizei)c->count, c->type, (const void *)c->offset, c->base); break;
    case RHI_GL_ELEMENTS_RANGE: glDrawRangeElementsBaseVertex(c->mode, c->first, c->last, (GLsizei)c->count,
        c->type, (const void *)c->offset, c->base); break;
    case RHI_GL_ELEMENTS_INSTANCED: glDrawElementsInstancedBaseVertex(c->mode, (GLsizei)c->count, c->type,
        (const void *)c->offset, (GLsizei)c->instances, c->base); break;
    }
}
/* Two specializations: compact bound draws have no UP/backend adapter branches.
 * Shader/program, texture and FBO ownership intentionally stays shared. */
static inline __attribute__((always_inline)) int rhi_gles_draw_kernel(
    const RhiDrawRecord *a, const RhiGlesResources *v, const RhiGlesUP *up, uint32_t vertex_count)
{
    d3d_device *d = v->shared;
    uint32_t primitive = a->primitive, base_vertex = a->base_vertex;
    int indexed = !!(a->flags & RHI_DRAW_INDEXED_BIT);
    uint32_t start_vertex = indexed ? 0 : a->start, start_index = indexed ? a->start : 0;
    const void *up_vertices = up ? up->vertices : NULL, *up_indices = up ? up->indices : NULL;
    uint32_t up_stride = up ? up->stride : 0, up_vertex_bytes = up ? up->vertex_bytes : 0;
    int up_index32 = up ? up->index32 : 0;
    ++draw_calls;
    if (up && __builtin_expect(rhi_gles_compare_pending, 0)) rhi_gles_compare_state(v);
    d3d_shader *vs = (d3d_shader *)v->vertex_shader, *ps = (d3d_shader *)v->pixel_shader;
    /* POSITIONT vertices are already transformed: D3D9 runs no vertex shader
     * for them (Wine: use_vs() is false for a position_transformed
     * declaration), only the fixed-function pass-through. */
    if (vs) {
        d3d_decl *decl = (d3d_decl *)v->declaration;
        for (int i = 0; decl && i < decl->count; ++i)
            if (decl->elements[i].usage == 9 && decl->elements[i].usage_index == 0 && decl->elements[i].type < 17) {
                vs = NULL;
                break;
            }
    }
    d3d_gl_bind_targets(d);
    rhi_gles_apply_state(v, up == NULL || (a->flags & RHI_DRAW_UP_BIT));
    int attr_count;
    const int *attr_usage, *attr_index, *ps_types, *vs_types;
    uint32_t ps_samplers, vs_samplers;
    /* No shaders: the generated fixed-function pipeline. One shader: the
     * other half is generated inside d3d_shader_bind2. */
    if (!vs && !ps) {
        static int ff_usage[16], ff_index[16];
        if (!d3d_ff_bind(d, &attr_count, ff_usage, ff_index, &ps_samplers)) {
            if (up && __builtin_expect(rhi_gles_compare_pending, 0)) rhi_gles_compare_skip(RHI_GLES_SKIP_PROGRAM);
            return 0;
        }
        attr_usage = ff_usage;
        attr_index = ff_index;
        vs_samplers = 0;
    } else {
        if (!d3d_shader_bind2(d, vs, ps, bgra_of, &attr_count, &attr_usage, &attr_index, &ps_samplers, &vs_samplers,
                              &ps_types, &vs_types))
        {
            if (up && __builtin_expect(rhi_gles_compare_pending, 0)) rhi_gles_compare_skip(RHI_GLES_SKIP_PROGRAM);
            return 0;
        }
        float hx = v->viewport[2] ? 1.0f / (float)v->viewport[2] : 0.0f;
        float hy = v->viewport[3] ? 1.0f / (float)v->viewport[3] : 0.0f;
        int alpha_func = v->raster[15] ? (int)v->raster[25] : 8;
        d3d_shader_upload(d, hx, hy, alpha_func, (float)(v->raster[24] & 0xFF), ps ? srgb_mask(d, ps_samplers) : 0);
    }
    rhi_gl_sampler_uniforms(d);
    for (int s = 0; s < 16; ++s) if (ps_samplers & (1u << s)) bind_texture(d, s, (GLuint)s);
    for (int s = 0; s < 4; ++s) if (vs_samplers & (1u << s)) bind_texture(d, 16 + s, (GLuint)(16 + s));
    if (depth_trace_remaining) depth_trace_draw(d, ps_samplers, vs_samplers, shader_tag(vs), shader_tag(ps));
    if (up && __builtin_expect(rhi_gles_compare_pending, 0))
        rhi_gles_compare_plan(attr_count, attr_usage, attr_index, ps_samplers, vs_samplers);
    uint32_t first_vertex = 0, last_vertex = 0;
    if (up_vertices && !draw_vertex_bounds(NULL, up_indices, up_index32, start_vertex, vertex_count,
        indexed, base_vertex, start_index, &first_vertex, &last_vertex)) return 0;
    const d3d_vertex_element *elements[16];
    uint32_t stream_end[16] = {0}, stream_lo[16] = {0}, stream_bytes[16] = {0};
    int buffer_streams = 0, local_streams = 0;
    for (int i = 0; i < attr_count; ++i) {
        const d3d_vertex_element *e = elements[i] = rhi_gles_find_element(v, attr_usage[i], attr_index[i]);
        if (!e) continue;
        if (up_vertices && e->stream == 0) {
            if (e->type >= sizeof attr_bytes ||
                !rhi_up_fetch_valid(up_stride, up_vertex_bytes, e->offset, attr_bytes[e->type], last_vertex)) return 0;
            continue;
        }
        d3d_buffer *b = (d3d_buffer *)v->streams[e->stream];
        if (!b) continue;
        buffer_streams = 1;
        uint32_t end = e->offset + attr_bytes[e->type];
        if (end > stream_end[e->stream]) stream_end[e->stream] = end;
        if (b->dirty_pages) local_streams = 1;
    }
    /* UP data */
    uint32_t up_bytes = 0, up_ring_at = 0;
    GLuint up_buffer = 0;
    if (up_vertices) {
        up_bytes = up_vertex_bytes;
        /* UP data through the streaming ring: a glBufferData per draw made the Adreno driver
         * allocate (and later free) GPU memory with an ioctl each, a third of the frame's CPU
         * time in kernel calls on sprite- and particle-heavy scenes. */
        uint8_t *dst = ring_alloc(up_bytes, &up_ring_at);
        if (dst) {
            memcpy(dst, up_vertices, up_bytes);
            up_buffer = ring_buffer;
        } else {
            up_ring_at = 0;
            if (!up_vbo) glGenBuffers(1, &up_vbo);
            glBindBuffer(GL_ARRAY_BUFFER, up_vbo);
            glBufferData(GL_ARRAY_BUFFER, up_bytes, up_vertices, GL_STREAM_DRAW);
            up_buffer = up_vbo;
        }
    }
    uint32_t instances = (v->frequencies[0] & 0x40000000u) ? (v->frequencies[0] & 0x3FFFFFFFu) : 0;
    /* INSTANCEDATA also applies to a single instance: its element zero is
     * constant across vertices, matching Vulkan's instance-rate binding. */
    if (!instances) for (unsigned stream = 0; stream < 16; ++stream)
        if (v->frequencies[stream] & 0x80000000u) { instances = 1; break; }
    int vertex_bounds = up_vertices != NULL;
    if (!up_vertices && buffer_streams)
        vertex_bounds = draw_vertex_bounds((d3d_buffer *)v->indices, up_indices, up_index32,
            start_vertex, vertex_count, indexed, base_vertex, start_index, &first_vertex, &last_vertex);
    int32_t draw_base = (int32_t)base_vertex;
    local_streams = local_streams && !up_vertices && !up_indices && vertex_bounds &&
        draw_rebase(base_vertex, first_vertex, indexed, &draw_base);
    if (local_streams) for (unsigned stream = 0; stream < 16; ++stream) if (stream_end[stream]) {
        d3d_buffer *b = (d3d_buffer *)v->streams[stream];
        int instanced = instances && (v->frequencies[stream] & 0x80000000u);
        if (!draw_stream_range(b->size, v->offsets[stream], v->strides[stream], stream_end[stream],
            instanced ? 0 : first_vertex,
            instanced ? rhi_draw_instance_last(instances, v->frequencies[stream]) : last_vertex,
            &stream_lo[stream], &stream_bytes[stream])) { local_streams = 0; break; }
    }
    uint32_t sparse_bytes[16] = {0}, sparse_offsets[16] = {0};
    uint32_t sparse_count = local_streams && indexed ?
        draw_sparse_prepare(v, start_index, vertex_count, base_vertex, first_vertex, last_vertex,
                            instances, stream_end, stream_bytes, sparse_bytes, sparse_offsets) : 0;
    if (sparse_count) draw_base = 0;
    if (local_streams) memset(stream_ring, 0xFF, sizeof stream_ring);
    if (!local_streams) draw_base = (int32_t)base_vertex;
    else for (unsigned stream = 0; stream < 16; ++stream) if (stream_end[stream]) {
        d3d_buffer *b = (d3d_buffer *)v->streams[stream];
        if (sparse_count && sparse_bytes[stream]) {
            if (sparse_ring_at != UINT32_MAX) stream_ring[stream] = sparse_ring_at + sparse_offsets[stream];
            else draw_stream_upload(stream, sparse_bytes[stream], sparse_data + sparse_offsets[stream]);
            ++vb_upload_calls;
            vb_upload_bytes += sparse_bytes[stream];
            vb_upload_frame_bytes += sparse_bytes[stream];
        } else if (b->dirty_pages) {
            draw_stream_upload(stream, stream_bytes[stream], (const uint8_t *)GPTR(BUF_RT(b)->rt_shadow) + stream_lo[stream]);
            ++vb_upload_calls;
            vb_upload_bytes += stream_bytes[stream];
            vb_upload_frame_bytes += stream_bytes[stream];

        }
    }
    if (up && __builtin_expect(rhi_gles_compare_pending, 0) && local_streams) {
        for (unsigned s = 0; s < 16; ++s) if (stream_end[s]) {
            d3d_buffer *b = v->streams[s];
            uint32_t size = sparse_count && sparse_bytes[s] ? sparse_bytes[s] : b->dirty_pages ? stream_bytes[s] : 0;
            if (!size) continue;
            const uint8_t *data = stream_ring[s] != UINT32_MAX ? ring_map + stream_ring[s] :
                sparse_count && sparse_bytes[s] ? sparse_data + sparse_offsets[s] :
                (const uint8_t *)GPTR(BUF_RT(b)->rt_shadow) + stream_lo[s];
            rhi_gles_compare_upload(s, size, data, stream_ring[s]);
            if (sparse_count && sparse_bytes[s]) {
                uint64_t hash = UINT64_C(14695981039346656037);
                for (uint32_t i = 0; i < sparse_count; ++i)
                    hash = rhi_gles_bytes(hash, data + (size_t)i * v->strides[s], stream_end[s]);
                rhi_gles_qa_geometry.observed[s].hash = hash;
            }
        }
    }
    uint32_t want = 0;
    if (!attr_cache_ready) {
        for (int i = 0; i < 16; ++i) attr_cache[i].buffer = FB_UNKNOWN;
        attr_cache_ready = 1;
    }
    GLuint array_buffer = FB_UNKNOWN;
    for (int i = 0; i < attr_count; ++i) {
        const d3d_vertex_element *e = elements[i];
        if (!e) {
            if (attr_usage[i] == 10) glVertexAttrib4f((GLuint)i, 1, 1, 1, 1);
            else glVertexAttrib4f((GLuint)i, 0, 0, 0, 1);
            continue;
        }
        const attr_format *f = &attr_formats[e->type];
        uintptr_t offset;
        GLsizei stride;
        GLuint buffer;
        if (up_vertices && e->stream == 0) {
            buffer = up_buffer;
            offset = (uintptr_t)up_ring_at + e->offset;
            stride = (GLsizei)up_stride;
        } else {
            d3d_buffer *b = (d3d_buffer *)v->streams[e->stream];
            if (!b) { glVertexAttrib4f((GLuint)i, 0, 0, 0, 1); continue; }
            int instanced = instances && (v->frequencies[e->stream] & 0x80000000u);
            if (local_streams && (b->dirty_pages || (sparse_count && !instanced))) {
                if (stream_ring[e->stream] != UINT32_MAX) {
                    buffer = ring_buffer; offset = (uintptr_t)stream_ring[e->stream] + e->offset;
                } else {
                    buffer = stream_vbos[e->stream]; offset = e->offset;
                }
            } else {
                buffer_flush_vertices(b, (uint64_t)v->offsets[e->stream] + e->offset,
                    v->strides[e->stream], attr_bytes[e->type],
                    instanced ? 0 : first_vertex,
                    instanced ? rhi_draw_instance_last(instances, v->frequencies[e->stream]) : last_vertex,
                    instanced || vertex_bounds);
                buffer = b->gl;
                offset = (uintptr_t)v->offsets[e->stream] + e->offset;
                if (local_streams && !instanced) offset += (uintptr_t)first_vertex * v->strides[e->stream];
            }
            stride = (GLsizei)v->strides[e->stream];
        }
        attr_state *c = &attr_cache[i];
        if (c->buffer != buffer || c->size != f->size || c->type != f->type || c->norm != f->norm || c->stride != stride ||
            c->offset != offset) {
            if (array_buffer != buffer) { glBindBuffer(GL_ARRAY_BUFFER, buffer); array_buffer = buffer; }
            if (!stride) {
                /* The separate GLES 3.1 binding API preserves literal stride
                 * zero; glVertexAttribPointer instead means tightly packed. */
                glBindVertexBuffer((GLuint)i, buffer, (GLintptr)offset, 0);
                glVertexAttribFormat((GLuint)i, f->size, f->type, f->norm, 0);
                glVertexAttribBinding((GLuint)i, (GLuint)i);
            } else glVertexAttribPointer((GLuint)i, f->size, f->type, f->norm, stride, (const void *)offset);
            c->buffer = buffer; c->size = f->size; c->type = f->type; c->norm = f->norm; c->stride = stride; c->offset = offset;
        }
        GLuint divisor = (instances && (v->frequencies[e->stream] & 0x80000000u)) ?
            v->frequencies[e->stream] & 0x3FFFFFFFu : 0u;
        if (c->divisor != divisor) { glVertexAttribDivisor((GLuint)i, divisor); c->divisor = divisor; }
        want |= 1u << i;
    }
    for (int i = 0; i < 16; ++i) {
        uint32_t bit = 1u << i;
        if ((want & bit) && !(enabled_attribs & bit)) glEnableVertexAttribArray((GLuint)i);
        if (!(want & bit) && (enabled_attribs & bit)) glDisableVertexAttribArray((GLuint)i);
    }
    enabled_attribs = want;
    GLuint trace_query = 0;
    if (tracing(d)) {
        /* The first vertex as the draw reads it, and the transform constants. */
        const d3d_vertex_element *pe = rhi_gles_find_element(v, 0, 0);
        uint32_t index = start_vertex;
        if (indexed && !up_indices && v->indices) {
            d3d_buffer *ib = (d3d_buffer *)v->indices;
            uint32_t raw = 0, unit = ib->format == 102 ? 4u : 2u;
            rhi_gles_preview(&raw, unit, GPTR(BUF_RT(ib)->rt_shadow), ib->size, (uint64_t)start_index * unit);
            index = raw;
            index += base_vertex;
        }
        float pos[4] = { 0, 0, 0, 0 };
        if (pe && pe->type <= 3) {
            const uint8_t *vb = NULL;
            uint32_t stride = 0;
            uint64_t bytes = 0;
            if (up_vertices && pe->stream == 0) { vb = (const uint8_t *)up_vertices; stride = up_stride; bytes = up_bytes; }
            else if (v->streams[pe->stream]) {
                d3d_buffer *b = (d3d_buffer *)v->streams[pe->stream];
                if (v->offsets[pe->stream] <= b->size) {
                    vb = (const uint8_t *)GPTR(BUF_RT(b)->rt_shadow) + v->offsets[pe->stream];
                    bytes = b->size - v->offsets[pe->stream];
                }
                stride = v->strides[pe->stream];
            }
            rhi_gles_preview(pos, 4u * (pe->type + 1u), vb, bytes, (uint64_t)index * stride + pe->offset);
        }
        const float *c = &d->constants->data->vs_f[0][0];
        void_log("[trace]   v%u pos (%g %g %g %g) usage %u type %d; c0 (%g %g %g %g) c1 (%g %g %g %g) c2 (%g %g %g %g) c3 (%g %g %g %g)",
            index, pos[0], pos[1], pos[2], pos[3], pe ? pe->usage : 99, pe ? pe->type : -1, c[0], c[1], c[2], c[3], c[4], c[5],
            c[6], c[7], c[8], c[9], c[10], c[11], c[12], c[13], c[14], c[15]);
        char tex[256];
        size_t tn = 0;
        tex[0] = 0;
        for (int s2 = 0; s2 < 8; ++s2) {
            d3d_texture *t = (d3d_texture *)d->st.textures[s2];
            if (t && (ps_samplers & (1u << s2)))
                tn += (size_t)snprintf(tex + tn, sizeof tex - tn, " s%d=%ux%u/%u", s2, t->width, t->height, t->format);
        }
        uint32_t ck = (g_icall_trace_idx - 1) & (ICALL_TRACE_SIZE - 1);
        {
            d3d_decl *dd = (d3d_decl *)v->declaration;
            char dl[256];
            size_t dn = 0;
            dl[0] = 0;
            for (int i = 0; dd && i < dd->count && dn < sizeof dl - 24; ++i)
                dn += (size_t)snprintf(dl + dn, sizeof dl - dn, " %u.%u:t%u@%u", dd->elements[i].usage, dd->elements[i].usage_index,
                    dd->elements[i].type, dd->elements[i].offset);
            void_log("[trace]   decl%s (fvf %X, set vs %08X)", dl, d->st.fvf, shader_tag(v->vertex_shader));
        }
        void_log("[trace] draw from %08X prim %u count %u%s vs %08X ps %08X%s blend %u(%u,%u) z %u/%u/%u cull %u cw %X vp %u,%u %ux%u%s",
            g_icall_from[ck], primitive, vertex_count, indexed ? " indexed" : "", shader_tag(vs), shader_tag(ps), (!vs && !ps) ? " (ff)" : "",
            v->raster[27], v->raster[19], v->raster[20], v->raster[7], v->raster[14], v->raster[23], v->raster[22], v->raster[168],
            v->viewport[0], v->viewport[1], v->viewport[2], v->viewport[3], tex);
    }
    if (tracing(d)) {
        static int textures_traced;
        if (getenv("VOID_TRACE_TEXTURES") && textures_traced < 24) {
            d3d_texture *tt = (d3d_texture *)d->st.textures[0];
            if (tt && tt->rtype == D3DRTYPE_TEXTURE) {
                ++textures_traced;
                if (tt->surfaces && tt->surfaces[0]) trace_dump(d, tt->surfaces[0], "stage 0 texture");
            }
        }
        if (vs || ps) d3d_shader_trace();
        if (!vs && !ps) {
            /* Fixed function: the declaration, stage 0 and the first vertices. */
            d3d_decl *decl = (d3d_decl *)v->declaration;
            char line[512];
            size_t n = 0;
            for (int i = 0; decl && i < decl->count && n < sizeof line - 40; ++i)
                n += (size_t)snprintf(line + n, sizeof line - n, " [s%u+%u t%u u%u.%u]", decl->elements[i].stream,
                    decl->elements[i].offset, decl->elements[i].type, decl->elements[i].usage, decl->elements[i].usage_index);
            const uint32_t *t0 = d->st.tss[0], *t1 = d->st.tss[1];
            void_log("[trace]   ff decl%s fvf %X; ts0 op %u(%X,%X) a %u(%X,%X) tci %X ttf %X; ts1 op %u; lighting %u tf %08X",
                line, d->st.fvf, t0[1], t0[2], t0[3], t0[4], t0[5], t0[6], t0[11], t0[24], t1[1], v->raster[137], v->raster[60]);
            const uint8_t *vb = NULL;
            uint32_t stride = 0;
            uint64_t bytes = 0;
            if (up_vertices) { vb = (const uint8_t *)up_vertices; stride = up_stride; bytes = up_bytes; }
            else if (v->streams[0]) {
                d3d_buffer *b = (d3d_buffer *)v->streams[0];
                if (v->offsets[0] <= b->size) {
                    vb = (const uint8_t *)GPTR(BUF_RT(b)->rt_shadow) + v->offsets[0];
                    bytes = b->size - v->offsets[0];
                }
                stride = v->strides[0];
            }
            static int textures_dumped;
            d3d_texture *t0tex = (d3d_texture *)d->st.textures[0];
            if (t0tex && textures_dumped++ < 2 && t0tex->rtype == D3DRTYPE_TEXTURE)
                if (t0tex->surfaces && t0tex->surfaces[0]) trace_dump(d, t0tex->surfaces[0], "ff stage 0 texture");
            for (uint32_t v = 0; vb && v < 4 && v < vertex_count; ++v) {
                uint32_t w[8];
                float f[8];
                rhi_gles_preview(w, sizeof w, vb, bytes, ((uint64_t)start_vertex + v) * stride);
                memcpy(f, w, sizeof f);
                void_log("[trace]   v%u: %g %g %g %g | %08X %08X | %g %g", v, f[0], f[1], f[2], f[3], w[4], w[5], f[6], f[7]);
            }
        }
        GLint view[4], scissor[4], fb = 0, status = 0;
        GLfloat range[2];
        glGetIntegerv(GL_VIEWPORT, view);
        glGetIntegerv(GL_SCISSOR_BOX, scissor);
        glGetFloatv(GL_DEPTH_RANGE, range);
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &fb);
        status = (GLint)glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER);
        void_log("[trace]   gl viewport %d,%d %dx%d depth %g..%g scissor %s %d,%d %dx%d cull %d depth %d stencil %d blend %d fb %d status %04X",
            view[0], view[1], view[2], view[3], range[0], range[1], glIsEnabled(GL_SCISSOR_TEST) ? "on" : "off", scissor[0],
            scissor[1], scissor[2], scissor[3], glIsEnabled(GL_CULL_FACE), glIsEnabled(GL_DEPTH_TEST), glIsEnabled(GL_STENCIL_TEST),
            glIsEnabled(GL_BLEND), fb, status);
        GLint program = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        GLint af = glGetUniformLocation((GLuint)program, "vpAlphaFunc"), ar = glGetUniformLocation((GLuint)program, "vpAlphaRef");
        GLint afv = -1;
        GLfloat arv = -1;
        if (af >= 0) glGetUniformiv((GLuint)program, af, &afv);
        if (ar >= 0) glGetUniformfv((GLuint)program, ar, &arv);
        void_log("[trace]   alpha test rs %u func %u ref %u; program vpAlphaFunc %d vpAlphaRef %g", v->raster[15], v->raster[25],
            v->raster[24], afv, arv);
        if (getenv("VOID_DEBUG_NOALPHA") && af >= 0) glUniform1i(af, 8);
        raster_state_valid = 0;   /* Tracing can override the D3D raster state. */
        if (getenv("VOID_DEBUG_NODEPTH")) glDisable(GL_DEPTH_TEST);
        if (getenv("VOID_DEBUG_NOCULL")) glDisable(GL_CULL_FACE);
        if (getenv("VOID_TRACE_DIFF")) {
            free(trace_before);
            trace_before = NULL;
            if (!trace_read_rt0(d, &trace_before, &trace_before_w, &trace_before_h)) { free(trace_before); trace_before = NULL; }
        }
        glGenQueries(1, &trace_query);
        glBeginQuery(GL_ANY_SAMPLES_PASSED, trace_query);
    }
    gpu_profile_begin(d->frame);
    GLenum mode = gl_mode(primitive);
    if (indexed) {
        if (up_indices) {
            uint32_t index_bytes = vertex_count * (up_index32 ? 4u : 2u), index_at = 0;
            uint8_t *dst = ring_alloc(index_bytes, &index_at);
            GLuint element = ring_buffer;
            if (dst) memcpy(dst, up_indices, index_bytes);
            else {
                index_at = 0;
                if (!up_ibo) glGenBuffers(1, &up_ibo);
                element = up_ibo;
            }
            if (elem_buffer != element) { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, element); elem_buffer = element; }
            if (!dst) glBufferData(GL_ELEMENT_ARRAY_BUFFER, index_bytes, up_indices, GL_STREAM_DRAW);
            glDrawElements(mode, (GLsizei)vertex_count, up_index32 ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT,
                           (const void *)(uintptr_t)index_at);
            rhi_slice_gpu_draw();
        } else {
            d3d_buffer *ib = (d3d_buffer *)v->indices;
            if (!ib) {
                void_log("[gl] indexed draw without an index buffer");
                if (up && __builtin_expect(rhi_gles_compare_pending, 0)) rhi_gles_compare_skip(RHI_GLES_SKIP_INDEX);
                return 0;
            }
            uint64_t index_lo = (uint64_t)start_index * (ib->format == 102 ? 4u : 2u);
            uint64_t index_hi = index_lo + (uint64_t)vertex_count * (ib->format == 102 ? 4u : 2u);
            GLuint element = ib->gl;
            int compact = sparse_count || (ib->dirty_pages && index_hi <= ib->size);
            uint32_t compact_at = 0;
            if (compact) {
                const void *data = sparse_count ? (const void *)sparse_indices : (const uint8_t *)GPTR(BUF_RT(ib)->rt_shadow) + index_lo;
                uint32_t size = sparse_count ? vertex_count * 4u : (uint32_t)(index_hi - index_lo);
                uint8_t *dst = ring_alloc(size, &compact_at);
                if (dst) {
                    memcpy(dst, data, size);
                    element = ring_buffer;
                } else {
                    compact_at = 0;
                    draw_buffer_upload(&up_ibo, size, data);
                    element = up_ibo;
                }
                if (up && __builtin_expect(rhi_gles_compare_pending, 0))
                    rhi_gles_compare_upload(16, size, dst ? dst : data, dst ? compact_at : UINT32_MAX);
            } else if (index_hi <= ib->size) d3d_buffer_flush_range(ib, (uint32_t)index_lo, (uint32_t)index_hi);
            else d3d_buffer_flush(ib);
            if (elem_buffer != element) { glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, element); elem_buffer = element; }
            RhiGlesGeometry geometry = {first_vertex, last_vertex, sparse_count, compact_at, instances,
                vertex_bounds, local_streams, compact, draw_base};
            RhiGlesCall call = rhi_gles_lower(a, v, vertex_count, &geometry);
            if (up && __builtin_expect(rhi_gles_compare_pending, 0)) rhi_gles_compare_call(&call, &geometry);
            rhi_gles_issue(&call);
        }
    } else {
        RhiGlesGeometry geometry = {first_vertex, last_vertex, 0, 0, instances, vertex_bounds, local_streams, 0, draw_base};
        RhiGlesCall call = rhi_gles_lower(a, v, vertex_count, &geometry);
        if (up && __builtin_expect(rhi_gles_compare_pending, 0)) rhi_gles_compare_call(&call, &geometry);
        rhi_gles_issue(&call);
    }
    /* GL errors stay set until read: present checks once per frame, a traced
     * draw at once (a per-draw glGetError is a driver entry ~430 times a frame). */
    GLenum e = trace_query ? glGetError() : GL_NO_ERROR;
    if (e) {
        static int warned;
        if (warned++ < 20) void_log("[gl] draw error %04X (prim %u count %u indexed %d)", e, primitive, vertex_count, indexed);
    }
    if (trace_query) {
        glEndQuery(GL_ANY_SAMPLES_PASSED);
        GLuint passed = 0;
        glGetQueryObjectuiv(trace_query, GL_QUERY_RESULT, &passed);
        glDeleteQueries(1, &trace_query);
        GLint program = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &program);
        void_log("[trace]   samples passed: %s (program %d, error %04X)", passed ? "yes" : "NONE", program, e);
        uint8_t *after = NULL;
        uint32_t w = 0, h = 0;
        if (trace_before && trace_read_rt0(d, &after, &w, &h) && w == trace_before_w && h == trace_before_h) {
            uint32_t changed = 0, x0 = w, y0 = h, x1 = 0, y1 = 0;
            double sum_before = 0, sum_after = 0;
            for (uint32_t y = 0; y < h; ++y)
                for (uint32_t x = 0; x < w; ++x) {
                    const uint8_t *a = trace_before + 4 * ((size_t)y * w + x), *b = after + 4 * ((size_t)y * w + x);
                    if (a[0] != b[0] || a[1] != b[1] || a[2] != b[2]) {
                        ++changed;
                        sum_before += a[0] + a[1] + a[2];
                        sum_after += b[0] + b[1] + b[2];
                        if (x < x0) x0 = x;
                        if (y < y0) y0 = y;
                        if (x > x1) x1 = x;
                        if (y > y1) y1 = y;
                    }
                }
            if (changed)
                void_log("[trace]   changed %u px in (%u,%u)-(%u,%u), mean rgb %.1f -> %.1f", changed, x0, y0, x1, y1,
                    sum_before / (3.0 * changed), sum_after / (3.0 * changed));
            else
                void_log("[trace]   changed nothing");
        }
        free(after);
    }
    return 1;
}

/* Native UP retains the compact draw ABI and uses the held raster/resource
 * keys; only the inline geometry differs from ordinary native draws. */
static int rhi_gles_draw_up_record(d3d_device *d, const RhiUPRecord *up, uint32_t available)
{
    if (available >= sizeof(*up) && !up->draw.primitives) return 1;
    const uint8_t *vertices;
    const void *indices;
    if (!rhi_up_decode(up, available, &vertices, &indices)) return 0;
    RhiGlesUP input = {vertices, indices, up->stride, up->vertex_bytes, up->index32};
    if (__builtin_expect(rhi_trace_enabled, 0)) rhi_gles_route_count(1);
    return rhi_gles_draw_kernel(&up->draw, rhi_gles_bound_resources(d), &input,
        rhi_draw_vertex_count(&up->draw));
}

#endif
