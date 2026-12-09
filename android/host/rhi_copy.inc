/* RH15. Producer includes this after the typed surface index. The GLES TU
 * includes the consumer after gl_blit/gl_read_rgba. No live guest addresses
 * are published to the asynchronous consumer. */
#ifdef RHI_COPY_PRODUCER
extern void sub_015954C0(void), sub_01594D40(void), sub_004055A0(void);
/* +07C (01594270) is a PC no-op; +080 (01595480) performs shader lookups.
 * Neither entry is replaced: their observable guest effects stay lifted. */
static uint64_t rhi_copy_identity(d3d_surface *s)
{
    if (!s) return 0;
    if (s->container) {
        uint64_t h = rhi_refs_borrow(s->container->com.guest, (RhiRefKind)9);
        if (h) return h;
        return UINT64_C(0x8000000000000000) | s->container->com.guest;
    }
    return UINT64_C(0x4000000000000000) | s->com.guest;
}
static void rhi_copy_describe(RhiCopyRecord *a, d3d_surface *src, d3d_surface *dst)
{
    a->src = src; a->dst = dst;
    a->source = rhi_copy_identity(src); a->destination = rhi_copy_identity(dst);
    if (src) {
        a->source_format = src->format;
        a->source_face = src->face; a->source_level = src->level;
    }
    if (dst) {
        a->destination_format = dst->format;
        a->destination_face = dst->face; a->destination_level = dst->level;
    }
}
static void rhi_copy_check(const RhiCopyRecord *a, const RhiCopyRecord *b)
{
    rhi_copy_event(RHI_COPY_COMPARE, 1);
    if (!rhi_copy_equal(a, b)) rhi_copy_event(RHI_COPY_MISMATCH, 1);
}
/* The original shader's state mutations and lazy resource creation remain
 * necessary. A raw transfer is not a substitute for that guest orchestration.
 * Capture its actual UP producer in compare mode; never execute twice. */
