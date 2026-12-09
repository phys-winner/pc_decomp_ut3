/* Expectations use D3D9 UpdateTexture/UpdateSurface, D3D9 dirty-region rules,
 * Vulkan BC edge rules and the literal lifted destructor writes in 0693.c. */
static d3d_texture *fr12_texture(unsigned type,unsigned w,unsigned h,unsigned depth,
    unsigned levels,unsigned usage,unsigned format,unsigned pool)
{
    d3d_texture *t=d3d_texture_new(&device,type,w,h,depth,levels,usage,format,pool);
    assert(t);
    d3d_wrap_texture(t);
    drain();
    return t;
}

static void fr12_level(d3d_texture *t,unsigned face,unsigned level,const uint8_t *data,unsigned bytes)
{
    assert(t->sysmem);
    unsigned i=face*t->levels+level;
    if(!t->sysmem[i])t->sysmem[i]=void_galloc(bytes);
    memcpy(GPTR(t->sysmem[i]),data,bytes);
}

static void fr12_release(d3d_texture *src,d3d_texture *dst)
{
    void_com_release(&src->com);
    void_com_release(&dst->com);
    drain();
}

static void fr12_enable_cache(void)
{
    cache_hit=1;
    d3d_gl_limits.astc_ldr=1;
    cached.gl_format=TVTX_GL_ASTC_4x4;
    /* Literal DXT1 8x8, 4x4, 2x2, 1x1 level sizes: 32, 8, 8, 8. */
    for(unsigned i=0;i<56;++i)cache_raw[i]=(uint8_t)(i+0x30);
    for(unsigned i=0;i<112;++i)cache_encoded[i]=(uint8_t)(i+0x80);
}

static void fr12_cache_source(d3d_texture *t,int custom)
{
    uint8_t other[8]={0xfa,0x04,0xa0,0x83,0x67,0x16,0x6a,0x3c};
    fr12_level(t,0,0,cache_raw,32);
    fr12_level(t,0,1,custom?other:cache_raw+32,8);
    fr12_level(t,0,2,cache_raw+40,8);
    fr12_level(t,0,3,cache_raw+48,8);
}

static void fr12_f1(void)
{
    unsigned format=FOURCC('D','X','T','1');
    fr12_enable_cache();
    for(unsigned type=3;type<=5;type+=2) {
        d3d_texture *src=fr12_texture(type,8,8,1,4,0,format,2);
        d3d_texture *dst=fr12_texture(type,8,8,1,4,0,format,0);
        if(type==5) {
            uint8_t other_face[8]={0x77,0x6a,0xff,0x29,0x08,0x80,0x70,0xef};
            d3d_texture_upload_level(dst,5,1,other_face,8);
            drain();
        }
        fr12_cache_source(src,1);
        assert(!update_texture(src,dst));
        assert(!dst->cache_active);
        drain();
        unsigned storage=dst->gl, lr=0x92000;
        /* Dirty only level 0. The lower custom mip and cube face 5 survive. */
        assert(!rhi_texture_lock(src,0,0,lr,0,D3DLOCK_NO_DIRTY_UPDATE));
        assert(!rhi_texture_unlock(src,0,0));
        texture_dirty(src,0,0,NULL);
        assert(!update_texture(src,dst));
        assert(!dst->cache_active && !dst->native && qcount==1 && "FR12 F1 cache promotion");
        const texture_upload_args *record=queue[0].args;
        assert(record->face==0 && record->level==0 && record->w==8 && record->h==8);
        drain();
        assert(dst->gl==storage);
        /* Even a fully verified face cannot replace the other raw cube face. */
        fr12_cache_source(src,0);
        assert(!texture_add_dirty(src,0,0));
        assert(!update_texture(src,dst));
        assert(dst->cache_active==(type==3));
        drain();
        if(type==5)assert(dst->gl==storage);
        fr12_release(src,dst);
    }
}

