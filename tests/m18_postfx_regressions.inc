static void reset_case(void)
{setup(50,0);choices=3;rhi_postfx_release_targets(NULL);rhi_postfx_configure(1);}
int main(void)
{
    unsigned finding=(unsigned)atoi(getenv("M18_CASE"));
    RhiPostfxPlan plan;uint32_t args[]={5,2,1024,24},result;
    if(finding==51){setup(50,0);choices=3;rhi_postfx_configure(0);}else reset_case();
    if(finding==1){
        for(unsigned i=0;i<4;++i)record.vertices[6*i]+=.25f;
        assert(!rhi_postfx_draw_record(&device,&record.up,sizeof record,3));
        assert(!rhi_fx.frame_done && !issued);
    }else if(finding==11){
        device.st.rs[174]=1;uint32_t scissor[]={96,0,32,64};memcpy(device.st.scissor,scissor,sizeof scissor);
        assert(!rhi_postfx_draw_record(&device,&record.up,sizeof record,3));assert(!rhi_fx.frame_done && !issued);
    }else if(finding==12){
        /* Opaque RT Canvas with the same geometry but no scene source signature. */
        device.st.ps=&kernels[0];assert(!rhi_postfx_draw_record(&device,&record.up,sizeof record,3));
        assert(!rhi_fx.frame_done && !issued);device.st.ps=&original_shader;
        assert(rhi_postfx_draw_record(&device,&record.up,sizeof record,3));assert(issued==4);
    }else if(finding==13){
        device.st.rs[168]=7;assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan));
    }else if(finding==14){
        device.st.rs[22]=2;assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan));
    }else if(finding==15){
        device.st.vs=&kernels[0];assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan));
    }else if(finding==16){
        device.st.rs[15]=1;assert(!rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan));
    }else if(finding==17){
        for(unsigned i=0;i<4;++i){record.vertices[6*i]-=1.f/128;record.vertices[6*i+1]+=1.f/64;}
        assert(rhi_postfx_plan(&device,&record.up,sizeof record,3,&plan));
        device.st.rs[174]=1;device.st.scissor[2]=128;device.st.scissor[3]=64;
        assert(rhi_postfx_draw_record(&device,&record.up,sizeof record,3));assert(issued==4);
    }else if(finding==2){
        /* Bounded choice: retain the exact legacy rejection for subviews. */
        for(unsigned view=0;view<2;++view){
            device.st.viewport[1]=view?32:8;device.st.viewport[2]=view?64:128;device.st.viewport[3]=view?32:48;
            assert(!rhi_postfx_draw_record(&device,&record.up,sizeof record,3));assert(!issued && !rhi_fx.frame_done);
            rhi_postfx_configure(0);assert(!void_postfx_draw(0x200,83,args,&result));assert(!issued && !postfx.frame_done);
            rhi_postfx_configure(1);
        }
    }else if(finding==4 || finding==46){
        if(finding==46){
            record.vertices[6]=record.vertices[18]=1.f-1.f/128;
            record.vertices[13]=record.vertices[19]=-1.f+1.f/64;
            memcpy(GPTR(1024),record.vertices,sizeof record.vertices);
        }
        rhi_postfx_configure(2);force_reject=1;
        uint64_t old=counts[RHI_POSTFX_MISMATCH],expected=counts[RHI_POSTFX_EXPECTED];
        assert(void_postfx_draw(0x200,83,args,&result));assert(issued==4);
        assert(counts[RHI_POSTFX_MISMATCH]==old+1 && counts[RHI_POSTFX_EXPECTED]==expected);
    }else if(finding==41 || finding==42 || finding==43){
        rhi_postfx_configure(2);fault=finding==41?10:finding==42?9:11;
        uint64_t old=counts[RHI_POSTFX_MISMATCH];
        assert(void_postfx_draw(0x200,83,args,&result));assert(issued==4);
        assert(counts[RHI_POSTFX_MISMATCH]==old+1);
    }else if(finding==44){
        force_descriptor=1;assert(rhi_postfx_draw_record(&device,&record.up,sizeof record,3));
        assert(issued==4 && issues[1].shader==0);
    }else if(finding==45){
        rhi_postfx_configure(2);rhi_fx_qa.active=1;
        uint64_t old=counts[RHI_POSTFX_MISMATCH];
        rhi_postfx_validate_enqueued(&device);assert(queued==1);
        device.st.textures[0]=NULL;drain();assert(counts[RHI_POSTFX_MISMATCH]==old+1);
    }else if(finding==51){
        rhi_postfx_configure(0);rhi_postfx_frame_pending=0;
        /* Simulate startup mode 0, with no native lifecycle acquired. */
        lifecycle_spies=0;m18_present(0x200);m18_reset(0x200);assert(!lifecycle_spies);
    }else abort();
    printf("PASS M18 postfx regression %u\n",finding);return 0;
}
