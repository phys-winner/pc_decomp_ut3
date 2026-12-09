int main(int argc,char **argv) {
    assert(argc==2);retain=atoi(argv[1]);
    vk_image c=image(VK_FORMAT_R8G8B8A8_UNORM,VK_IMAGE_ASPECT_COLOR_BIT);
    vk_image z=image(VK_FORMAT_D24_UNORM_S8_UINT,VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT);
    d3d_surface color={128,128,0,&c},depth={128,128,0,&z};
    d3d_device d={.rt={&color},.ds=&depth};d.st.viewport[2]=d.st.viewport[3]=128;
    RhiClearRecord a={0,7,0xff123456,0x23,.25f,1};
    assert(rhi_vk_clear_record(&d,&a,NULL));assert(!vk_pass_open && vk_pending_clear==49);
    assert(target_counts[RHI_TARGET_LOAD_FOLD]==1);assert(!clear_commands);
    vk_open_pass();assert(last_attachments[0].loadOp==VK_ATTACHMENT_LOAD_OP_CLEAR);
    assert(last_attachments[1].loadOp==VK_ATTACHMENT_LOAD_OP_CLEAR && last_attachments[1].stencilLoadOp==VK_ATTACHMENT_LOAD_OP_CLEAR);
    assert(rhi_vk_clear_record(&d,&a,NULL));assert(clear_commands==1);
    assert(clear_attachment[1].aspectMask==(VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT));
    /* Logical NULL depth may continue the physical pass for colour clear;
     * it must not clear the retained depth or stencil aspects. */
    d.ds=NULL;a.flags=1;unsigned ends=pass_ends;
    assert(rhi_vk_clear_record(&d,&a,NULL));
    assert(pass_ends==ends+!retain);assert((vk_bound_targets.depth.image==&z)==retain);
    assert(target_counts[RHI_TARGET_PASS_AVOIDED]==(unsigned)retain);
    vk_end_pass();d.ds=&depth;
    /* Independent flags and depth without stencil; native vs legacy masks,
     * values, rects and load-op bitsets on an unopened pass. */
    int32_t rects[]={-4,-2,90,110, 30,30,80,80};
    for(unsigned stencil=0;stencil<2;++stencil)for(unsigned flags=0;flags<8;++flags)for(unsigned partial=0;partial<2;++partial) {
        z.aspect=VK_IMAGE_ASPECT_DEPTH_BIT|(stencil?VK_IMAGE_ASPECT_STENCIL_BIT:0);
        z.format=stencil?VK_FORMAT_D24_UNORM_S8_UINT:VK_FORMAT_D16_UNORM;
        d.st.rs[174]=partial;d.st.scissor[0]=10;d.st.scissor[1]=20;d.st.scissor[2]=70;d.st.scissor[3]=60;
        d.st.viewport[0]=partial?5:0;d.st.viewport[1]=partial?6:0;d.st.viewport[2]=d.st.viewport[3]=128;
        a.flags=flags;a.count=partial?2:0;
        clear_commands=0;memset(clear_attachment,0,sizeof clear_attachment);memset(&clear_rect,0,sizeof clear_rect);
        d3d_vk_clear(&d,a.count,rects,a.flags,a.color,a.z,a.stencil);
        uint32_t expected_mask=vk_pending_clear;unsigned expected_commands=clear_commands;
        VkClearAttachment expected_attachment[5];VkClearRect expected_rect=clear_rect;
        memcpy(expected_attachment,clear_attachment,sizeof expected_attachment);vk_end_pass();
        clear_commands=0;memset(clear_attachment,0,sizeof clear_attachment);memset(&clear_rect,0,sizeof clear_rect);
        assert(rhi_vk_clear_record(&d,&a,rects));assert(vk_pending_clear==expected_mask);
        assert(clear_commands==expected_commands);assert(!memcmp(expected_attachment,clear_attachment,sizeof clear_attachment));assert(!memcmp(&expected_rect,&clear_rect,sizeof clear_rect));vk_end_pass();
    }
    /* sRGB view selection and a depth-only clear cannot acquire colour bits. */
    c.srgb_format=VK_FORMAT_R8G8B8A8_SRGB;d.st.rs[194]=1;d.st.rs[174]=0;d.st.viewport[0]=d.st.viewport[1]=0;
    a.flags=1;a.count=0;assert(rhi_vk_clear_record(&d,&a,NULL));assert(vk_bound_key.color[0]==VK_FORMAT_R8G8B8A8_SRGB);vk_end_pass();
    a.flags=2;assert(rhi_vk_clear_record(&d,&a,NULL));assert(vk_pending_clear==(1u<<4));vk_end_pass();
    /* Existing pass-break reasons and safe per-driver separate-depth clear. */
    vk.separate_depth_clear=1;a.flags=7;unsigned before=clear_commands;
    assert(rhi_vk_clear_record(&d,&a,NULL));assert(clear_commands==before+2);vk_end_pass();
    printf("RH14 Vulkan parity retain-depth=%d: PASS\n",retain);return 0;
}