static void fr12_f2(void)
{
    unsigned format=FOURCC('D','X','T','1');
    d3d_vk_active=raw_bc=1;
    d3d_surface *src=d3d_surface_new(&device,2,2,format,0,2,0);
    d3d_texture *dst=fr12_texture(3,8,8,1,3,0,format,0);
    d3d_surface *top=texture_surface_view(dst,0,0), *tail=texture_surface_view(dst,0,2);
    assert(update_surface(src,0,top,0)==D3D_OK && !qcount && "FR12 F2 interior BC extent");
    assert(update_surface(src,0,tail,0)==D3D_OK && qcount==1);
    drain();
    d3d_surface *sys=d3d_surface_new(&device,8,8,21,0,2,0);
    d3d_surface *ms=d3d_surface_new(&device,8,8,21,D3DUSAGE_RENDERTARGET,0,2);
    d3d_surface *plain=d3d_surface_new(&device,8,8,21,0,0,0);
    d3d_surface *depth_src=d3d_surface_new(&device,8,8,75,0,2,0);
    d3d_surface *depth_dst=d3d_surface_new(&device,8,8,75,D3DUSAGE_DEPTHSTENCIL,0,0);
    drain();
    assert(update_surface(sys,0,ms,0)==D3D_OK && !qcount);
    sys->multisample=2;
    assert(update_surface(sys,0,plain,0)==D3D_OK && !qcount);
    sys->multisample=0;
    sys->pool=3;
    assert(update_surface(sys,0,plain,0)==D3D_OK && !qcount);
    sys->pool=2;
    plain->pool=1;
    assert(update_surface(sys,0,plain,0)==D3D_OK && !qcount);
    plain->pool=0;
    assert(update_surface(depth_src,0,depth_dst,0)==D3D_OK && !qcount);
    d3d_surface *wide=d3d_surface_new(&device,8,8,format,0,2,0);
    unsigned rect=0x94000;
    MEM32(rect)=MEM32(rect+4)=0;MEM32(rect+8)=MEM32(rect+12)=2;
    assert(update_surface(wide,rect,tail,0)==D3D_OK && !qcount); /* source interior */
    d3d_texture *npot=fr12_texture(3,6,6,1,1,0,format,0);
    d3d_surface *edge=texture_surface_view(npot,0,0);
    unsigned point=0x94020;
    MEM32(point)=MEM32(point+4)=4;
    assert(update_surface(src,0,edge,point)==D3D_OK && qcount==1);
    drain();
    void_com_release(&wide->com);void_com_release(&src->com);
    void_com_release(&sys->com);void_com_release(&ms->com);void_com_release(&plain->com);
    void_com_release(&depth_src->com);void_com_release(&depth_dst->com);
    fr12_release(npot,dst);
}

static void fr12_f3(void)
{
    unsigned format=FOURCC('D','X','T','1');
    fr12_enable_cache();
    d3d_texture *src=fr12_texture(3,8,8,1,4,0,format,2);
    d3d_texture *dst=fr12_texture(3,8,8,1,4,0,format,0);
    fr12_cache_source(src,0);
    assert(!update_texture(src,dst) && dst->cache_active && qcount==5);
    drain();
    unsigned storage=dst->gl;
    const void *entry=dst->cached_faces[0];
    assert(!update_texture(src,dst));
    assert(dst->cache_active && dst->cached_faces[0]==entry && dst->gl==storage && !qcount && "FR12 F3 clean update");
    fr12_release(src,dst);
}