static _Thread_local RhiCopyRecord *rhi_copy_expected;
static _Thread_local unsigned rhi_copy_observed;
static _Thread_local unsigned rhi_copy_transferred;
static int rhi_copy_blittable(const RhiCopyRecord *a)
{
    const d3d_surface *s=a->src,*d=a->dst;
    return s && d && s->container && d->container &&
        (s->container->usage & D3DUSAGE_RENDERTARGET) && (d->container->usage & D3DUSAGE_RENDERTARGET) && s->format == d->format &&
        (s->format == 21 || s->format == 113) && s->width == d->width && s->height == d->height &&
        a->sr[0] < a->sr[2] && a->sr[1] < a->sr[3] && a->sr[2] <= s->width && a->sr[3] <= s->height;
}
static int rhi_copy_draw_state(const d3d_device *d)
{
    const d3d_surface *dst=d->rt[0];
    return dst && dst!=d->backbuffer && !d->st.rs[7] && !d->st.rs[15] && !d->st.rs[27] &&
        d->st.rs[22]==1 && d->st.rs[8]==3 && !d->st.rs[152] && !d->st.rs[52] && !d->st.rs[174] && d->st.rs[168]==15 && !d->st.rs[194] && !d->st.ss[0][11] &&
        !d->st.viewport[0] && !d->st.viewport[1] && d->st.viewport[2]==dst->width && d->st.viewport[3]==dst->height;
}
static int rhi_copy_intercept_draw(d3d_device *d, const RhiDrawRecord *draw,
    uint32_t data, uint32_t stride, uint32_t indices, int index32)
{
    if (!rhi_copy_expected || rhi_copy_expected->path != RHI_COPY_BLIT || rhi_copy_transferred ||
        !rhi_copy_validate_up(d,rhi_copy_expected,draw,data,stride,indices,index32)) return 0;
    RhiCopyRecord actual=*rhi_copy_expected;
    if (!actual.src || d->st.textures[0] != actual.src->container || !rhi_copy_draw_state(d)) return 0;
    rhi_copy_describe(&actual,actual.src,d->rt[0]);
    if (!rhi_copy_equal(&actual,rhi_copy_expected) || !rhi_copy_submit_draw(&actual,draw,data,stride,indices,index32)) return 0;
    ++rhi_copy_transferred;
    return 1;
}
static void rhi_copy_observe_draw(d3d_device *d,const RhiDrawRecord *draw,
    uint32_t data,uint32_t stride,uint32_t indices,int index32)
{
    if (!rhi_copy_expected) return;
    RhiCopyRecord observed = {0};
    d3d_texture *texture = d->st.textures[0];
    d3d_surface source = {0};
    if (texture) {
        source.container=texture; source.format=texture->format;
        source.width=texture->width; source.height=texture->height;
    }
    rhi_copy_describe(&observed,texture?&source:NULL,d->rt[0]);
    /* Identity/format are observed from bound resources, not the candidate.
     * Unsupported shader/state/geometry is an expected retained draw. */
    const RhiCopyRecord *want=rhi_copy_expected;
    rhi_copy_event(RHI_COPY_COMPARE,1);
    if (observed.source!=want->source || observed.destination!=want->destination ||
        observed.source_format!=want->source_format || observed.destination_format!=want->destination_format ||
        observed.destination_face!=want->destination_face || observed.destination_level!=want->destination_level)
        rhi_copy_event(RHI_COPY_MISMATCH,1);
    if (want->path!=RHI_COPY_BLIT || !rhi_copy_draw_state(d) ||
        !rhi_copy_validate_up(d,want,draw,data,stride,indices,index32))
        rhi_copy_event(RHI_COPY_FALLBACK,1);
    ++rhi_copy_observed;
}
extern int rhi_token_active(void);
static void rhi_copy_read_legacy(uint32_t sp);
static int rhi_copy_token_mode(void) { return rhi_mode == 1 && rhi_token_active(); }
extern d3d_surface *rhi_copy_texture_surface(d3d_texture *t, uint32_t face);
extern void rhi_copy_fail(const char *routine, const char *reason, const RhiCopyRecord *a);
static void rhi_copy_resolve_lifted(const char *reason, d3d_surface *src, d3d_surface *dst)
{
    if (rhi_copy_token_mode()) {
        RhiCopyRecord a = {0};
        rhi_copy_describe(&a, src, dst);
        rhi_copy_fail("CopyToResolveTarget", reason, &a);
        return;
    }
    sub_015954C0();
}
static void rhi_copy_read_or_return(uint32_t sp)
{
    if (rhi_copy_token_mode()) { rhi_return(sp, 28, 0); return; }
    rhi_copy_read_legacy(sp);
}
void rhi_copy_to(void)
{
    uint32_t sp = g_esp;
    if (!rhi_mode || rhi_mode == 3 || (rhi_mode != 2 && !rhi_copy_draw_enabled && !rhi_copy_token_mode()) || !rhi_device(g_ecx)) { rhi_copy_resolve_lifted("context-or-mode-unavailable", NULL, NULL); return; }
    uint32_t ref = ARG(0);
    RhiSurface *view = rhi_surface_find(ref);
    if (!view) { rhi_copy_resolve_lifted("surface-unregistered", NULL, NULL); return; }
    uint32_t base = ref - 12, child = MEM32(base + 20);
    /* Exactly the early-return predicates at 01595506..01595519. They do
     * not touch FResolveParams, the device, stats, resources or the queue. */
    if (!child || (child == MEM32(base + 12) && !MEM32(base + 16))) {
        if (rhi_mode == 2) {
            sub_015954C0();
            rhi_copy_event(RHI_COPY_COMPARE, 1);
            if (g_esp != sp + 16 || g_eax != child) rhi_copy_event(RHI_COPY_MISMATCH, 1);
        } else rhi_return(sp, 12, child);
        rhi_copy_event(RHI_COPY_ALIASES, 1);
        return;
    }
    uint32_t destination = MEM32(base + 12), cube = MEM32(base + 16), params = ARG(2);
    if ((!destination && !cube) || (destination && cube)) { rhi_copy_resolve_lifted("invalid-resolve-children", view->surface, NULL); return; }
    d3d_texture *t = rhi_texture_resolve(MEM32((destination ? destination : cube) + 8));
    unsigned face = cube && params && MEM32(params) <= 5 ? MEM32(params) : 0;
    /* No new compatibility surface is allocated for diagnostics. The lifted
     * call will create it if required; the description uses a host-only view. */
    d3d_surface dst = {0};
    if (!t || face >= (unsigned)t->faces) { rhi_copy_resolve_lifted("resolve-texture-unavailable", view->surface, NULL); return; }
    dst.container = t; dst.face = face; dst.format = t->format;
    dst.width = t->width; dst.height = t->height;
    RhiCopyRecord expected = {.path = RHI_COPY_SHADER};
    rhi_copy_describe(&expected, view->surface, &dst);
    expected.sr[2] = expected.dr[2] = dst.width;
    expected.sr[3] = expected.dr[3] = dst.height;
    if (params && (int32_t)MEM32(params+4) >= 0 && (int32_t)MEM32(params+8) >= 0 &&
        (int32_t)MEM32(params+12) >= 0 && (int32_t)MEM32(params+16) >= 0)
        for (unsigned i = 0; i < 4; ++i) expected.sr[i] = expected.dr[i] = MEM32(params+4+4*i);
    if (rhi_copy_blittable(&expected) && !MEM32(child+12)) expected.path=RHI_COPY_BLIT;
    if (rhi_copy_token_mode()) {
        /* The diagnostic view above is stack-local. Only a persistent texture
         * view may cross the asynchronous queue boundary. It shares storage and
         * queue-ordered destruction with t; no COM/token interface is created. */
        d3d_surface *target = rhi_copy_texture_surface(t, face);
        if (!target) {
            rhi_copy_fail("CopyToResolveTarget", "resolve-view-unavailable", &expected);
            return;
        }
        rhi_copy_describe(&expected, view->surface, target);
        int copied = rhi_copy_submit(&expected);
        if (!copied) {
            rhi_copy_event(RHI_COPY_FALLBACK, 1);
            rhi_copy_fail("CopyToResolveTarget", "native-transfer-rejected", &expected);
            return;
        }
        rhi_return(sp, 12, copied ? child : 0);
        return;
    }
    rhi_copy_expected = &expected; rhi_copy_observed = 0; rhi_copy_transferred = 0;
    sub_015954C0(); /* original equivalent shader pass, native draw backends */
    rhi_copy_expected = NULL;
    if (rhi_mode == 2) {
        if (rhi_copy_observed != 1 || g_esp != sp + 16) {
            rhi_copy_event(RHI_COPY_COMPARE, 1); rhi_copy_event(RHI_COPY_MISMATCH, 1);
        }
    }
    if (!rhi_copy_transferred) {
        rhi_copy_event(RHI_COPY_COPIES, 1);
        rhi_copy_event(RHI_COPY_SHADERS, 1);
    }
}
/* Preserve UE's TArray<BYTE> allocator, capacity and alignment. The generated
 * body sets Num=0, reallocates when Max!=bytes, then appends each row. */
