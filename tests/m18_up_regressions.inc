int main(void)
{
    device.com.guest=0x200;fill(4);bindings();
    unsigned finding=(unsigned)atoi(getenv("M18_CASE"));
    if(finding==3){
        /* Literal DrawIndexedPrimitiveUP ABI: min=4,num=4,indices=4..7;
         * legacy's bbox probes num vertices starting at the unrelated prefix. */
        d3d_surface bb={128,64};d3d_texture tex={3,1,128,64};
        d3d_decl decl={.count=2,.elements={{0,0,3,0,0,0},{0,16,1,0,5,0}}};
        device.backbuffer=device.rt[0]=&bb;device.st.viewport[2]=128;device.st.viewport[3]=64;
        device.st.textures[0]=&tex;device.st.decl=&decl;
        float quad[]={-1,1,0,1,0,0,1,1,0,1,.5,0,-1,-1,0,1,0,.5,1,-1,0,1,.5,.5};
        memcpy(GPTR(4096),quad,sizeof quad);memcpy(GPTR(4096+sizeof quad),quad,sizeof quad);
        uint32_t indices[]={4,5,6,7};memcpy(GPTR(2049),indices,sizeof indices);
        setenv("UT3_FSR1","1",1);compat_handled=1;
        for(unsigned mode=0;mode<=2;mode+=2){
            rhi_mode=mode;unsigned old=compat_calls,calls=backend_calls;
            assert(api_draw_indexed_primitive_up(&device,0x200,5,4,4,2,2049,102,4096,24)==D3D_OK);
            drain();assert(compat_calls==old && backend_calls==calls+1);
            assert(last.vb==96 && last.vhash==draw_hash_bytes(1,GPTR(4096+96),96));
        }
        /* Direct mode 2 separately compares the actual referenced slice even
         * when the old prefix-probe gate excludes postfx entirely. */
        rhi_postfx_compare_enabled=1;compat_handled=0;corrupt_pack=1;
        uint64_t old_mismatches=mismatches;
        assert(api_draw_indexed_primitive_up(&device,0x200,5,4,4,2,2049,102,4096,24)==D3D_OK);
        drain();assert(mismatches==old_mismatches+1);
    }else if(finding==5){
        rhi_postfx_native_active=1;rhi_mode=1;fixture_choices=0;
        RhiDrawRecord quad={5,2,0,0,0,4,0,0};
        assert(rhi_up_submit(&device,&quad,4096,24,0,0));drain();
        assert(!postfx_probes); /* settings off must never enter recognition */
        fixture_choices=3;unsigned reads=postfx_choice_reads;
        RhiDrawRecord lines={2,2,0,0,0,4,0,0};
        assert(rhi_up_submit(&device,&lines,4096,24,0,0));drain();
        assert(!postfx_probes && postfx_choice_reads==reads);
        uint32_t indices[]={0,1,2,3};memcpy(GPTR(2049),indices,sizeof indices);
        span_checks=0;
        assert(api_draw_indexed_primitive_up(&device,0x200,5,0,4,2,2049,102,4096,24)==D3D_OK);
        drain();assert(span_checks==1); /* validated producer span reused */
    }else abort();
    puts("PASS M18 UP eligibility/hot path regression");return 0;
}
