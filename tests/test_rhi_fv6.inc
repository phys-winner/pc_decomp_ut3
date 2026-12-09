/* FV6 probes execute the extracted production kernels and shared GL caches. */
static void test_fv6_retirement(void)
{
    setup();
    d3d_format d16={.bits=16,.depth=1}, d24={.bits=24,.depth=1,.stencil=1};
    d3d_surface depth={.fmt=&d16,.gl=77,.width=640,.height=480};
    device.ds=&depth; device.st.rs[52]=1;
    float bias=0.25f;memcpy(&device.st.rs[195],&bias,4);
    RhiDrawRecord a={4,1,0,0,0,0,0,0};
    assert(rhi_gl_draw_record(&device,&a));
    assert(!raster_state_held.depth[1] && raster_state_held.depth[2]);
    device.ds=NULL;d3d_gl_forget_surface(&depth);
    /* Same allocation address; the producer suppresses an identical target pointer. */
    depth.fmt=&d24;device.ds=&depth;device.fbo_dirty=1;
    assert(rhi_gl_draw_record(&device,&a));
    assert(raster_state_held.depth[1] && !raster_state_held.depth[2]);
    const Call *c=last_call("glPolygonOffset");assert(c && c->args[1]==float_bits(bias*16777215.0f));

    /* QA owns its held key across candidates and catches a stale direct cache. */
    setup();depth.fmt=&d16;device.ds=&depth;device.st.rs[52]=1;
    prepare_compare(a,0);exercise_compare_draw(a,0);
    raster_state_key old=raster_state_held;
    d3d_gl_forget_surface(&depth);depth.fmt=&d24;
    raster_state_held=old;raster_state_valid=1;rhi_gles_raster_dirty=0;
    rhi_gles_raster_device=&device;rhi_gles_bound_view=rhi_gles_resources(&device);rhi_gles_resources_dirty=0;
    uint64_t before=mismatches;prepare_compare(a,0);exercise_compare_draw(a,0);
    assert(mismatches>before);
}
static void test_fv6_retained_depth(void)
{
    for (int direct=0;direct<2;++direct) {
        setup();d3d_format zfmt={.bits=24,.depth=1,.stencil=1}, color={.internal=GL_RGBA8};
        d3d_surface z={.fmt=&zfmt,.gl=77,.width=640,.height=480};
        d3d_surface rt={.fmt=&color,.gl=88,.width=320,.height=240};
        d3d_texture t={.fmt=&zfmt,.gl=77,.target=GL_TEXTURE_2D,.levels=1};
        RhiDrawRecord a={4,1,0,0,0,0,0,0};device.ds=&z;device.rt[0]=&rt;
        assert(direct?rhi_gl_draw_record(&device,&a):legacy_draw(&a));
        assert(fb_depth.tex==77);
        device.ds=NULL;device.fbo_dirty=1;rhi_gles_state_changed(sizeof(d3d_state),0);
        call_count=0;assert(direct?rhi_gl_draw_record(&device,&a):legacy_draw(&a));
        assert(fb_depth.tex==77); /* Nonaliasing draws retain depth with no attachment calls. */
        assert(!last_call("glFramebufferTexture2D"));
        device.st.textures[0]=&t;
        call_count=0;assert(direct?rhi_gl_draw_record(&device,&a):legacy_draw(&a));
        assert(!fb_depth.tex && !fb_depth_point && !fb_depth_w && !fb_depth_h);
        const Call *detach=last_call("glFramebufferTexture2D");
        assert(detach && detach->args[1]==GL_DEPTH_STENCIL_ATTACHMENT && detach->args[3]==0);
        call_count=0;assert(direct?rhi_gl_draw_record(&device,&a):legacy_draw(&a));
        assert(!last_call("glFramebufferTexture2D"));
        device.ds=&z;device.st.textures[0]=NULL;device.fbo_dirty=1;
        rhi_gles_state_changed(sizeof(d3d_state),0);
        assert(direct?rhi_gl_draw_record(&device,&a):legacy_draw(&a));assert(fb_depth.tex==77);
    }
}
static void test_fv6_volume(void)
{
    setup();d3d_format fmt={0};
    d3d_texture t={.fmt=&fmt,.gl=80,.target=GL_TEXTURE_3D,.levels=1};
    device.st.textures[0]=&t;bind_texture(&device,0,0);
    device.st.textures[0]=NULL;call_count=0;bind_texture(&device,0,0);
    int cleared=0;for(unsigned i=0;i<call_count;++i)
        if(!strcmp(calls[i].name,"glBindTexture") && calls[i].args[0]==GL_TEXTURE_3D && !calls[i].args[1]) cleared=1;
    assert(cleared && !unit_tex[0] && !unit_target[0]);
    device.st.textures[0]=&t;bind_texture(&device,0,0);
    t.target=GL_TEXTURE_2D;t.gl=81;call_count=0;bind_texture(&device,0,0);
    cleared=0;for(unsigned i=0;i<call_count;++i)
        if(!strcmp(calls[i].name,"glBindTexture") && calls[i].args[0]==GL_TEXTURE_3D && !calls[i].args[1]) cleared=1;
    assert(cleared && unit_target[0]==GL_TEXTURE_2D && unit_tex[0]==81);
}
static void test_fv6_geometry(void)
{
    for (unsigned variant=0;variant<8;++variant) {
        setup();RhiDrawRecord a={4,2,0,0,0,0,RHI_DRAW_INDEXED_BIT,0};
        d3d_format tfmt={0};d3d_texture texture={.fmt=&tfmt,.gl=99,.target=GL_TEXTURE_3D,.levels=1};
        device.st.textures[0]=&texture;
        if(variant>=1 && variant!=6) buffers[0].dirty_pages=1;
        if(variant>=2) for(unsigned i=0;i<64;++i) index_data[i]=i%3==0?4:i%3==1?900:1800;
        if(variant==2) device.st.streams[1]=NULL;
        if(variant==3) device.st.stream_freq[1]=0x80000002u;
        if(variant==4) device.st.stream_stride[1]=0;
        if(variant==5) { a.flags=0;a.start=4; }
        if(variant==6) buffers[2].dirty_pages=1;
        if(variant==7) { device.st.stream_freq[1]=0x80000002u;ring_used=sizeof ring_data; }
        uint64_t before=mismatches;prepare_compare(a,0);exercise_compare_draw(a,0);
        assert(mismatches==before);
        if(variant>=1 && variant!=6) assert(rhi_gles_qa_geometry.geometry.local && rhi_gles_qa_geometry.observed[0].present);
        if(variant==2 || variant==3 || variant==7) assert(rhi_gles_qa_geometry.geometry.sparse_count==3);
        if(variant==6) assert(rhi_gles_qa_geometry.observed[16].present);
        /* Correct final call plus corrupted actual geometry must be rejected. */
        RhiGlesCall c=rhi_gles_lower(&a,&rhi_gles_compare_resources,rhi_draw_vertex_count(&a),&rhi_gles_qa_geometry.geometry);
        RhiGlesGeometry good=rhi_gles_qa_geometry.geometry;
        RhiGlesGeometry bogus=rhi_gles_qa_geometry.geometry;bogus.local=!bogus.local;bogus.sparse_count++;bogus.base++;
        RhiGlesCall bad=rhi_gles_lower(&a,&rhi_gles_compare_resources,rhi_draw_vertex_count(&a),&bogus);
        before=mismatches;rhi_gles_compare_call(&bad,&bogus);assert(mismatches>before);
        attr_cache[0].offset++;before=mismatches;rhi_gles_compare_call(&c,&good);assert(mismatches>before);attr_cache[0].offset--;
        unit_tex[0]=123;before=mismatches;rhi_gles_compare_call(&c,&good);assert(mismatches>before);unit_tex[0]=texture.gl;
        GLuint sampler=unit_sampler[0];unit_sampler[0]=0;before=mismatches;
        rhi_gles_compare_call(&c,&good);assert(mismatches>before);unit_sampler[0]=sampler;
        if(rhi_gles_qa_geometry.observed[0].present) {
            rhi_gles_qa_geometry.observed[0].hash^=1;before=mismatches;rhi_gles_compare_call(&c,&good);assert(mismatches>before);
            rhi_gles_qa_geometry.observed[0].hash^=1;
            if(rhi_gles_qa_geometry.observed[16].present) {
                rhi_gles_qa_geometry.observed[16].hash^=1;before=mismatches;
                rhi_gles_compare_call(&c,&good);assert(mismatches>before);rhi_gles_qa_geometry.observed[16].hash^=1;
            }
            unsigned uploaded=rhi_gles_qa_geometry.observed[16].present?16:0;
            rhi_gles_qa_geometry.observed[uploaded].at++;before=mismatches;rhi_gles_compare_call(&c,&good);assert(mismatches>before);
        }
    }
}
static void fv6_trace_log(const char *format, unsigned vertex, double a, double b, double c, double d,
    unsigned w4, unsigned w5, double f6, double f7)
{
    (void)format;(void)a;(void)b;(void)c;(void)d;
    if(vertex==2) assert(!w4 && !w5 && f6==0 && f7==0);
}
static void fv6_trace_payload(const uint8_t *vb, uint64_t bytes, uint32_t stride, uint32_t vertex_count, uint32_t start_vertex)
{
    (void)bytes;
    /* PRODUCTION_TRACE_LOOP */
}
static void test_fv6_preview(void)
{
    uint8_t *payload=malloc(48);assert(payload);memset(payload,0x55,48);
    fv6_trace_payload(payload,48,16,3,0);
    uint32_t words[8];rhi_gles_preview(words,sizeof words,payload,48,32);
    for(unsigned i=0;i<4;++i) assert(words[i]==0x55555555u);
    for(unsigned i=4;i<8;++i) assert(!words[i]);
    rhi_gles_preview(words,sizeof words,payload,48,47);assert(words[0]==0x55u && !words[1]);
    rhi_gles_preview(words,sizeof words,payload,48,UINT64_MAX);for(unsigned i=0;i<8;++i) assert(!words[i]);
    free(payload);
}
static void test_fv6_skips(void)
{
    setup();device.st.indices=NULL;RhiDrawRecord a={4,1,0,0,0,0,RHI_DRAW_INDEXED_BIT,0};
    uint64_t before=mismatches;prepare_compare(a,0);exercise_compare_draw(a,0);
    assert(mismatches==before && !rhi_gles_compare_pending);
    assert(!last_call("glDrawElementsBaseVertex") && !last_call("glDrawRangeElementsBaseVertex"));
    device.st.indices=&buffers[2];prepare_compare(a,0);
    before=mismatches;rhi_gles_compare_skip(RHI_GLES_SKIP_INDEX);assert(mismatches>before);
    setup();a.primitive=99;before=mismatches;prepare_compare(a,0);exercise_compare_draw(a,0);
    assert(mismatches==before && !rhi_gles_compare_pending);
}
static void test_fv6(void)
{
    test_fv6_retirement();test_fv6_retained_depth();test_fv6_volume();
    test_fv6_geometry();test_fv6_preview();test_fv6_skips();
    puts("PASS FV6 findings 1-7: retirement, retained alias, volume, QA caches/geometry/uploads/bindings, short trace payload, matching skips");
}