static uint32_t rhi_copy_array(uint32_t array, uint32_t bytes, uint32_t sp)
{
    MEM32(array + 4) = 0;
    if (MEM32(array + 8) != bytes) {
        uint32_t old = MEM32(array);
        MEM32(array + 8) = bytes;
        if (old || bytes) {
            if (!MEM32(0x01DAC458u)) sub_004055A0();
            g_ecx = MEM32(0x01DAC458u);
            uint32_t entry = MEM32(MEM32(g_ecx) + 8);
            g_esp = sp - 16;
            MEM32(g_esp) = RECOMP_RETADDR;
            MEM32(g_esp + 4) = old; MEM32(g_esp + 8) = bytes; MEM32(g_esp + 12) = 8;
            void_dispatch_find(entry)();
            MEM32(array) = g_eax;
        }
    }
    g_esp = sp;
    return MEM32(array);
}
static d3d_surface *rhi_copy_read_view(uint32_t ref, uint32_t face)
{
    RhiSurface *view=rhi_surface_find(ref);
    if (!view) return NULL;
    uint32_t base=ref-12,child=MEM32(base+12),cube=MEM32(base+16);
    if (!child && !cube) return view->surface;
    d3d_texture *t=rhi_texture_resolve(MEM32((cube?cube:child)+8));
    face=cube && face<=5 ? face : 0;
    return t && t->surfaces && face<(uint32_t)t->faces ? t->surfaces[face*t->levels] : NULL;
}
static void rhi_copy_read_legacy(uint32_t sp)
{
    uint32_t array=MEM32(sp+24),r[4]={MEM32(sp+8),MEM32(sp+12),MEM32(sp+16),MEM32(sp+20)};
    int compare=rhi_mode==2;
    RhiSurface *v=compare?rhi_surface_find(MEM32(sp+4)):NULL;
    d3d_surface *selected=v?rhi_copy_read_view(MEM32(sp+4),MEM32(sp+28)):NULL;
    int eligible=selected && v->surface->format==21 && selected->format==21 &&
        r[0]<=r[2] && r[1]<=r[3] && r[2]<selected->width && r[3]<selected->height;
    if (compare && eligible) { ++r[2];++r[3];rhi_copy_read_compare_begin(selected,r); }
    sub_01594D40(); /* exactly one lifted execution, including the GPU read */
    if (compare) {
        if (eligible) rhi_copy_read_compare_end(array,g_esp==sp+32);
        else {
            rhi_copy_event(RHI_COPY_FALLBACK,1);rhi_copy_event(RHI_COPY_COMPARE,1);
            if (g_esp!=sp+32) rhi_copy_event(RHI_COPY_MISMATCH,1);
        }
    }
    if (array) rhi_copy_event(RHI_COPY_READ_BYTES,MEM32(array+4));
}
void rhi_copy_read(void)
{
    uint32_t sp = g_esp;
    if (!rhi_mode || rhi_mode==3 || !rhi_device(g_ecx)) { rhi_copy_read_or_return(sp); return; }
    if (rhi_mode==2) { rhi_copy_read_legacy(sp); return; }
    RhiSurface *view = rhi_surface_find(ARG(0));
    if (!view || d3d_trace_active()) { rhi_copy_read_or_return(sp); return; }
    d3d_surface *s = view->surface;
    uint32_t base = ARG(0)-12, child = MEM32(base+12), cube = MEM32(base+16);
    if (child || cube) {
        d3d_texture *t = rhi_texture_resolve(MEM32((cube ? cube : child)+8));
        uint32_t face = cube && ARG(6) <= 5 ? ARG(6) : 0;
        if (!t || !t->surfaces || face >= (uint32_t)t->faces) { rhi_copy_read_or_return(sp); return; }
        s = t->surfaces[face*t->levels];
        /* Borrow an existing RH12 view; leave cold compatibility allocation to
         * the lifted path instead of manufacturing another guest interface. */
        if (!s) { rhi_copy_read_or_return(sp); return; }
    }
    /* 01594DDF accepts 21 and 113 only. Half-float min/max normalization and
     * guest pow/FColor conversion stay lifted until their exact ABI is moved. */
    int token_half = rhi_copy_token_mode() && s->fmt && view->surface->format == 113 && s->format == 113;
    if (!(view->surface->format == 21 && s->format == 21) && !token_half) { rhi_copy_read_or_return(sp); return; }
    if (s->multisample || s->pool != D3DPOOL_DEFAULT) { rhi_copy_read_or_return(sp); return; }
    uint32_t r[4] = {ARG(1), ARG(2), ARG(3), ARG(4)}, array = ARG(5);
    if (r[0] > r[2] || r[1] > r[3] || r[2] >= s->width || r[3] >= s->height || !array) {
        rhi_copy_read_or_return(sp); return;
    }
    ++r[2]; ++r[3]; /* guest maxima are inclusive */
    uint32_t row_pitch = token_half ? d3d_format_pitch(s->fmt, r[2] - r[0]) : (r[2] - r[0]) * 4;
    uint64_t bytes = (uint64_t)row_pitch * (r[3] - r[1]);
    if (!row_pitch || bytes > INT32_MAX) { rhi_copy_read_or_return(sp); return; }
    uint8_t *pixels = malloc((size_t)bytes);
    if (!pixels) void_fatal("Native readback exhausted host memory");
    if (!rhi_copy_read_rows(s, r, pixels, row_pitch, s->format)) {
        free(pixels); rhi_copy_read_or_return(sp); return;
    }
    uint32_t out = rhi_copy_array(array, (uint32_t)bytes, sp);
    if (!out) void_fatal("Native readback exhausted guest memory");
    memcpy(GPTR(out), pixels, (size_t)bytes); free(pixels);
    MEM32(array+4) = (uint32_t)bytes;
    /* The lifted final temporary surface Release returns zero. EAX is volatile
     * at this void ABI, and callers consume the TArray rather than EAX. */
    rhi_return(sp, 28, 0);
}
#else
int rhi_copy_draw_enabled; /* opt-in: the audited shader subset is deliberately narrow */
static uint64_t rhi_copy_counts[RHI_COPY_COUNTERS];
void rhi_copy_event(unsigned event, uint64_t amount)
{
    if (event < RHI_COPY_COUNTERS && (event >= RHI_COPY_COMPARE || rhi_trace_enabled))
        __atomic_fetch_add(&rhi_copy_counts[event], amount, __ATOMIC_RELAXED);
}
void rhi_copy_counters(uint64_t out[RHI_COPY_COUNTERS])
{
    for (unsigned i=0; i<RHI_COPY_COUNTERS; ++i)
        out[i] = __atomic_load_n(&rhi_copy_counts[i], __ATOMIC_RELAXED);
}
void rhi_copy_trace(void)
{
    if (!rhi_trace_enabled) return;
    uint64_t c[RHI_COPY_COUNTERS]; rhi_copy_counters(c);
    void_log("[rhi-copy] copies=%llu aliased-free=%llu blits=%llu shader-passes=%llu read-bytes=%llu waits=%llu compare=%llu mismatch=%llu fallback=%llu (cumulative)",
        (unsigned long long)c[0], (unsigned long long)c[1], (unsigned long long)c[2], (unsigned long long)c[3],
        (unsigned long long)c[4], (unsigned long long)c[5], (unsigned long long)c[6], (unsigned long long)c[7], (unsigned long long)c[8]);
}
int rhi_copy_equal(const RhiCopyRecord *a, const RhiCopyRecord *b)
{
    return a->source == b->source && a->destination == b->destination &&
        !memcmp(a->sr,b->sr,sizeof a->sr) && !memcmp(a->dr,b->dr,sizeof a->dr) &&
        a->source_format == b->source_format && a->destination_format == b->destination_format &&
        a->source_face == b->source_face && a->source_level == b->source_level &&
        a->destination_face == b->destination_face && a->destination_level == b->destination_level &&
        a->path == b->path && a->filter == b->filter;
}
static int rhi_copy_rect(d3d_surface *s, const uint32_t r[4])
{
    return s && r[0] < r[2] && r[1] < r[3] && r[2] <= s->width && r[3] <= s->height;
}
/* Audited Canvas pass-through subset: POSITION0 -> o0, TEXCOORD0 -> o1,
 * COLOR0 -> o2; PS samples s0 and multiplies by COLOR0. Exact tokens reject
 * constants, transforms, gamma, extra samples, alpha tests and all variants.
 * Stock Canvas variants have not been qualified; replacement defaults off. */
