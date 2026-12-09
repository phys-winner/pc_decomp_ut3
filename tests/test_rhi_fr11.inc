/* Five independently runnable review regressions. */
static void com_invoke(uint32_t guest, unsigned method, uint32_t a, uint32_t b)
{
    uint32_t vt = MEM32(guest); assert(vt);
    uint32_t thunk = MEM32(vt + 4*method); assert(thunk >= 0x1004 && thunk < 0x1400);
    prepare(guest,a,b,0,0); thunks[(thunk-0x1000)/4]();
}
static void fr11_vk_fault(shader_spv_module *m)
{
    if (fault == 6) ++m->pd.uniform_count;
    if (fault == 7) ++m->pd.sampler_count;
    if (fault == 8) ++m->pd.attribute_count;
    if (fault == 10) ++m->pd.constant_count;
    if (fault == 9) {
        uint32_t *code=(uint32_t *)m->pd.output;
        size_t words=(m->pd.output_len-sizeof(SpirvPatchTable))/4;
        int changed=0;
        for(size_t i=5;i<words;i+=code[i]>>16) {
            assert(code[i]>>16);
            if((code[i]&0xffff)==SpvOpDecorate && code[i]>>16==4 && code[i+2]==SpvDecorationLocation) {
                code[i+3]^=1;changed=1;break;
            }
        }
        assert(changed);
    }
}
static int fr11(int finding, char **argv)
{
    uint32_t input=0x1000,out=0x2000,array=0x2100;
    uint32_t vs=load(argv[2],"vs.bin"),ps=load(argv[2],"ps.bin");
    MEM32(input+256)=1; MEM8(input+2)=3;
    if (finding==1) {
        const uint8_t expected[8]={/* UE_USAGES */};
        for(unsigned u=0;u<8;++u) {
            MEM8(input+3)=u; MEM8(input+4)=3;
            prepare(out,input,0,0,0);rhi_shader_decl_entry();
            RhiShaderResource *r=rhi_shader_lookup(MEM32(out));assert(r);
            assert(r->payload.decl->elements[0].usage==expected[u]);
            assert(r->payload.decl->elements[0].usage_index==3);
            rhi_shader_ref(r,-1);
        }
        rhi_shader_forget_device(&device);drain();
    } else if (finding==2) {
        prepare(out,input,0,0,0);rhi_shader_decl_entry();uint32_t refs[3]={MEM32(out),0,0};
        MEM32(array)=vs;prepare(out,array,0,0,0);rhi_shader_vs_entry();refs[1]=MEM32(out);
        MEM32(array)=ps;prepare(out,array,0,0,0);rhi_shader_ps_entry();refs[2]=MEM32(out);
        prepare(out,refs[0],0,refs[1],refs[2]);rhi_shader_bss_entry();uint32_t bss=MEM32(out);
        prepare(bss,0,0,0,0);rhi_shader_bind_entry();
        void_fn getters[]={dev_GetVertexDeclaration,dev_GetVertexShader,dev_GetPixelShader};
        for(unsigned i=0;i<3;++i) {
            RhiShaderResource *r=rhi_shader_lookup(refs[i]);assert(r);
            unsigned before=r->payload.object->refs;
            prepare(device.com.guest,out,0,0,0);getters[i]();uint32_t guest=MEM32(out);
            assert(guest==r->guest && r->payload.object->refs==(int)before+1 && MEM32(guest));
            assert(void_com_host(guest)==r->payload.object);
            const uint8_t *iid=i==0?IID_IDirect3DVertexDeclaration9:i==1?IID_IDirect3DVertexShader9:IID_IDirect3DPixelShader9;
            memcpy(GPTR(0x2200),iid,16);com_invoke(guest,0,0x2200,0x2300);assert(g_eax==0 && MEM32(0x2300)==guest);
            com_invoke(guest,2,0,0);assert(g_eax==before+1);
            com_invoke(guest,3,0x2300,0);assert(MEM32(0x2300)==device.com.guest);--device.com.refs;
            com_invoke(guest,4,0,0x2300);
            uint32_t size=MEM32(0x2300);assert(size==(i? r->payload.shader->size:2));
            com_invoke(guest,4,0x3000,0x2300);assert(!g_eax);
            if(i)assert(!memcmp(GPTR(0x3000),r->payload.shader->bytecode,size));
            else {assert(MEM16(0x3008)==255 && MEM8(0x300c)==17);}
            com_invoke(guest,2,0,0);assert(g_eax==before);
            /* Actual generic setter/state-block ref adapter needs no probes. */
            void *slot=NULL;d3d_ref_set(&slot,r->payload.object);assert(r->payload.object->refs==(int)before+1);
            d3d_ref_set(&slot,NULL);assert(r->payload.object->refs==(int)before);
        }
        prepare(bss,0,0,0,0);rhi_shader_bss_remove();clear_state();
        /* Last release through a getter's vtable must remove native aliases. */
        rhi_shader_forget_device(&device);
        for(unsigned i=0;i<3;++i) {uint32_t guest=refs[i]-4;com_invoke(guest,2,0,0);assert(!g_eax && !rhi_shader_payload(guest));}
        drain();
    } else if(finding==3) {
        d3d_vk_active=1;mode=2;
        d3d_shader *shader=d3d_shader_create(&device,0,vs);assert(shader);
        vk_spirv_source src={0};uint64_t before=mismatches();
        assert(vk_load_source(shader,0,NULL,&src));assert(mismatches()==before);vk_free_source(&src);
        /* Pixel stage, runtime miss and BGRA variant also compare cleanly. */
        d3d_shader *pixel=d3d_shader_create(&device,1,ps);assert(pixel);
        assert(vk_load_source(pixel,0,NULL,&src));assert(mismatches()==before);vk_free_source(&src);
        run_shader_destroy(&pixel);
        const uint32_t mod[]={0xffff0300,0x05000051,0xa00f0000,0,0x3f800000,0,0x3f800000,0x02000001,0x800f0800,0xa0e40000,0xffff};
        uint32_t mod_guest=void_galloc(sizeof mod);memcpy(GPTR(mod_guest),mod,sizeof mod);
        pixel=d3d_shader_create(&device,1,mod_guest);assert(pixel);
        assert(vk_load_source(pixel,0,NULL,&src) && !src.from_archive);assert(mismatches()==before);
        vk_free_source(&src);run_shader_destroy(&pixel);
        assert(vk_load_source(shader,0,NULL,&src));
        vk_spirv_source variant={0};assert(vk_load_source(shader,1,src.meta,&variant));
        assert(mismatches()==before);vk_free_source(&variant);vk_free_source(&src);
        for(fault=6;fault<=10;++fault) {
            before=mismatches();assert(vk_load_source(shader,0,NULL,&src));
            assert(mismatches()==before+1);vk_free_source(&src);
        }
        fault=0;run_shader_destroy(&shader);drain();
    } else if(finding==4) {
        mode=2;
        prepare(out,input,0,0,0);rhi_shader_decl_entry();uint32_t refs[3]={MEM32(out),0,0};
        MEM32(array)=vs;prepare(out,array,0,0,0);rhi_shader_vs_entry();refs[1]=MEM32(out);
        MEM32(array)=ps;prepare(out,array,0,0,0);rhi_shader_ps_entry();refs[2]=MEM32(out);
        prepare(out,refs[0],0,refs[1],refs[2]);rhi_shader_bss_entry();uint32_t bss=MEM32(out);
        mode=1;rhi_trace_enabled=0;unsigned original_before=originals;
        prepare(bss,0,0,0,0);rhi_shader_bind_entry();assert(originals==original_before);
        unsigned before_dirty=dirty,before_com=com_calls;
        for(unsigned i=0;i<10000;++i) {prepare(bss,0,0,0,0);rhi_shader_bind_entry();}
        assert(originals==original_before && dirty==before_dirty && com_calls==before_com);
        prepare(bss,0,0,0,0);rhi_shader_bss_remove();clear_state();
        for(unsigned i=0;i<3;++i)void_com_release(void_com_host(refs[i]-4));
        void_com_release(void_com_host(refs[0]-4));drain();
    } else if(finding==5) {
        d3d_shader *shader=d3d_shader_create(&device,0,vs);assert(shader);
        uint64_t before[RHI_SHADER_COUNTERS],after[RHI_SHADER_COUNTERS];
        rhi_shader_counters(before);assert(rhi_shader_payload_equal(vs,0,shader));rhi_shader_counters(after);
        assert(after[RHI_SHADER_ARCHIVE_HITS]==before[RHI_SHADER_ARCHIVE_HITS] && after[RHI_SHADER_ARCHIVE_MISSES]==before[RHI_SHADER_ARCHIVE_MISSES]);
        /* Structurally valid GLSL record with unacceptable uniform metadata. */
        size_t size=sizeof(shader_archive_header)+sizeof(shader_archive_entry)+sizeof(shader_archive_record)+sizeof(shader_archive_uniform)+16;
        uint8_t *data=calloc(1,size);shader_archive_header *h=(void *)data;
        h->count=1;shader_archive_entry *e=(void *)(h+1);
        *e=(shader_archive_entry){shader_code_hash(shader->bytecode,shader->size),shader->size,0,sizeof *h+sizeof *e,size-sizeof *h-sizeof *e};
        shader_archive_record *r=(void *)(data+e->offset);r->uniform_count=1;r->output_bytes=16;
        shader_archive_uniform *u=(void *)(r+1);u->type=99;
        memcpy(u+1,"#version 310 es",16);
        shader_archive_map saved=glsl_archive;glsl_archive=(shader_archive_map){h,e,1};
        rhi_shader_counters(before);assert(!archive_shader(shader));rhi_shader_counters(after);
        assert(after[RHI_SHADER_ARCHIVE_HITS]==before[RHI_SHADER_ARCHIVE_HITS] && after[RHI_SHADER_ARCHIVE_MISSES]==before[RHI_SHADER_ARCHIVE_MISSES]+1);
        glsl_archive=saved;free(data);run_shader_destroy(&shader);drain();
    } else assert(0);
    puts("PASS FR11 review regression");return 0;
}