static void fr12_f4(void)
{
    d3d_texture *src=fr12_texture(3,8,8,1,3,0,21,2);
    d3d_texture *dst=fr12_texture(3,8,8,1,3,0,21,0);
    uint8_t data[256]={0};
    fr12_level(src,0,0,data,256);fr12_level(src,0,1,data,64);fr12_level(src,0,2,data,16);
    assert(!update_texture(src,dst) && qcount==3);drain();
    d3d_surface *s=texture_surface_view(src,0,0);
    uint32_t rect[4]={3,3,7,7};
    float rgba[4*4*4]={0};
    assert(d3d_surface_write_rgba(s,rect,rgba));
    assert(!update_texture(src,dst) && qcount==3 && "FR12 F4 surface helper dirtiness");
    const texture_upload_args *a=queue[1].args;
    assert(a->level==1 && a->x==1 && a->y==1 && a->w==3 && a->h==3);
    drain();
    d3d_surface *rt=d3d_surface_new(&device,8,8,21,D3DUSAGE_RENDERTARGET,0,0);
    uint32_t view=d3d_texture_surface(src,0,0);
    drain();
    prepare(3,0u,rt->com.guest,view);
#ifdef FR12_FROZEN
    dev_GetRenderTargetData();
#else
    dev_GetRenderTargetDataNative();
#endif
    assert(!g_eax && !update_texture(src,dst) && qcount==3);
    a=queue[0].args;
    assert(((const uint8_t *)(a+1))[0]==0x6a);drain();
    unsigned r=0x94000, lr=0x92000;
    memcpy(GPTR(r),rect,sizeof rect);
    assert(!rhi_texture_lock(src,0,0,lr,r,0) && !rhi_texture_unlock(src,0,0));
    assert(!update_texture(src,dst) && qcount==3);
    a=queue[2].args;
    assert(a->level==2 && !a->x && !a->y && a->w==2 && a->h==2);
    drain();void_com_release(&rt->com);fr12_release(src,dst);
}

static void fr12_f5(void)
{
    uint8_t data[1024]={0};
    d3d_texture *src=fr12_texture(3,8,8,1,1,0,21,2);
    d3d_texture *dst=fr12_texture(3,8,8,1,4,0,21,0);
    fr12_level(src,0,0,data,256);
    TextureDirty before=rhi_texture_find(src->com.guest)->dirty[0];
    assert(update_texture(src,dst)==D3DERR_INVALIDCALL && !qcount && "FR12 F5 full chain");
    assert(!memcmp(&before,rhi_texture_find(src->com.guest)->dirty,sizeof before));
    dst->pool=1;
    assert(update_texture(src,dst)==D3DERR_INVALIDCALL && !qcount);
    fr12_release(src,dst);
    src=fr12_texture(4,8,8,2,1,0,21,2);
    dst=fr12_texture(4,8,8,4,1,0,21,0);
    fr12_level(src,0,0,data,512);
    assert(update_texture(src,dst)==D3DERR_INVALIDCALL && !qcount);
    assert(rhi_texture_find(src->com.guest)->dirty[0].valid==2);
    fr12_release(src,dst);
    src=fr12_texture(3,8,8,1,1,0,21,2);
    dst=fr12_texture(3,8,8,1,0,D3DUSAGE_AUTOGENMIPMAP,21,0);
    fr12_level(src,0,0,data,256);
    assert(!update_texture(src,dst) && qcount==1);
    drain();
    assert(dst->mips_dirty);
    unsigned count=generated_mips;
    d3d_generate_mips(dst);drain();
    assert(generated_mips==count+1);
    fr12_release(src,dst);
}