static int rhi_copy_shader(const d3d_device *d)
{
    static const uint32_t vs[]={0xfffe0300,0x0200001f,0x80000000,0x900f0000,
        0x0200001f,0x80000005,0x900f0001,0x0200001f,0x8000000a,0x900f0002,
        0x0200001f,0x80000000,0xe00f0000,0x0200001f,0x80000005,0xe00f0001,
        0x0200001f,0x8000000a,0xe00f0002,
        0x02000001,0xe00f0000,0x90e40000,0x02000001,0xe00f0001,0x90e40001,
        0x02000001,0xe00f0002,0x90e40002,0x0000ffff};
    static const uint32_t ps[]={0xffff0300,0x0200001f,0x80000005,0x90030000,
        0x0200001f,0x8000000a,0x900f0001,0x0200001f,0x90000000,0xa00f0800,
        0x03000042,0x800f0000,0x90e40000,0xa0e40800,
        0x03000005,0x800f0800,0x80e40000,0x90e40001,0x0000ffff};
    const d3d_shader *v=d->st.vs,*p=d->st.ps;
    return v && p && !v->pixel && p->pixel && v->bytecode && p->bytecode &&
        v->size==sizeof vs && p->size==sizeof ps &&
        !memcmp(v->bytecode,vs,sizeof vs) && !memcmp(p->bytecode,ps,sizeof ps);
}
int rhi_copy_validate_up(d3d_device *d,const RhiCopyRecord *copy,const RhiDrawRecord *draw,
    uint32_t data,uint32_t stride,uint32_t indices,int index32)
{
    RhiUPSpan span;
    if (draw->primitives!=2 || (draw->primitive!=4 && draw->primitive!=5) ||
        !rhi_up_guest_span(draw,data,stride,indices,index32,&span)) return 0;
    const d3d_decl *decl=d->st.decl;
    uint32_t uv=UINT32_MAX;
    if (!decl || !copy->src || !copy->dst || !rhi_copy_shader(d)) return 0;
    d3d_texture *t=copy->src->container;
    if (!t || t->rtype!=3 || t->faces!=1 || t->levels!=1 || t->lod || t->mips_dirty ||
        copy->src->multisample || copy->dst->multisample || copy->src->level || copy->src->face ||
        copy->dst->level || copy->sr[2]-copy->sr[0]!=copy->dr[2]-copy->dr[0] ||
        copy->sr[3]-copy->sr[1]!=copy->dr[3]-copy->dr[1]) return 0;
    const uint32_t *ss=d->st.ss[0];
    if (ss[1]!=3 || ss[2]!=3 || ss[3]!=3 || ss[5]!=1 || ss[6]!=1 || ss[7] || ss[8] || ss[9] || ss[11]) return 0;
    uint32_t pos=UINT32_MAX,color=UINT32_MAX;
    for (int i=0;i<decl->count;++i) {
        const d3d_vertex_element *e=&decl->elements[i];
        if (e->stream || e->method || e->usage_index) return 0;
        if (e->type==1 && e->usage==5) uv=e->offset;
        else if (e->type==3 && e->usage==0) pos=e->offset;
        else if (e->type==4 && e->usage==10) color=e->offset;
        else return 0;
    }
    if (decl->count!=3 || pos==UINT32_MAX || color==UINT32_MAX || (uint64_t)pos+16>stride ||
        (uint64_t)color+4>stride || uv==UINT32_MAX || (uint64_t)uv+8>stride) return 0;
    unsigned corners[6],mask=0;
    for (unsigned i=0;i<span.elements;++i) {
        uint32_t index=i;
        if (draw->flags & RHI_DRAW_INDEXED_BIT) {
            index=0;
            memcpy(&index,(const uint8_t *)GPTR(indices)+(size_t)i*(index32?4:2),index32?4:2);
        }
        float value[2];
        memcpy(value,(const uint8_t *)GPTR(data)+(size_t)index*stride+uv,8);
        float position[4];uint32_t rgba;
        memcpy(position,(const uint8_t *)GPTR(data)+(size_t)index*stride+pos,16);
        memcpy(&rgba,(const uint8_t *)GPTR(data)+(size_t)index*stride+color,4);
        if (rgba!=UINT32_MAX || position[3]!=1 || !isfinite(position[2]) || position[2]<0 || position[2]>1) return 0;
        unsigned corner=0;
        for (unsigned j=0;j<2;++j) {
            float texel=value[j]*(j?copy->src->height:copy->src->width);
            /* The allowlisted VS passes clip coordinates through. D3D9 pixel
             * centres are integers; Canvas edges sit at (texel - 0.5). Pair
             * every position with its UV, so flips/translation/clipping fail. */
            float screen=(j ? 1-position[j] : position[j]+1)*.5f*d->st.viewport[j+2]+d->st.viewport[j];
            float destination=copy->dr[j]+texel-copy->sr[j]-.5f;
            if (!isfinite(texel) || !isfinite(screen) || fabsf(screen-destination)>.0001f) return 0;
            if (fabsf(texel-copy->sr[j])<=.001f) continue;
            if (fabsf(texel-copy->sr[j+2])>.001f) return 0;
            corner|=1u<<j;
        }
        corners[i]=corner;mask|=1u<<corner;
    }
    if (mask!=15) return 0;
    /* Both triangles must meet on the rectangle's diagonal. Bounding UVs alone
     * also accept overlapping triangles with a missing half of the image. */
    unsigned shared=0;
    const unsigned tri[6]={0,1,2,draw->primitive==5?2:3,draw->primitive==5?1:4,draw->primitive==5?3:5};
    for (unsigned i=0;i<3;++i) for (unsigned j=3;j<6;++j)
        if (corners[tri[i]]==corners[tri[j]]) shared|=1u<<corners[tri[i]];
    return shared==6 || shared==9;
}
typedef struct { RhiCopyRecord copy; uint32_t bytes; RhiUPRecord up; } RhiCopyDraw;
static void rhi_copy_draw_run(void *data)
{
    RhiCopyDraw *a=data;
    GLint query=0;
    int keep=d3d_vk_active ? rhi_vk_copy_keep_draw(RDEV) : 0;
    if (!d3d_vk_active) { glGetQueryiv(GL_ANY_SAMPLES_PASSED_CONSERVATIVE,GL_CURRENT_QUERY,&query);keep=!!query; }
    if (!keep) {
        if (d3d_vk_active) { if (rhi_vk_copy_record(&a->copy)) return; }
        else { gl_blit(a->copy.src,a->copy.sr,a->copy.dst,a->copy.dr,a->copy.filter);rhi_copy_event(RHI_COPY_BLITS,1);return; }
    }
    rhi_copy_event(RHI_COPY_FALLBACK,1);
    if (d3d_vk_active) (void)rhi_vk_draw_up_record(RDEV,&a->up,a->bytes);
    else (void)rhi_gles_draw_up_record(RDEV,&a->up,a->bytes);
}
int rhi_copy_submit_draw(const RhiCopyRecord *copy,const RhiDrawRecord *draw,
    uint32_t data,uint32_t stride,uint32_t indices,int index32)
{
    RhiUPSpan span;
    d3d_surface *src=copy->src,*dst=copy->dst;
    if (!rhi_up_guest_span(draw,data,stride,indices,index32,&span) ||
        !rhi_copy_rect(src,copy->sr) || !rhi_copy_rect(dst,copy->dr) ||
        !src->fmt || !dst->fmt || src->format!=dst->format ||
        (src->format!=21 && src->format!=113) || !src->container || !dst->container ||
        src->container==dst->container || !(src->container->usage&D3DUSAGE_RENDERTARGET) ||
        !(dst->container->usage&D3DUSAGE_RENDERTARGET)) return 0;
    d3d_rt_sync_state(g_d3d_device);
    RhiCopyDraw *a=d3d_rt_begin(rhi_copy_draw_run,offsetof(RhiCopyDraw,up)+span.bytes);
    a->copy=*copy;a->bytes=span.bytes;
    rhi_up_pack(&a->up,draw,data,stride,indices,index32,&span);
    d3d_rt_commit();
    rhi_copy_event(RHI_COPY_COPIES,1);
    return 1;
}
/* Compare one lifted read at its existing synchronous staging boundary. Only
 * mode 2 allocates/copies this QA snapshot; it never schedules a second read. */
