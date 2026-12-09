/* Six review cases, each independently runnable against frozen production. */
static uint32_t fr14_create(unsigned cube,unsigned flags,int resolve,unsigned face)
{
    uint32_t src=0x900,out=0xa00;
    MEM32(src+8)=source_texture.com.guest;
    prepare(out,8);ARG(2)=cube?2:8;ARG(3)=cube?resolve?src+12:0:2;
    ARG(4)=cube?face:resolve?src+12:0;ARG(5)=flags;ARG(6)=0;
    if(cube)rhi_target_createcube();else rhi_target_create2d();
    assert(g_eax==out && g_esp==0x220);
    return MEM32(out);
}
static void fr14_fields(uint32_t ref,unsigned cube,int dedicated_)
{
    uint32_t base=ref-12,src=0x900,owned=MEM32(base+0x14);
    /* Literal offsets from the lifted constructors, not rhi_surface_wrap. */
    assert(MEM32(base+0x0c)==(cube?0:src));
    assert(MEM32(base+0x10)==(cube?src:0));
    assert(MEM32(base+0x14)==(dedicated_?owned:cube?0:src));
    assert(MEM32(base+0x18)==(cube && !dedicated_?src:0));
    if(dedicated_)assert(owned && owned!=src && MEM32(owned+4)==1 && MEM32(owned+8)==owned_texture.com.guest);
}
static void fr14_release(uint32_t ref) { prepare(ref,0);rhi_target_release(); }
int main(int argc,char **argv)
{
    assert(argc==2);unsigned test=(unsigned)atoi(argv[1]);
    MEM32(0x900+4)=1;MEM32(0x1d19f40+36*2)=1;
    device.rt[0]=&color;device.ds=&depth;set_default_viewport(&device,&color);
    rhi_mode=1;rhi_target_configure(1);
    if(test==1) {
        for(unsigned cube=0;cube<2;++cube) {
            uint32_t ref=fr14_create(cube,1,1,4);fr14_fields(ref,cube,1);
            /* CopyToResolveTarget, functions_0693.c:9349-9354: +0x14 gates copy. */
            uint32_t resolve=MEM32(ref-12+0x14);assert(resolve && MEM32(resolve+8)==owned_texture.com.guest);
            fr14_release(ref);assert(MEM32(0x904)==1 && !owned_texture.com.refs);
        }
    } else if(test==2) {
        uint32_t ref=fr14_create(0,3,0,0);
        /* functions_0693.c:7741-7782 passes flags & 2 to CreateRenderTarget;
         * d3d9_resource.c GetDesc reports exactly this retained field. */
        d3d_surface *s=host_or_null(MEM32(ref-4));
        assert(s->multisample==2 && s->width==8 && s->height==8 && s->format==1 && s->usage==1 && !s->pool);
        for(unsigned i=0;i<4;++i)assert(!MEM32(ref+4*i));
        fr14_release(ref);
    } else if(test==3) {
        for(unsigned cube=0;cube<2;++cube) {
            uint32_t ref=fr14_create(cube,0,1,4);fr14_fields(ref,cube,0);
            assert(MEM32(0x904)==3 && last_face==(cube?4:0));
            fr14_release(ref);assert(MEM32(0x904)==1 && !rhi_surface_find(ref));
        }
    } else if(test==4) {
        rhi_mode=2;rhi_target_configure(2);
        for(unsigned cube=0;cube<2;++cube)for(unsigned separate=0;separate<2;++separate)for(unsigned face=0;face<=6;++face) {
            uint64_t before=counts[RHI_TARGET_COMPARE],bad=counts[RHI_TARGET_MISMATCH];
            unsigned originals=original_creates;uint32_t ref=fr14_create(cube,separate,1,face);
            assert(original_creates==originals+1 && counts[RHI_TARGET_COMPARE]==before+1 && counts[RHI_TARGET_MISMATCH]==bad);
            fr14_fields(ref,cube,separate);fr14_release(ref);assert(!rhi_surface_find(ref));
            assert(counts[RHI_TARGET_MISMATCH]==bad);
        }
        uint32_t ref=fr14_create(0,3,0,0);fr14_release(ref);
        for(unsigned f=10;f<=24;++f) {
            if(f==15 || f==16)continue;
            fault=f;uint64_t before=counts[RHI_TARGET_MISMATCH];
            /* Face faults use an alias; allocation faults use a dedicated image. */
            prepare(0xa00,8);ARG(2)=2;ARG(3)=0x90c;ARG(4)=4;ARG(5)=f==11?0:1;ARG(6)=0;
            rhi_target_createcube();assert(counts[RHI_TARGET_MISMATCH]>before);
            fault=0;
        }
        ref=fr14_create(0,0,1,0);unsigned originals=original_refs;
        prepare(ref,0);rhi_target_addref();prepare(ref,0);rhi_target_refcount();assert(g_eax==2);
        fr14_release(ref);fr14_release(ref);assert(original_refs==originals+4 && !rhi_surface_find(ref));
        for(unsigned f=14;f<=16;++f) {
            ref=fr14_create(0,0,1,0);fault=f;uint64_t before=counts[RHI_TARGET_MISMATCH];
            if(f==16)fr14_release(ref);else { prepare(ref,0);rhi_target_addref(); }
            assert(counts[RHI_TARGET_MISMATCH]>before);fault=0;
        }
    } else if(test==5) {
        for(unsigned mode=0;mode<=1;++mode) {
            rhi_mode=mode;rhi_target_configure(mode);mode_reads=0;
            uint64_t before[RHI_TARGET_COUNTERS];memcpy(before,counts,sizeof before);
            for(unsigned i=0;i<1000;++i) { d3d_gl_clear(&device,0,0,7,0xff123456,.5f,7);drain(); }
            assert(!mode_reads && !memcmp(before,counts,sizeof before));
        }
        rhi_trace_enabled=1;rhi_target_configure(1);
        d3d_gl_clear(&device,0,0,7,0xff123456,.5f,7);drain();
        assert(counts[RHI_TARGET_COLOR_CLEAR]==1 && counts[RHI_TARGET_DEPTH_CLEAR]==1 && counts[RHI_TARGET_STENCIL_CLEAR]==1);
    } else if(test==6) {
        d3d_trace=1;d3d_gl_clear(&device,0,0,1,0xff123456,.5f,0);
        assert(!submitted.native);
        /* Route is queue-owned, even after the producer mode changes. */
        rhi_mode=0;rhi_target_configure(0);drain();assert(clear_events==1);
        d3d_trace=0;rhi_mode=1;rhi_target_configure(1);MEM32(0x17527a4)=0x437f0000;
        float c[]={.2f,.4f,.6f,1};memcpy(GPTR(0x800),c,16);d3d_trace=1;
        prepare(1,0x800);ARG(2)=0;ARG(3)=0x3f000000;ARG(4)=0;ARG(5)=0;
        rhi_target_clear();assert(!submitted.native);drain();assert(clear_events==2);
    } else abort();
    printf("FR14 finding %u: PASS\n",test);return 0;
}
