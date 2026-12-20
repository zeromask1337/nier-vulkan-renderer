#pragma once
#include <unordered_map>
#include <vulkan/vulkan.h>

namespace nvr {
// The two inputs must match the fragment grid. DXVK on this x64 build
// writes the image bindings together immediately before binding set 1.
// Keep a single pending set. An unrelated update or handle retirement
// makes a missed substitution safe and avoids a cache of recycled sets.
class BilateralInputs {
    static constexpr VkFormat color=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    static constexpr VkFormat depth=VK_FORMAT_R32_SFLOAT;
    std::unordered_map<VkImage,VkFormat> images;
    std::unordered_map<VkImageView,VkFormat> views;
    VkDescriptorSet pending{},scene{};
public:
    bool supported=false,contour=false;
    void image(VkImage handle,const VkImageCreateInfo& p){
        if(!handle || p.imageType!=VK_IMAGE_TYPE_2D || p.extent.width!=2560 ||
           p.extent.height!=1440 || p.extent.depth!=1 || p.samples!=VK_SAMPLE_COUNT_1_BIT ||
           p.mipLevels!=1 || p.arrayLayers!=1 || !(p.usage&VK_IMAGE_USAGE_SAMPLED_BIT) ||
           (p.format!=color && p.format!=depth)) return;
        images[handle]=p.format;
    }
    void view(VkImageView handle,const VkImageViewCreateInfo& p){
        auto it=images.find(p.image);
        const auto& r=p.subresourceRange;
        if(!handle || it==images.end() || p.format!=it->second || p.viewType!=VK_IMAGE_VIEW_TYPE_2D ||
           r.aspectMask!=VK_IMAGE_ASPECT_COLOR_BIT || r.baseMipLevel || r.baseArrayLayer ||
           r.levelCount!=1 || r.layerCount!=1) return;
        views[handle]=p.format;
    }
    void freeImage(VkImage handle){images.erase(handle);pending={};scene={};}
    void freeView(VkImageView handle){views.erase(handle);pending={};scene={};}
    void write(uint32_t n,const VkWriteDescriptorSet* data,uint32_t copies){
        pending={};scene={};
        if(copies || !n || !data)return;
        // The contour path needs only one source image. Check it independently
        // of the second, half-resolution input used by the color grade.
        if(contour) {
            for(uint32_t i=0;i<n;++i){
                const auto& w=data[i];
                if(w.dstBinding || w.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE)continue;
                if(scene || !w.dstSet || w.dstArrayElement || w.descriptorCount!=1 || !w.pImageInfo) {
                    scene={};
                    break;
                }
                auto v=views.find(w.pImageInfo->imageView);
                if(v!=views.end() && v->second==color)scene=w.dstSet;
            }
        }
        if(n<2)return;
        for(uint32_t i=0;i+1<n;i++){
            const auto& a=data[i];
            const auto& b=data[i+1];
            if(a.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || a.dstBinding!=0 ||
               b.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || b.dstBinding!=1 ||
               a.dstSet!=b.dstSet || !a.dstSet || a.dstArrayElement || b.dstArrayElement ||
               a.descriptorCount!=1 || b.descriptorCount!=1 || !a.pImageInfo || !b.pImageInfo) continue;
            auto av=views.find(a.pImageInfo->imageView);
            auto bv=views.find(b.pImageInfo->imageView);
            if(av==views.end() || bv==views.end() || av->second!=color || bv->second!=depth) continue;
            for(uint32_t j=i+2;j<n;j++)
                if(data[j].dstSet==a.dstSet && data[j].dstBinding<2)return;
            pending=a.dstSet;
            return;
        }
    }
    bool take(VkDescriptorSet s,bool grade=false){
        bool matches=s && s==(grade?scene:pending);
        pending={};scene={};
        return matches;
    }
};
}
