#pragma once
#include <unordered_map>
#include <vulkan/vulkan.h>

namespace nvr {
// Accessed under Motion's existing mutex. All passes share one view
// generation and one record per set. A recycled handle cannot revive a
// sampled descriptor or rendering attachment from an earlier lifetime.
class ScreenInputs {
protected:
    struct Source {
        VkFormat format{};
        bool native{},bilateral{},cascade{};
        unsigned post{};
        VkImage image{};
        VkExtent2D extent{};
        uint64_t generation{};
        unsigned children{};
    };
    std::unordered_map<VkImage,Source> images;
    std::unordered_map<VkImageView,Source> views;
    uint64_t serial=0;
    static bool identity(VkComponentMapping m){
        return (!m.r || m.r==VK_COMPONENT_SWIZZLE_R) && (!m.g || m.g==VK_COMPONENT_SWIZZLE_G) &&
               (!m.b || m.b==VK_COMPONENT_SWIZZLE_B) && (!m.a || m.a==VK_COMPONENT_SWIZZLE_A);
    }
    static bool usage(const VkImageViewCreateInfo& p,VkImageUsageFlags use){
        if(!p.pNext)return true;
        const auto* u=static_cast<const VkImageViewUsageCreateInfo*>(p.pNext);
        return u->sType==VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO && !u->pNext && (u->usage&use);
    }
public:
    unsigned postMode=0;
    struct Ref {
        VkImageView view{};
        uint64_t generation{};
        VkImageLayout layout{};
    };
private:
    struct Set {Ref t0{},t1{},t3{};};
    std::unordered_map<VkDescriptorSet,Set> sets;
protected:
    const Source* live(Ref r) const {
        auto i=views.find(r.view);
        return i!=views.end() && r.generation==i->second.generation ? &i->second : nullptr;
    }
    void registerImage(VkImage handle,const VkImageCreateInfo& p,bool full,bool bilateral,bool cascade){
        if(!handle || p.imageType!=VK_IMAGE_TYPE_2D || p.extent.depth!=1 ||
           p.samples!=VK_SAMPLE_COUNT_1_BIT)return;
        bool single=p.mipLevels==1 && p.arrayLayers==1;
        bool sampled=p.usage&VK_IMAGE_USAGE_SAMPLED_BIT;
        bilateral=bilateral && single && sampled;
        unsigned post=0;
        if(sampled && postMode) {
            // LUT equality relies on view identity, independent of the
            // particular LUT format. AO additionally needs a single mip and layer.
            post=postMode&1;
            if(single && p.format==VK_FORMAT_R32_SFLOAT)post|=postMode&8;
            if(single && p.format==VK_FORMAT_R8_UNORM)post|=postMode&(2|4);
        }
        if(!bilateral && !cascade && !post)return;
        images[handle]={p.format,full,bilateral,cascade,post,handle,{p.extent.width,p.extent.height}};
    }
public:
    void view(VkImageView handle,const VkImageViewCreateInfo& p){
        auto it=images.find(p.image);
        if(!handle || it==images.end() || p.viewType!=VK_IMAGE_VIEW_TYPE_2D)return;
        auto v=it->second;
        const auto& r=p.subresourceRange;
        bool single=p.format==v.format && !r.baseMipLevel && !r.baseArrayLayer &&
            r.levelCount==1 && r.layerCount==1;
        bool colorView=r.aspectMask==VK_IMAGE_ASPECT_COLOR_BIT;
        v.bilateral&=single && colorView;
        if(v.cascade) {
            const bool atlas=p.format==VK_FORMAT_D32_SFLOAT;
            v.cascade=single && !p.flags && identity(p.components) &&
                r.aspectMask==(atlas?VK_IMAGE_ASPECT_DEPTH_BIT:VK_IMAGE_ASPECT_COLOR_BIT) &&
                usage(p,p.format==VK_FORMAT_R8G8B8A8_UNORM ?
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT:VK_IMAGE_USAGE_SAMPLED_BIT);
        }
        if(v.post) {
            if(p.flags || !colorView || !usage(p,VK_IMAGE_USAGE_SAMPLED_BIT))v.post=0;
            if(!single || !identity(p.components))v.post&=1;
        }
        if(!v.bilateral && !v.cascade && !v.post)return;
        v.generation=++serial;
        views[handle]=v;
        ++it->second.children;
    }
    void freeImage(VkImage handle){
        auto i=images.find(handle);
        if(i==images.end())return;
        auto children=i->second.children;
        images.erase(i);
        if(!children)return;
        std::erase_if(views,[&](auto& entry){return entry.second.image==handle;});
    }
    void freeView(VkImageView handle){
        auto v=views.find(handle);
        if(v==views.end())return;
        --images.at(v->second.image).children;
        views.erase(v);
    }
    Ref ref(VkImageView h,VkImageLayout layout=VK_IMAGE_LAYOUT_UNDEFINED) const {
        auto i=views.find(h);
        return i==views.end()?Ref{}:Ref{h,i->second.generation,layout};
    }
    bool cascadeView(Ref r,VkFormat format,VkExtent2D grid={}) const {
        auto* v=live(r);
        return v && v->cascade && v->format==format &&
            (!grid.width || (v->extent.width==grid.width && v->extent.height==grid.height));
    }
    void invalidate(VkDescriptorSet set){sets.erase(set);}
    template<class F> void retain(F keep){
        std::erase_if(sets,[&](auto& e){return !keep(e.first);});
    }
    void clearSets(){sets.clear();}
    void writeSource(const VkWriteDescriptorSet& w){
        if(!w.dstSet || w.dstBinding>(postMode&1?3u:1u))return;
        if(w.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE || w.dstArrayElement ||
           w.descriptorCount!=1 || !w.pImageInfo || w.pNext){
            invalidate(w.dstSet);
            return;
        }
        if(w.dstBinding==2)return;
        auto& set=sets[w.dstSet];
        auto& dest=w.dstBinding==0?set.t0:w.dstBinding==1?set.t1:set.t3;
        dest=ref(w.pImageInfo->imageView,w.pImageInfo->imageLayout);
    }
    bool cascadeSources(VkDescriptorSet set,Ref& depth,Ref& atlas) const {
        auto p=sets.find(set);
        if(p==sets.end())return false;
        depth=p->second.t0;
        atlas=p->second.t1;
        return true;
    }
    bool gradeSource(VkDescriptorSet set) const {
        auto i=sets.find(set);
        if(i==sets.end())return false;
        auto src=live(i->second.t0);
        return src && src->bilateral && src->native && src->format==VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    }
    bool postSources(VkDescriptorSet set,unsigned bit) const {
        auto p=sets.find(set);
        if(!set || p==sets.end())return false;
        auto& s=p->second;
        auto a=bit==1?s.t1:s.t0;
        if(a.layout!=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
           a.layout!=VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL && a.layout!=VK_IMAGE_LAYOUT_GENERAL)return false;
        auto* v=live(a);
        if(!v || !(v->post&bit))return false;
        return bit!=1 || (a.view && a.view==s.t3.view &&
               a.generation==s.t3.generation && a.layout==s.t3.layout);
    }
};
}