static void fr12_f6(void)
{
    d3d_texture *src=fr12_texture(3,16,16,1,3,0,21,2);
    d3d_texture *dst=fr12_texture(3,8,8,1,2,0,21,0);
    uint8_t data[1024];
    for(unsigned i=0;i<3;++i) {
        memset(data,0x31+i*0x21,sizeof data);
        fr12_level(src,0,i,data,1024u>>(i*2));
    }
    assert(!update_texture(src,dst) && qcount==2);
    const texture_upload_args *a=queue[0].args,*b=queue[1].args;
    assert(((const uint8_t *)(a+1))[0]==0x52 && ((const uint8_t *)(b+1))[0]==0x73);
    drain();
    d3d_surface *s=texture_surface_view(src,0,0),*d=texture_surface_view(dst,0,0);
    unsigned rect=0x94000;
    MEM32(rect)=MEM32(rect+4)=4;MEM32(rect+8)=MEM32(rect+12)=8;
    assert(!update_surface(s,rect,d,0) && qcount==1);
    drain();
    uint64_t counts[RHI_TEX_COUNTERS];
    rhi_texture_counters(counts);
    assert(!counts[RHI_TEX_MISMATCH] && "FR12 F6 normalized compare");
#ifndef FR12_FROZEN
    assert(counts[RHI_TEX_LEGACY_DIFFERENCE]>=2);
    uint64_t checked=counts[RHI_TEX_COMPARE], mismatches=counts[RHI_TEX_MISMATCH];
    src->pool=3;
    assert(update_texture(src,dst)==D3DERR_INVALIDCALL && !qcount);
    src->pool=2;
    rhi_texture_counters(counts);
    assert(counts[RHI_TEX_COMPARE]>checked && counts[RHI_TEX_MISMATCH]==mismatches);
    fr12_fault=1;
    assert(!update_surface(s,rect,d,0) && !qcount); /* injected missing logical and queue span */
    rhi_texture_counters(counts);
    assert(counts[RHI_TEX_MISMATCH]==++mismatches);
    fr12_fault=3;
    assert(!rhi_texture_lock(src,0,0,0x92000,rect,0));
    assert(!rhi_texture_unlock(src,0,0));
    rhi_texture_counters(counts);
    assert(counts[RHI_TEX_MISMATCH]==++mismatches);
    fr12_fault=0;
    fr12_release(src,dst);
    fr12_enable_cache();
    unsigned format=FOURCC('D','X','T','1');
    src=fr12_texture(3,8,8,1,4,0,format,2);
    dst=fr12_texture(3,8,8,1,4,0,format,0);
    fr12_cache_source(src,0);
    fr12_fault=2;
    assert(!update_texture(src,dst) && qcount==4); /* one cache queue record omitted */
    rhi_texture_counters(counts);
    assert(counts[RHI_TEX_MISMATCH]==++mismatches);
    fr12_fault=0;
#endif
    fr12_release(src,dst);
}

static void fr12_f7(void)
{
    rhi_trace_enabled=0;
    d3d_texture *t=fr12_texture(3,4,4,1,1,0,21,0);
    uint8_t data[64]={0};
    fr12_mode_work=fr12_resolves=0;
    for(unsigned i=0;i<32;++i) {
        assert(!api_set_texture(&device,0,t->com.guest));
        assert(!api_set_texture(&device,0,0));
    }
    if(!rhi_mode)d3d_texture_upload_level(t,0,0,data,16);
    assert(!fr12_mode_work && !fr12_resolves && "FR12 F7 plain route");
    void_com_release(&t->com);drain();
    t=fr12_texture(4,4,4,3,1,0,21,0);
    uint8_t packed[3*64]={0};
    unsigned before=uploads;
    d3d_texture_upload_level(t,0,0,packed,16);drain();
    assert(uploads==before+1 && last_volume_depth==3);
    void_com_release(&t->com);drain();
}

static void fr12_f8(void)
{
    const uint32_t tables[]={0x01baaff8,0x01baaffc,0x01bab000};
    const void_fn destroy[]={rhi_delete_texture2d,rhi_delete_cube_texture,rhi_delete_shared_texture};
    for(unsigned i=0;i<3;++i) {
        d3d_texture *t=d3d_texture_new(&device,i==1?5:3,4,4,1,1,0,21,0);
        assert(t);
        uint32_t ref=rhi_texture_wrapper(t,tables[i],0),base=ref-12;
        prepare(1,2u);g_ecx=base;
        uint32_t sp=g_esp;
        destroy[i]();
        assert(g_eax==base && g_esp==sp+8 && !rhi_texture_find(ref));
        assert(MEM32(base)==0x019c1bf8 && "FR12 F8 lifted final vtable");
        void_gfree(base);drain();
    }
}

static const void_fn fr12_cases[]={fr12_f1,fr12_f2,fr12_f3,fr12_f4,fr12_f5,fr12_f6,fr12_f7,fr12_f8};
