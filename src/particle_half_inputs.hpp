#pragma once
#include "v3_inputs.hpp"

namespace nvr::particle_half {
// The caller selects set 1 of the linked fog shader. Only its sampled
// image at binding 4 (t13) is useful for compositing the half-grid result.
class Inputs {
    struct View { VkImage image; uint64_t generation; };
    struct Slot {
        VkDescriptorPool pool{};
        size_t index{};
        VkImageView view{};
        uint64_t generation{};
        VkImageLayout layout{};
    };
    std::unordered_set<VkImage> images;
    std::unordered_map<VkImageView,View> views;
    std::unordered_map<VkDescriptorUpdateTemplate,size_t> offsets;
    std::unordered_map<VkDescriptorPool,std::vector<VkDescriptorSet>> pools;
    std::unordered_map<VkDescriptorSet,Slot> slots;
    FastHandles hotViews,hotTemplates,active;
    uint64_t serial{};
    mutable std::mutex guard;
    mutable std::atomic<bool> disabled{};

    // On allocation failure stop trusting all partial bookkeeping before
    // releasing the lock. The application's own descriptors remain usable.
    template<class F> void locked(F f) const noexcept {
        if(disabled.load(std::memory_order_relaxed))return;
        try {
            std::lock_guard lock(guard);
            if(!disabled.load(std::memory_order_relaxed)){
                try { f(); } catch(...) {disabled=true;}
            }
        } catch(...) {disabled=true;}
    }

    void removeImage(VkImage h){
        if(!images.erase(h))return;
        std::erase_if(views,[&](const auto& v){
            if(v.second.image!=h)return false;
            hotViews.remove(v.first);
            return true;
        });
    }
    static bool sampled(const VkImageViewCreateInfo& p){
        auto& m=p.components;
        auto& r=p.subresourceRange;
        if(p.flags || p.format!=VK_FORMAT_R32_SFLOAT || p.viewType!=VK_IMAGE_VIEW_TYPE_2D ||
           r.aspectMask!=VK_IMAGE_ASPECT_COLOR_BIT || r.baseMipLevel || r.baseArrayLayer ||
           (r.levelCount!=1 && r.levelCount!=VK_REMAINING_MIP_LEVELS) ||
           (r.layerCount!=1 && r.layerCount!=VK_REMAINING_ARRAY_LAYERS) ||
           (m.r && m.r!=VK_COMPONENT_SWIZZLE_R) || (m.g && m.g!=VK_COMPONENT_SWIZZLE_G) ||
           (m.b && m.b!=VK_COMPONENT_SWIZZLE_B) || (m.a && m.a!=VK_COMPONENT_SWIZZLE_A))return false;
        if(!p.pNext)return true;
        auto usage=static_cast<const VkImageViewUsageCreateInfo*>(p.pNext);
        return usage->sType==VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO && !usage->pNext &&
               (usage->usage&VK_IMAGE_USAGE_SAMPLED_BIT);
    }
    // Without a layout, a multi-descriptor write starting at a lower
    // binding may spill into binding 4. Invalidate instead of inferring it.
    template<class T> static bool touches(const T& w){
        return w.dstBinding==4 || (w.dstBinding<4 && w.descriptorCount>1);
    }
    template<class T> static bool single(const T& w){
        return w.dstBinding==4 && !w.dstArrayElement && w.descriptorCount==1 &&
               w.descriptorType==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    }
    void assign(VkDescriptorSet set,const VkDescriptorImageInfo* info){
        auto it=slots.find(set);
        if(it==slots.end())return;
        auto& s=it->second;
        if(s.view){active.remove(set);s.view={};}
        if(!info || (info->imageLayout!=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
                     info->imageLayout!=VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL &&
                     info->imageLayout!=VK_IMAGE_LAYOUT_GENERAL))return;
        auto v=views.find(info->imageView);
        if(v==views.end())return;
        s.view=v->first;s.generation=v->second.generation;s.layout=info->imageLayout;
        active.add(set);
    }
    void removeSet(VkDescriptorSet set){
        auto it=slots.find(set);
        if(it==slots.end())return;
        const auto& s=it->second;
        if(s.view)active.remove(set);
        auto& members=pools.at(s.pool);
        members[s.index]=members.back();
        slots.at(members.back()).index=s.index;
        members.pop_back();
        if(members.empty())pools.erase(s.pool);
        slots.erase(it);
    }

public:
    void image(VkImage h,const VkImageCreateInfo& p) noexcept {
        locked([&]{
            removeImage(h);
            if(h && p.imageType==VK_IMAGE_TYPE_2D && p.format==VK_FORMAT_R32_SFLOAT &&
               p.extent.width==2560 && p.extent.height==1440 && p.extent.depth==1 &&
               p.samples==VK_SAMPLE_COUNT_1_BIT && p.mipLevels==1 && p.arrayLayers==1 &&
               (p.usage&VK_IMAGE_USAGE_SAMPLED_BIT))images.insert(h);
        });
    }
    void view(VkImageView h,const VkImageViewCreateInfo& p) noexcept {
        locked([&]{
            if(views.erase(h))hotViews.remove(h);
            if(!h || !images.count(p.image) || !sampled(p))return;
            views.emplace(h,View{p.image,++serial});
            hotViews.add(h);
        });
    }
    void forgetImage(VkImage h) noexcept {locked([&]{removeImage(h);});}
    void forgetView(VkImageView h) noexcept {
        if(hotViews.has(h))locked([&]{if(views.erase(h))hotViews.remove(h);});
    }

