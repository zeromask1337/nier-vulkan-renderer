#pragma once
#include "../temporal/modes.hpp"
#include "screen_inputs.hpp"

namespace nvr {
// The two inputs must match the fragment grid. DXVK on this x64 build
// writes the image bindings together immediately before binding set 1.
// Consume one pending write. Asset streaming can retire unrelated views
// between descriptor update and bind. Only retirement of a source used by
// that write can invalidate it. Never retain a descriptor across bindings.
class BilateralInputs : public ScreenInputs {
    static constexpr VkFormat color=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    static constexpr VkFormat depth=VK_FORMAT_R32_SFLOAT;
    struct Pending {
        VkDescriptorSet set{};
        Ref first{},second{};
        VkExtent2D extent{};
    };
    Pending pending{},scene{};
public:
    bool supported=false,contour=false,menu=false;
    uint32_t renderWidth=2560,renderHeight=1440;
    bool native() const { return renderWidth==2560 && renderHeight==1440; }
    bool grid(uint32_t w,uint32_t h) const {
        return menu ? ((w==2560 && h==1440) || dxvk::nvr_fsr::listed(w,h,true,{}))
                    : w==renderWidth && h==renderHeight;
    }
    void image(VkImage handle,const VkImageCreateInfo& p,bool cascade=false){
        bool full=p.extent.width==2560 && p.extent.height==1440;
        bool bilateral=(p.format==color || p.format==depth) &&
            (grid(p.extent.width,p.extent.height) || (contour && full));
        registerImage(handle,p,full,bilateral,cascade);
    }
    void write(uint32_t n,const VkWriteDescriptorSet* data,uint32_t copies){
        pending={};scene={};
        if(copies || !n || !data)return;
        // The contour path needs only one source image. Check it independently
        // of the second, half-resolution input used by the color grade.
        if(contour) {
            for(uint32_t i=0;i<n;++i){
                const auto& w=data[i];
                if(w.dstBinding || w.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE)continue;
                if(scene.set || !w.dstSet || w.dstArrayElement || w.descriptorCount!=1 || !w.pImageInfo) {
                    scene={};
                    break;
                }
                auto v=views.find(w.pImageInfo->imageView);
                if(v!=views.end() && v->second.bilateral && v->second.format==color && v->second.native)
                    scene={w.dstSet,{v->first,v->second.generation},{}};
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
            if(av==views.end() || bv==views.end() || !av->second.bilateral || !bv->second.bilateral ||
               av->second.format!=color || bv->second.format!=depth ||
               av->second.extent.width!=bv->second.extent.width ||
               av->second.extent.height!=bv->second.extent.height ||
               !grid(av->second.extent.width,av->second.extent.height)) continue;
            for(uint32_t j=i+2;j<n;j++)
                if(data[j].dstSet==a.dstSet && data[j].dstBinding<2)return;
            pending={a.dstSet,{av->first,av->second.generation},{bv->first,bv->second.generation},av->second.extent};
            return;
        }
    }
    bool take(VkDescriptorSet s,bool grade=false,VkExtent2D* extent=nullptr){
        const auto& proof=grade?scene:pending;
        bool matches=s && s==proof.set && live(proof.first) && (grade || live(proof.second));
        if(extent)*extent=matches && !grade ? pending.extent : VkExtent2D{};
        pending={};scene={};
        return matches;
    }
};
}
