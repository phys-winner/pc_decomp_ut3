/* Deterministic driver for the production Vulkan transfer selector. */
/* TYPES */
#include <vulkan/vulkan.h>
typedef struct {
    VkImage handle;
    VkFormat format;
    VkImageAspectFlags aspect;
    VkSampleCountFlagBits samples;
    VkImageLayout layout;
    uint32_t levels,layers;
} vk_image;
typedef struct { vk_image *image; uint32_t level,layer; } vk_attachment;
typedef struct { d3d_texture t; vk_image *vk; } d3d_texture_rt;
typedef struct { d3d_surface s; int has_gl; void *vk; } d3d_surface_rt;
#define TEX_RT(t) ((d3d_texture_rt *)(t))
#define SURF_RT(s) ((d3d_surface_rt *)(s))
/* BACKEND */
static struct { VkDevice device; } vk;
static void (*vk_direct_target)(vk_attachment);
static unsigned vk_copies,vk_blits,vk_resolves;
static int no_features,missing_resolve;
static VkImageCopy last_copy;
static VkImageBlit last_blit;
static vk_image source_image,destination_image;
/* VK_SURFACE */
static void vk_end_pass(void) {}
static VkCommandBuffer vk_begin(void) { return (VkCommandBuffer)(uintptr_t)1; }
static void vk_transition(vk_image *i,VkImageLayout l) { i->layout=l; }
static int vk_format_features(VkFormat f,VkFormatFeatureFlags flags) { (void)f;(void)flags;return !no_features; }
static void vk_image_barrier(VkCommandBuffer c,VkImage i,VkImageSubresourceRange r,VkImageLayout a,VkImageLayout b)
{(void)c;(void)i;(void)r;(void)a;(void)b;}
VKAPI_ATTR void VKAPI_CALL vkCmdCopyImage(VkCommandBuffer c,VkImage s,VkImageLayout sl,VkImage d,VkImageLayout dl,uint32_t n,const VkImageCopy *r)
{(void)c;assert(s!=d && n==1 && sl==VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL && dl==VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);++vk_copies;last_copy=*r;}
VKAPI_ATTR void VKAPI_CALL vkCmdBlitImage(VkCommandBuffer c,VkImage s,VkImageLayout sl,VkImage d,VkImageLayout dl,uint32_t n,const VkImageBlit *r,VkFilter f)
{(void)c;(void)sl;(void)dl;(void)f;assert(s!=d && n==1);++vk_blits;last_blit=*r;}
VKAPI_ATTR void VKAPI_CALL vkCmdResolveImage(VkCommandBuffer c,VkImage s,VkImageLayout sl,VkImage d,VkImageLayout dl,uint32_t n,const VkImageResolve *r)
{(void)c;(void)sl;(void)dl;assert(s!=d && n==1 && r->extent.width);++vk_resolves;}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice d,const char *name)
{(void)d;assert(!strcmp(name,"vkCmdResolveImage"));return missing_resolve?NULL:(PFN_vkVoidFunction)vkCmdResolveImage;}
/* VK_COPY */
/* MAIN */
static void setup(unsigned backend,unsigned format,unsigned cube,unsigned cold,unsigned standalone)
{
    prepare();token_on=1;d3d_vk_active=backend;view_ok=context_ok=1;legacy=0;
    rhi_copy_draw_enabled=0;
    source_texture.fmt=dest_texture.fmt=d3d_format_find(format);
    source_texture.format=dest_texture.format=format;
    source_surface.format=dest_surface.format=format;
    source_surface.fmt=dest_surface.fmt=dest_texture.fmt;
    source_surface.width=dest_surface.width=source_texture.width=dest_texture.width=2344;
    source_surface.height=dest_surface.height=source_texture.height=dest_texture.height=1080;
    MEM32(0x700c)=2344;MEM32(0x7010)=1080;
    if(cube) {
        dest_texture.rtype=5;dest_texture.faces=6;
        MEM32(0x4010)=MEM32(0x400c);MEM32(0x400c)=0;
    }
    if(cold)dest_texture.surfaces[0]=NULL;
    source_image=(vk_image){.handle=(VkImage)(uintptr_t)1,.format=format==113?VK_FORMAT_R16G16B16A16_SFLOAT:VK_FORMAT_B8G8R8A8_UNORM,
        .aspect=VK_IMAGE_ASPECT_COLOR_BIT,.samples=VK_SAMPLE_COUNT_1_BIT,.levels=1,.layers=1};
    destination_image=source_image;destination_image.handle=(VkImage)(uintptr_t)2;destination_image.layers=cube?6:1;
    source_storage.vk=&source_image;dest_storage.vk=&destination_image;source_view.vk=&source_image;
    if(standalone)source_surface.container=NULL;
    vk_copies=vk_blits=vk_resolves=0;no_features=missing_resolve=0;
}
static void free_views(void)
{
    for(unsigned i=0;i<dest_texture.levels*(unsigned)dest_texture.faces;++i)
        if(dest_texture.surfaces[i] && dest_texture.surfaces[i]!=&dest_surface) {
            free(dest_texture.surfaces[i]);dest_texture.surfaces[i]=NULL;
        }
}
static void queued(unsigned face)
{
    assert(qcount==1 && !legacy);
    RhiCopyRecord *record=queue[0].args;
    d3d_surface *target=dest_texture.surfaces[face*dest_texture.levels];
    /* Fails deterministically on port22 before touching expired stack data. */
    assert(target && record->dst==target);
    assert(target->container==&dest_texture && target->format==source_surface.format);
    assert(target->width==2344 && target->height==1080 && target->face==face);
    volatile uint8_t stack_clobber[16384];memset((void *)stack_clobber,0xa5,sizeof stack_clobber);
    memset(GPTR(0x7000),0xdd,20);
    drain();
    assert(submitted.dst==target && submitted.dr[2]==2344 && submitted.dr[3]==1080);
}
int main(int argc,char **argv)
{
    if(argc==2) {
        setup(strncmp(argv[1],"gles-",5)!=0,113,1,1,1);
        if((!strcmp(argv[1],"reject") || !strcmp(argv[1],"gles-reject"))) {
            MEM32(0x700c)=2345;call_resolve(5);
        } else if((!strcmp(argv[1],"view") || !strcmp(argv[1],"gles-view"))) {
            dest_texture.levels=0;call_resolve(5);
        } else if(!strcmp(argv[1],"oom") || !strcmp(argv[1],"gles-oom")) {
            fail_view_alloc=1;call_resolve(5);
        } else if(!strcmp(argv[1],"context")) {
            context_ok=0;call_resolve(5);
        } else {
            call_resolve(5);
            if(!strcmp(argv[1],"missing"))dest_storage.vk=NULL;
            if(!strcmp(argv[1],"aspect"))destination_image.aspect=VK_IMAGE_ASPECT_DEPTH_BIT;
            if(!strcmp(argv[1],"features")) {
                no_features=1;((RhiCopyRecord *)queue[0].args)->dr[2]--;
            }
            if(!strcmp(argv[1],"resolve")) { source_image.samples=VK_SAMPLE_COUNT_4_BIT;missing_resolve=1; }
            drain();
        }
        return 99;
    }
    for(unsigned backend=0;backend<2;++backend)for(unsigned fmt=0;fmt<2;++fmt)
    for(unsigned cube=0;cube<2;++cube)for(unsigned cold=0;cold<2;++cold)
    for(unsigned standalone=0;standalone<2;++standalone) {
        setup(backend,fmt?113:21,cube,cold,standalone);
        unsigned face=cube?5:0;
        call_resolve(face);queued(face);
        if(backend)assert(vk_copies==1 && !vk_blits && last_copy.dstSubresource.baseArrayLayer==face);
        else assert(!vk_copies);
        assert(!dest_texture.surfaces[face]->com.guest || dest_texture.surfaces[face]==&dest_surface);
        free_views();
    }
    for(unsigned backend=0;backend<2;++backend) {
        setup(backend,21,1,1,0);call_resolve(2);call_resolve(4);
        assert(qcount==2 && ((RhiCopyRecord *)queue[0].args)->dst==dest_texture.surfaces[2]);
        assert(((RhiCopyRecord *)queue[1].args)->dst==dest_texture.surfaces[4]);
        drain();free_views();
        setup(backend,113,1,1,0);MEM32(0x7004)=3;MEM32(0x7008)=7;MEM32(0x700c)=13;MEM32(0x7010)=19;
        call_resolve(3);drain();assert(submitted.sr[0]==3 && submitted.dr[3]==19);free_views();
        setup(backend,21,0,0,0);MEM32(0x4014)=MEM32(0x400c);call_resolve(0);assert(!qcount && !legacy);
    }
    for(unsigned mode=0;mode<=2;++mode) {
        setup(0,21,0,0,0);rhi_mode=mode;token_on=0;rhi_copy_draw_enabled=0;
        unsigned before=native_views,leg0=legacy;call_resolve(0);drain();assert(legacy==leg0+1 && native_views==before);
    }
    /* Face stride is faces*levels, not one view per face. Resolve still writes
     * level zero; a nonzero source mip must retain its own subresource. */
    for(unsigned backend=0;backend<2;++backend) {
        setup(backend,113,1,1,0);
        dest_texture.levels=3;destination_image.levels=3;
        source_texture.levels=2;source_texture.width*=2;source_texture.height*=2;
        source_surface.level=1;source_image.levels=2;
        call_resolve(5);
        RhiCopyRecord *record=queue[0].args;
        assert(record->dst==dest_texture.surfaces[15] && !dest_texture.surfaces[5]);
        assert(record->source_level==1 && !record->destination_level);
        queued(5);
        if(backend)assert(last_copy.srcSubresource.mipLevel==1 && !last_copy.dstSubresource.mipLevel);
        free_views();
        setup(backend,113,1,1,1);
        source_surface.multisample=4;source_image.samples=VK_SAMPLE_COUNT_4_BIT;
        MEM32(0x7004)=3;MEM32(0x7008)=7;MEM32(0x700c)=13;MEM32(0x7010)=19;
        call_resolve(5);drain();
        assert(submitted.sr[0]==3 && submitted.dr[3]==19);
        if(backend)assert(vk_resolves==1 && !vk_copies && !vk_blits);
        free_views();
    }
    /* Exercise every changed rejection site with each inactive token gate. */
    for(unsigned mode=0;mode<=2;++mode)for(unsigned reject=0;reject<5;++reject) {
        setup(0,21,0,0,0);rhi_mode=mode;token_on=mode!=1;rhi_copy_draw_enabled=1;
        if(reject==0)context_ok=0;
        if(reject==1)view_ok=0;
        if(reject==2)MEM32(0x4010)=MEM32(0x400c);
        if(reject==3)MEM32(0x5008)=0;
        if(reject==4)MEM32(0x4010)=MEM32(0x400c),MEM32(0x400c)=0,dest_texture.faces=1;
        unsigned before=native_views,leg0=legacy;call_resolve(reject==4?5:0);drain();
        assert(legacy==leg0+1 && native_views==before);
        context_ok=1;
    }
    puts("VSLX6 cube mip stride, nonzero source mip, MSAA subrect resolve: 4/4; inactive gate rejection sites: 15/15 PASS");
    puts("SLX6 persistent token copy: 32 backend/format/cube/cold/standalone cases, outstanding faces, subrectangles, aliases and off-gates PASS");
    return 0;
}