    void save(VkDescriptorUpdateTemplate t,const VkDescriptorUpdateTemplateCreateInfo& p) noexcept {
        // The large effects sets don't fit V3Inputs' small-layout filter.
        // Save just the last unambiguous t13 offset, never application pointers.
        size_t offset=SIZE_MAX;
        if(p.templateType==VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET && p.pDescriptorUpdateEntries){
            for(unsigned i=0;i<p.descriptorUpdateEntryCount;++i){
                auto& e=p.pDescriptorUpdateEntries[i];
                if(touches(e))offset=single(e)?e.offset:SIZE_MAX;
            }
        }
        locked([&]{
            if(offsets.erase(t))hotTemplates.remove(t);
            if(!t || offset>PTRDIFF_MAX-sizeof(VkDescriptorImageInfo))return;
            offsets.emplace(t,offset);
            hotTemplates.add(t);
        });
    }
    void forget(VkDescriptorUpdateTemplate t) noexcept {
        if(hotTemplates.has(t))locked([&]{if(offsets.erase(t))hotTemplates.remove(t);});
    }
    void decode(VkDescriptorSet set,VkDescriptorUpdateTemplate t,const void* data) noexcept {
        if(!hotTemplates.has(t) && !active.has(set))return;
        locked([&]{
            auto it=offsets.find(t);
            if(!data || it==offsets.end()){assign(set,nullptr);return;}
            VkDescriptorImageInfo info{};
            // pData is a byte stream, and the descriptor may be unaligned.
            std::memcpy(&info,static_cast<const char*>(data)+it->second,sizeof(info));
            assign(set,&info);
        });
    }
    void write(unsigned n,const VkWriteDescriptorSet* w,unsigned m,const VkCopyDescriptorSet* c) noexcept {
        if((n && !w) || (m && !c)){disabled=true;return;}
        unsigned i=0;
        // Skip unrelated updates without taking the lock. Once a possible
        // assignment is seen, process the entire tail in Vulkan write order.
        for(;i<n;++i){
            auto& d=w[i];
            if(touches(d) && (active.has(d.dstSet) || (single(d) && !d.pNext && d.pImageInfo &&
               hotViews.has(d.pImageInfo->imageView))))break;
        }
        if(i==n && !m)return;
        locked([&]{
            for(;i<n;++i){
                auto& d=w[i];
                if(touches(d))assign(d.dstSet,single(d) && !d.pNext?d.pImageInfo:nullptr);
            }
            for(unsigned j=0;j<m;++j)assign(c[j].dstSet,nullptr);
        });
    }

    // Descriptor handles can be recycled by a different arena. Detach the
    // previous membership first, so resetting that pool cannot drop a new set.
    void allocate(VkDescriptorPool pool,unsigned n,const VkDescriptorSet* sets) noexcept {
        if(!sets)return;
        locked([&]{
            for(unsigned i=0;i<n;++i){
                removeSet(sets[i]);
                if(!pool || !sets[i])continue;
                auto& members=pools[pool];
                slots.emplace(sets[i],Slot{pool,members.size()});
                members.push_back(sets[i]);
            }
        });
    }
    void freeSets(unsigned n,const VkDescriptorSet* sets) noexcept {
        if(sets)locked([&]{for(unsigned i=0;i<n;++i)removeSet(sets[i]);});
    }
    void clearPool(VkDescriptorPool pool) noexcept {
        locked([&]{
            auto it=pools.find(pool);
            if(it==pools.end())return;
            for(auto set:it->second){
                if(slots.at(set).view)active.remove(set);
                slots.erase(set);
            }
            pools.erase(it);
        });
    }
    VkDescriptorImageInfo depth(VkDescriptorSet set) const noexcept {
        VkDescriptorImageInfo result{};
        if(active.has(set))locked([&]{
            auto it=slots.find(set);
            if(it==slots.end())return;
            auto& s=it->second;
            auto v=views.find(s.view);
            if(v!=views.end() && v->second.generation==s.generation)
                result={VK_NULL_HANDLE,s.view,s.layout};
        });
        return result;
    }
};
}
