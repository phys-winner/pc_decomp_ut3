/* Real native owners, shared CPU/GPU payloads and production GLES comparison. */
int main(int argc, char **argv)
{
    assert(argc == 3); archive_dir = argv[1]; threaded = 0;
    assert(mmap(GPTR(0),0x2000000,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_FIXED,-1,0)==GPTR(0));
    device.com.guest=0x200; MEM32(0x30c)=device.com.guest;
    rhi_context_legacy(0x300,0x200,0x200,&device);
    rhi_shader_init(&mode,invalidate,rhi_set_bound_shader_state);
    uint32_t input=0x1000,out=0x2000,array=0x2100;
    const uint8_t ue[][5]={{0,0,3,0,0},{0,12,1,1,0}};
    for(unsigned i=0;i<2;++i)memcpy(GPTR(input+16*i),ue[i],5);
    MEM32(input+256)=2;
    mode=1;prepare(out,input,0,0,0);rhi_shader_decl_entry();
    uint32_t refs[3]={MEM32(out),0,0};
    for(unsigned pixel=0;pixel<2;++pixel) {
        MEM32(array)=load(argv[2],pixel?"ps.bin":"vs.bin");
        prepare(out,array,0,0,0);rhi_shader_stage_entry(pixel,pixel?sub_015929C0:sub_015928F0);
        refs[1+pixel]=MEM32(out);
    }
    prepare(out,refs[0],0,refs[1],refs[2]);rhi_shader_bss_entry();
    uint32_t bss=MEM32(out);prepare(bss,0,0,0,0);rhi_shader_bind_entry();
    assert(rhi_shader_lookup(refs[0]) && rhi_shader_lookup(refs[1]) && rhi_shader_lookup(refs[2]));
    float vertices[3][4]={{0,0,0,0},{1,0,0,0},{0,1,0,0}};uint16_t indices[]={0,1,2};
    RhiBuffer *vb=rhi_buffer_create(&device,0,sizeof vertices,0,0,1,vertices,sizeof vertices);
    RhiBuffer *ib=rhi_buffer_create(&device,1,sizeof indices,0,101,1,indices,sizeof indices);
    assert(vb && ib && rhi_buffer_find(vb->guest) && rhi_buffer_find(ib->guest));
    rhi_buffer_ref_set(&device.st.streams[0],vb->backend);rhi_buffer_ref_set(&device.st.indices,ib->backend);
    device.st.stream_stride[0]=16;device.st.stream_freq[0]=1;
    device.st.viewport[2]=640;device.st.viewport[3]=480;device.st.viewport_z[1]=1;
    device.st.rs[23]=4;device.st.rs[22]=1;device.st.rs[168]=15;
    hooks2_mode0(vb,ib);
    device.st.rs[22]=2;rhi_gles_state_changed(offsetof(d3d_state,rs[22]),4);
    RhiDrawRecord draw={4,1,0,0,0,3,RHI_DRAW_INDEXED_BIT,0};
    struct { RhiDrawRecord draw; uint16_t end[2]; } record={draw,{0,0}};
    compare_draw_args actual={0};RhiDrawBackendArgs a=rhi_draw_backend_args(&draw);
    actual.draw=(draw_args){a.primitive,a.start_vertex,a.vertex_count,a.prim_count,
        a.base_vertex,a.start_index,a.min_index,a.indexed,0,0,0,0,0};actual.num_vertices=draw.num_vertices;
    mode=2;rhi_trace_enabled=0;uint64_t before=hooks2_draw_mismatches;
    run_compare_candidate(&record);
    assert(rhi_gles_compare_pending);
    uint64_t native_hash=compare_candidate_hash,raster_hash=rhi_gles_compare_raster;
    assert(native_hash && native_hash!=UINT64_C(14695981039346656037));
    assert(raster_hash && raster_hash!=UINT64_C(14695981039346656037));
    unsigned calls_before=call_count;run_draw_compare(&actual);
    assert(call_count>calls_before && hooks2_draw_mismatches==before && !rhi_gles_compare_pending);
    assert(mismatches()==0 && buffer_counts.mismatches==0);
    /* A different, valid declaration between candidate and original must count. */
    run_compare_candidate(&record);
    d3d_decl bad=*(d3d_decl *)device.st.decl;bad.elements[0].offset=4;
    void *saved=device.st.decl;device.st.decl=&bad;run_draw_compare(&actual);device.st.decl=saved;
    assert(hooks2_draw_mismatches>before);
    /* Independent RH11 declaration oracle fault counts with tracing disabled. */
    fault=1;before=mismatches();prepare(out,input,0,0,0);rhi_shader_decl_entry();
    assert(mismatches()==before+1);fault=0;
    printf("PASS HOOKS2 mode-2 native VB/IB + decl/VS/PS GLES: native=%016llX raster=%016llX, 0 clean mismatches; injected declaration counted\n",
        (unsigned long long)native_hash,(unsigned long long)raster_hash);
    return 0;
}
