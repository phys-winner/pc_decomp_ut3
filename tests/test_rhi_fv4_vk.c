#include <vulkan/vulkan.h>
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FOURCC(a,b,c,d) ((uint32_t)(a)|((uint32_t)(b)<<8)|((uint32_t)(c)<<16)|((uint32_t)(d)<<24))
typedef struct { uint32_t rt_lod; } d3d_texture;
#define TEX_RT(t) (t)
typedef struct { uint32_t aspect, levels; VkFormat format, srgb_format; VkImageView srgb; } vk_image;
static struct { VkDevice device; VkPhysicalDeviceProperties props; VkPhysicalDeviceFeatures features; int custom_border; } vk;
static float vk_float(uint32_t bits) { float value;memcpy(&value,&bits,4);return value; }
static void void_fatal(const char *text) { fprintf(stderr,"%s\n",text);abort(); }
static void vk_require(VkResult result,const char *text) { (void)text;assert(result==VK_SUCCESS); }
static unsigned creates;
static VkSamplerCreateInfo last;
static VkSamplerCustomBorderColorCreateInfoEXT last_border;
VkResult vkCreateSampler(VkDevice device,const VkSamplerCreateInfo *ci,const VkAllocationCallbacks *allocator,VkSampler *out)
{
    (void)device;(void)allocator;last=*ci;
    if(ci->pNext) last_border=*(const VkSamplerCustomBorderColorCreateInfoEXT *)ci->pNext;
    *out=(VkSampler)(uintptr_t)++creates;return VK_SUCCESS;
}
/* VK_SAMPLER */
static uint32_t bits(float value) { uint32_t b;memcpy(&b,&value,4);return b; }
int main(void)
{
    vk.props.limits.maxSamplerLodBias=4;vk.props.limits.maxSamplerAnisotropy=16;vk.custom_border=1;
    vk_image image={.aspect=VK_IMAGE_ASPECT_COLOR_BIT,.levels=4,.format=VK_FORMAT_R8G8B8A8_UNORM};
    uint32_t ss[14]={0};ss[1]=ss[2]=ss[3]=4;ss[4]=0xffff0000u;ss[7]=2;
    ss[8]=bits(999);VkSampler sampler=vk_get_sampler(ss,NULL,&image);
    assert(last.mipLodBias==4 && last.borderColor==VK_BORDER_COLOR_FLOAT_CUSTOM_EXT);
    assert(last_border.format==image.format && last_border.customBorderColor.float32[0]==1 &&
        last_border.customBorderColor.float32[1]==0 && last_border.customBorderColor.float32[2]==0 &&
        last_border.customBorderColor.float32[3]==1);
    unsigned before=creates;assert(vk_get_sampler(ss,NULL,&image)==sampler && creates==before);
    ss[8]=bits(-999);vk_get_sampler(ss,NULL,&image);assert(last.mipLodBias==-4);
    ss[8]=bits(NAN);vk_get_sampler(ss,NULL,&image);assert(last.mipLodBias==0);
    ss[8]=FOURCC('G','E','T','4');vk_get_sampler(ss,NULL,&image);assert(last.mipLodBias==0);
    ss[8]=bits(2);vk_get_sampler(ss,NULL,&image);assert(last.mipLodBias==2);
    image.format=VK_FORMAT_B8G8R8A8_UNORM;before=creates;vk_get_sampler(ss,NULL,&image);
    assert(creates==before+1 && last_border.format==image.format);
    image.srgb=(VkImageView)(uintptr_t)1;image.srgb_format=VK_FORMAT_B8G8R8A8_SRGB;ss[11]=1;
    before=creates;vk_get_sampler(ss,NULL,&image);assert(creates==before+1 && last_border.format==image.srgb_format);
    ss[4]=0xff000000u;vk_get_sampler(ss,NULL,&image);assert(!last.pNext && last.borderColor==VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK);
    while(samplers) {vk_sampler *next=samplers->next;free(samplers);samplers=next;}
    vk.custom_border=0;
    const uint32_t colors[]={0,0x01000000u,0x7f000000u,0x80000000u,0xff000000u,0xffff0000u,0xffeeeeeeu,UINT32_MAX};
    const VkBorderColor expected[]={VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK,VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK,
        VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK,VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK,VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK,
        VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK,VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE,VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE};
    for(unsigned integer=0;integer<2;++integer) {
        image.format=integer ? VK_FORMAT_R8G8B8A8_UINT : VK_FORMAT_R8G8B8A8_UNORM;image.srgb=VK_NULL_HANDLE;
        for(unsigned i=0;i<sizeof colors/sizeof colors[0];++i) {
            ss[4]=colors[i];sampler=vk_get_sampler(ss,NULL,&image);
            assert(!last.pNext && last.borderColor==expected[i]+(int)integer);
            before=creates;assert(vk_get_sampler(ss,NULL,&image)==sampler && creates==before);
        }
    }
    assert(!vk_integer_border(VK_FORMAT_D24_UNORM_S8_UINT));
    while(samplers) {vk_sampler *next=samplers->next;free(samplers);samplers=next;}
    puts("PASS Vulkan: finite bias clamped to device limit, GET4 distinct, exact custom ARGB border and format cache key");
    return 0;
}