static _Thread_local struct {
    d3d_surface *source; uint32_t rect[4]; uint8_t *pixels; size_t bytes;
    unsigned observed; int mismatch,armed;
} rhi_copy_read_qa;
void rhi_copy_read_compare_begin(d3d_surface *s,const uint32_t r[4])
{
    rhi_copy_read_qa.source=s;memcpy(rhi_copy_read_qa.rect,r,16);
    rhi_copy_read_qa.bytes=(size_t)(r[2]-r[0])*(r[3]-r[1])*4;
    rhi_copy_read_qa.pixels=malloc(rhi_copy_read_qa.bytes);
    rhi_copy_read_qa.observed=0;rhi_copy_read_qa.mismatch=!rhi_copy_read_qa.pixels;rhi_copy_read_qa.armed=1;
}
void rhi_copy_read_observe(d3d_surface *s,uint32_t mem,uint32_t pitch)
{
    if (!rhi_copy_read_qa.armed) return;
    ++rhi_copy_read_qa.observed;
    const uint32_t *r=rhi_copy_read_qa.rect;
    if (s!=rhi_copy_read_qa.source || s->format!=21 || r[2]>s->width || r[3]>s->height ||
        pitch<(uint64_t)s->width*4 || (uint64_t)mem+(uint64_t)pitch*s->height>UINT32_MAX ||
        !void_vm_readable(mem,pitch*s->height)) { rhi_copy_read_qa.mismatch=1;return; }
    if (rhi_copy_read_qa.pixels) for (uint32_t y=r[1];y<r[3];++y)
        memcpy(rhi_copy_read_qa.pixels+(size_t)(y-r[1])*(r[2]-r[0])*4,GPTR(mem+y*pitch+r[0]*4),(r[2]-r[0])*4);
}
void rhi_copy_read_compare_end(uint32_t array,int abi)
{
    size_t n=rhi_copy_read_qa.bytes;
    int bad=!abi || rhi_copy_read_qa.mismatch || rhi_copy_read_qa.observed!=1 || !array ||
        MEM32(array+4)!=n || MEM32(array+8)!=n || !void_vm_readable(MEM32(array),(uint32_t)n);
    if (!bad && memcmp(GPTR(MEM32(array)),rhi_copy_read_qa.pixels,n)) bad=1;
    rhi_copy_event(RHI_COPY_COMPARE,1);if (bad) rhi_copy_event(RHI_COPY_MISMATCH,1);
    free(rhi_copy_read_qa.pixels);rhi_copy_read_qa.armed=0;
}
static const char *rhi_copy_surface_kind(const d3d_surface *s)
{
    if (!s) return "null";
    if (!s->container) return "surface";
    switch (s->container->rtype) {
    case 3: return "texture2d";
    case 4: return "volume";
    case 5: return "cube";
    default: return "unknown-texture";
    }
}
void rhi_copy_fail(const char *routine, const char *reason, const RhiCopyRecord *a)
{
    const d3d_surface *s = a->src, *d = a->dst;
    void_fatal("[rhi-copy] %s: %s src-kind=%s fmt=%u size=%ux%u face=%u level=%u samples=%u id=%016llX dst-kind=%s fmt=%u size=%ux%u face=%u level=%u samples=%u id=%016llX sr=(%u,%u,%u,%u) dr=(%u,%u,%u,%u) path=%u filter=%u",
        routine, reason, rhi_copy_surface_kind(s), s ? s->format : 0,
        s ? s->width : 0, s ? s->height : 0, s ? s->face : 0, s ? s->level : 0,
        s ? s->multisample : 0, (unsigned long long)a->source,
        rhi_copy_surface_kind(d), d ? d->format : 0, d ? d->width : 0, d ? d->height : 0,
        d ? d->face : 0, d ? d->level : 0, d ? d->multisample : 0,
        (unsigned long long)a->destination, a->sr[0], a->sr[1], a->sr[2], a->sr[3],
        a->dr[0], a->dr[1], a->dr[2], a->dr[3], a->path, a->filter);
}
static void rhi_copy_run(void *data)
{
    const RhiCopyRecord *a = data;
    if (d3d_vk_active) {
        if (!rhi_vk_copy_record(a))
            rhi_copy_fail("rhi_copy_run/CopyToResolveTarget", "Native Vulkan copy has no valid transfer path", a);
        return;
    }
    rhi_copy_event(RHI_COPY_BLITS,1);
    gl_blit(a->src,a->sr,a->dst,a->dr,a->filter);
}
int rhi_copy_submit(const RhiCopyRecord *a)
{
    d3d_surface *s=a->src,*d=a->dst;
    if (!rhi_copy_rect(s,a->sr) || !rhi_copy_rect(d,a->dr) || !s->fmt || !d->fmt ||
        s->format != d->format || s->fmt->block_bytes || s->fmt->depth != d->fmt->depth ||
        (s->container && !(s->container->usage & D3DUSAGE_RENDERTARGET)) !=
        (d->container && !(d->container->usage & D3DUSAGE_RENDERTARGET)) ||
        a->source_face != s->face || a->source_level != s->level ||
        a->destination_face != d->face || a->destination_level != d->level) return 0;
    int same_image = s == d || (s->container && s->container == d->container);
    if (same_image && s->face == d->face && s->level == d->level) {
        if (memcmp(a->sr,a->dr,sizeof a->sr)) return 0; /* overlapping transfer needs scratch */
        rhi_copy_event(RHI_COPY_ALIASES,1); return 1;
    }
    /* GLES depth/stencil blits require matching extents and storage format. */
    if (s->fmt->depth && (a->sr[2]-a->sr[0] != a->dr[2]-a->dr[0] ||
        a->sr[3]-a->sr[1] != a->dr[3]-a->dr[1])) return 0;
    if (g_d3d_device) d3d_rt_sync_state(g_d3d_device);
    if (d3d_rt_executing()) rhi_copy_run((void *)a);
    else d3d_rt_call(rhi_copy_run,a,sizeof *a);
    rhi_copy_event(RHI_COPY_COPIES,1);
    return 1;
}
typedef struct { d3d_surface *surface; uint32_t rect[4],pitch,format; void *out; int ok; } RhiCopyRead;
static void rhi_copy_read_run(void *data)
{
    RhiCopyRead *a=data;
    uint32_t w=a->rect[2]-a->rect[0],h=a->rect[3]-a->rect[1];
    float *rgba=malloc((size_t)w*h*16);
    if (!rgba) return;
    if (gl_read_rgba(a->surface,a->rect,rgba)) {
        a->ok=1;
        for (uint32_t y=0;y<h;++y)
            if (!d3d_format_encode(a->format,rgba+(size_t)y*w*4,w,(uint8_t *)a->out+(size_t)y*a->pitch)) {
                a->ok=0; break;
            }
    }
    free(rgba);
}
int rhi_copy_read_rows(d3d_surface *s,const uint32_t r[4],void *out,uint32_t pitch,uint32_t format)
{
    const d3d_format *f=d3d_format_find(format);
    if (!rhi_copy_rect(s,r) || s->multisample || !f || f->block_bytes || !out ||
        pitch < d3d_format_pitch(f,r[2]-r[0]) ||
        (uint64_t)(r[2]-r[0])*(r[3]-r[1]) > SIZE_MAX/16) return 0;
    RhiCopyRead a={s,{r[0],r[1],r[2],r[3]},pitch,format,out,0};
    if (g_d3d_device) d3d_rt_sync_state(g_d3d_device);
    if (d3d_rt_executing()) rhi_copy_read_run(&a);
    else { rhi_copy_event(RHI_COPY_WAITS,1); d3d_rt_sync(rhi_copy_read_run,&a); }
    if (a.ok) rhi_copy_event(RHI_COPY_READ_BYTES,(uint64_t)d3d_format_pitch(f,r[2]-r[0])*(r[3]-r[1]));
    return a.ok;
}
#endif
