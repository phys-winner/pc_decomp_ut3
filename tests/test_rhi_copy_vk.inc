#include "rhi_commands.h"
static unsigned resolves,barriers;
static VkImageCopy last_copy;
static VkImageBlit last_blit;
static VkImageResolve last_resolve;
static VkImageLayout copy_sl,copy_dl;
static int missing_resolve;
VKAPI_ATTR void VKAPI_CALL vkCmdResolveImage(VkCommandBuffer c,VkImage s,VkImageLayout sl,VkImage d,VkImageLayout dl,uint32_t n,const VkImageResolve *r) {
 (void)c;assert(s!=d && n==1);++resolves;last_resolve=*r;copy_sl=sl;copy_dl=dl;
}
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice d,const char *name) {
 (void)d;assert(!strcmp(name,"vkCmdResolveImage"));return missing_resolve?NULL:(PFN_vkVoidFunction)vkCmdResolveImage;
}
void rhi_copy_event(unsigned event,uint64_t count) { assert(event==RHI_COPY_BLITS && count==1); }
/* Minimal device input; real target matching/retention code stays under test. */
typedef struct d3d_device { struct { uint32_t rs[256]; } st; vk_targets target; } d3d_device;
static void *vk_logical_query;
static vk_targets vk_device_targets(d3d_device *d) {return d->target;}
/* KERNEL */
int main(int argc,char **argv) {
 if(argc==2 && !strcmp(argv[1],"keep")) {
  vk_image color=image(VK_FORMAT_R8G8B8A8_UNORM,VK_IMAGE_ASPECT_COLOR_BIT),depth=image(VK_FORMAT_D24_UNORM_S8_UINT,VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT);
  color.layout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;depth.layout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  d3d_device dev={.target={.color={{.image=&color}},.width=128,.height=128}};
  vk_bound_targets=dev.target;vk_bound_targets.depth.image=&depth;vk_bound_pass=HANDLE(VkRenderPass);vk_pass_open=1;
  assert(rhi_vk_copy_keep_draw(&dev));assert(vk_pass_open && !pass_ends);
  dev.target.color[0].image=&depth;assert(!rhi_vk_copy_keep_draw(&dev));
  vk_logical_query=&dev;assert(rhi_vk_copy_keep_draw(&dev));
  puts("VR15 F5/F8 Vulkan query and matching retained-depth open-pass guard: PASS");return 0;
 }
 vk_image s=image(VK_FORMAT_R8G8B8A8_UNORM,VK_IMAGE_ASPECT_COLOR_BIT),d=image(VK_FORMAT_R8G8B8A8_UNORM,VK_IMAGE_ASPECT_COLOR_BIT);
 s.levels=d.levels=3;s.layers=d.layers=6;s.layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;d.layout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
 d3d_surface src={.width=128,.height=128,.image=&s,.level=1,.face=3},dst={.width=128,.height=128,.image=&d,.level=2,.face=5};
 RhiCopyRecord a={.src=&src,.dst=&dst,.sr={2,3,14,19},.dr={4,5,16,21}};
 assert(rhi_vk_copy_record(&a) && copies==1 && !blits && barriers==4);
 assert(last_copy.srcSubresource.mipLevel==1 && last_copy.srcSubresource.baseArrayLayer==3 && last_copy.dstSubresource.mipLevel==2 && last_copy.dstSubresource.baseArrayLayer==5);
 assert(last_copy.srcOffset.x==2 && last_copy.srcOffset.y==3 && last_copy.dstOffset.x==4 && last_copy.extent.width==12 && last_copy.extent.height==16);
 assert(s.layout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL && d.layout==VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL && !submits);
 unsigned prior=barriers;s.layout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;d.layout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
 assert(rhi_vk_copy_record(&a) && barriers==prior+2);
 s.layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;d.layout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
 a.dr[2]=28;a.filter=2;assert(rhi_vk_copy_record(&a) && blits==1);assert(last_blit.dstOffsets[1].x==28);
 format_features=0;assert(!rhi_vk_copy_record(&a));format_features=1;
 a.dr[2]=16;s.samples=VK_SAMPLE_COUNT_4_BIT;assert(rhi_vk_copy_record(&a) && resolves==1);assert(last_resolve.srcSubresource.baseArrayLayer==3 && last_resolve.extent.width==12 && copy_sl==VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL && copy_dl==VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
 missing_resolve=1;assert(!rhi_vk_copy_record(&a));missing_resolve=0;s.samples=VK_SAMPLE_COUNT_1_BIT;
 dst.image=&s;unsigned old=copies;assert(rhi_vk_copy_record(&a) && copies==old+1 && copy_sl==VK_IMAGE_LAYOUT_GENERAL && copy_dl==VK_IMAGE_LAYOUT_GENERAL);assert(s.layout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
 dst.face=src.face;dst.level=src.level;memcpy(a.dr,a.sr,sizeof a.dr);old=copies;assert(rhi_vk_copy_record(&a) && copies==old);a.dr[0]++;assert(!rhi_vk_copy_record(&a));
 dst.image=&d;s.aspect=d.aspect=VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT;s.format=d.format=VK_FORMAT_D24_UNORM_S8_UINT;a.dr[0]--;old=copies;assert(rhi_vk_copy_record(&a) && copies==old+2);assert(last_copy.srcSubresource.aspectMask==VK_IMAGE_ASPECT_STENCIL_BIT);
 s.aspect=d.aspect=VK_IMAGE_ASPECT_COLOR_BIT;s.format=d.format=VK_FORMAT_R16G16B16A16_SFLOAT;assert(rhi_vk_copy_record(&a));
 s.format=d.format=VK_FORMAT_R8G8B8A8_SRGB;assert(rhi_vk_copy_record(&a));
 free(s.attachments);free(d.attachments);puts("RH15 Vulkan copy/blit/resolve, face/level, same-image GENERAL, sRGB/float/depth and barriers: PASS");return 0;
}
