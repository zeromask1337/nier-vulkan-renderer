#pragma once
#include <vulkan/vulkan.h>
#include <array>
#include "published.hpp"
#include <atomic>
#include <vector>
#include <mutex>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <cstring>

namespace nvr {
// Only writers hold the owning layer's mutex. A hash collision can add a
// slow-path check, never hide a live handle. No pointers escape this filter.
struct FastHandles {
    std::array<std::atomic<unsigned>,4096> buckets{};
    static_assert(std::atomic<unsigned>::is_always_lock_free);
    template<class T> static size_t index(T h){
        return (uint64_t(uintptr_t(h))*11400714819323198485ull)>>52;
    }
    template<class T> bool has(T h) const {
        return buckets[index(h)].load(std::memory_order_relaxed)!=0;
    }
    template<class T> void add(T h){++buckets[index(h)];}
    template<class T> void remove(T h){--buckets[index(h)];}
};

// Vulkan externally synchronizes recording of an individual command buffer.
// Nodes are never erased, even on reset. A generation prevents stale TLS
// pointers when a device is destroyed and recreated at the same address.
template<class State> struct Recordings : std::unordered_map<VkCommandBuffer,State> {
    inline static std::atomic<uint64_t> serial{};
    const uint64_t generation=++serial;
    Published<VkCommandBuffer,State*,8> index;
    State& local(VkCommandBuffer cmd,std::mutex& guard){
        struct Cache {uint64_t generation;VkCommandBuffer cmd;State* value;};
        static thread_local Cache last{};
        if(last.cmd!=cmd || last.generation!=generation){
            auto node=index.find(cmd);
            if(!node){
                std::lock_guard lock(guard);
                auto& value=(*this)[cmd];
                node=&index[cmd];*node=&value;
            }
            last={generation,cmd,*node};
        }
        return *last.value;
    }
};

// The immediate-context bridge writes ordinary, single descriptors. Ignore
// untracked copies, dynamic offsets, arrays and unknown mapping bounds.
struct V3Inputs {
    struct Slot {
        VkDescriptorType type=VK_DESCRIPTOR_TYPE_MAX_ENUM;
        VkDescriptorImageInfo image{};
        VkDescriptorBufferInfo buffer{};
    };
    struct View { VkImage image{}; VkFormat format{}; unsigned w{},h{}; VkImageUsageFlags use{}; };
    struct Binding {VkDeviceMemory mem; VkDeviceSize offset;};
    struct Map {const char* ptr;VkDeviceSize offset,size;};
    std::unordered_map<VkBuffer,Binding> buffers;
    std::unordered_map<VkDeviceMemory,Map> maps;
    std::unordered_map<VkImage,View> images;
    std::unordered_map<VkImageView,View> views;
    std::unordered_map<VkDescriptorSet,std::array<Slot,2>> sets;
    std::unordered_map<VkBuffer,VkDeviceSize> sizes;
    std::unordered_map<VkDeviceMemory,VkDeviceSize> allocationSizes;
    VkDeviceSize range(VkDescriptorBufferInfo b) const {
        if(!b.buffer)return 0;
        auto it=sizes.find(b.buffer);
        if(it==sizes.end())return b.range==VK_WHOLE_SIZE?0:b.range;
        if(b.offset>=it->second)return 0;
        auto left=it->second-b.offset;
        return b.range==VK_WHOLE_SIZE?left:b.range<=left?b.range:0;
    }
    FastHandles templates,hotLayouts,setLayouts;
    using Entry=VkDescriptorUpdateTemplateEntry;
    std::unordered_map<VkDescriptorUpdateTemplate,std::vector<Entry>> entries;
    std::unordered_set<VkDescriptorSetLayout> relevant;
    template<class T> static bool matches(unsigned n,const T* e){
        if(!e || n>4)return false;
        for(unsigned j=0;j<n;++j){
            unsigned binding;
            if constexpr(std::is_same_v<T,Entry>)binding=e[j].dstBinding;
            else binding=e[j].binding;
            if(!binding)return (n<=2 && e[j].descriptorType==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) ||
                e[j].descriptorType==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        }
        return false;
    }
    void registerLayout(VkDescriptorSetLayout l,const VkDescriptorSetLayoutCreateInfo& p){
        if(matches(p.bindingCount,p.pBindings) && relevant.insert(l).second)setLayouts.add(l);
    }
    void forgetLayout(VkDescriptorSetLayout l){
        if(relevant.erase(l))setLayouts.remove(l);
    }
    void save(VkDescriptorUpdateTemplate t,const VkDescriptorUpdateTemplateCreateInfo& p){
        if(p.templateType!=VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET || !p.descriptorUpdateEntryCount)return;
        auto first=p.pDescriptorUpdateEntries;
        if(!relevant.count(p.descriptorSetLayout) && !matches(p.descriptorUpdateEntryCount,first))return;
        entries[t].assign(first,first+p.descriptorUpdateEntryCount);
        templates.add(t);
    }
    void forget(VkDescriptorUpdateTemplate t){
        if(entries.erase(t))templates.remove(t);
    }
    // Never dereference a potentially unaligned pointer into pData. Emit one
    // ordinary write at a time, retaining array indices for fail-closed checks.
    template<class F> bool decode(VkDescriptorSet set,VkDescriptorUpdateTemplate t,const void* data,F emit){
        auto it=entries.find(t);
        if(it==entries.end() || !data)return false;
        for(auto& e:it->second)for(unsigned k=0;k<e.descriptorCount;k++){
            if(k && e.stride>(SIZE_MAX-e.offset)/k)return false;
            auto off=e.offset+k*e.stride;
            if(off>PTRDIFF_MAX-sizeof(VkDescriptorImageInfo) || k>UINT32_MAX-e.dstArrayElement)return false;
            auto src=static_cast<const char*>(data)+off;
            VkDescriptorImageInfo image{};
            VkDescriptorBufferInfo buffer{};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,set,e.dstBinding,
                e.dstArrayElement+k,1,e.descriptorType,nullptr,nullptr,nullptr};
            switch(e.descriptorType){
            case VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
            case VK_DESCRIPTOR_TYPE_SAMPLER:
            case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
                memcpy(&image,src,sizeof(image));w.pImageInfo=&image;break;
            case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:
                memcpy(&buffer,src,sizeof(buffer));w.pBufferInfo=&buffer;break;
            default:break;
            }
            emit(w);
        }
        return true;
    }
    void image(VkImage h,const VkImageCreateInfo& p){
        images.erase(h);
        if(p.imageType==VK_IMAGE_TYPE_2D && p.samples==1 && p.mipLevels==1 && p.arrayLayers==1 &&
           (p.format==VK_FORMAT_R32_SFLOAT || p.format==VK_FORMAT_R8_UNORM))
            images[h]={h,p.format,p.extent.width,p.extent.height,p.usage};
    }
    void view(VkImageView h,const VkImageViewCreateInfo& p){
        views.erase(h);
        auto it=images.find(p.image);
        auto r=p.subresourceRange;
        auto m=p.components;
        if(it==images.end() || p.format!=it->second.format || p.flags || p.viewType!=VK_IMAGE_VIEW_TYPE_2D ||
           r.aspectMask!=VK_IMAGE_ASPECT_COLOR_BIT || r.levelCount!=1 || r.layerCount!=1 || r.baseMipLevel ||
           r.baseArrayLayer || (m.r && m.r!=VK_COMPONENT_SWIZZLE_R) || (m.g && m.g!=VK_COMPONENT_SWIZZLE_G) ||
           (m.b && m.b!=VK_COMPONENT_SWIZZLE_B) || (m.a && m.a!=VK_COMPONENT_SWIZZLE_A))return;
        auto v=it->second;
        if(p.pNext){
            auto u=static_cast<const VkImageViewUsageCreateInfo*>(p.pNext);
            if(u->sType!=VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO || u->pNext)return;
            v.use&=u->usage;
        }
        views[h]=v;
    }
    void write(unsigned n,const VkWriteDescriptorSet* w,unsigned m,const VkCopyDescriptorSet* copies){
        for(unsigned i=0;i<n;++i){
            auto& d=w[i];
            if(d.dstBinding>=2)continue;
            if(d.descriptorCount!=1 || d.dstArrayElement || d.pNext){sets.erase(d.dstSet);continue;}
            Slot s{};s.type=d.descriptorType;
            if(s.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && d.pImageInfo)s.image=*d.pImageInfo;
            else if(s.type==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER && d.pBufferInfo)s.buffer=*d.pBufferInfo;
            else s={};
            sets[d.dstSet][d.dstBinding]=s;
        }
        for(unsigned i=0;i<m;i++)sets.erase(copies[i].dstSet);
    }
    Slot slot(VkDescriptorSet set,unsigned index) const {
        auto it=sets.find(set);
        return it==sets.end()?Slot{}:it->second.at(index);
    }
    View get(VkImageView view) const {
        auto i=views.find(view);
        return i==views.end()?View{}:i->second;
    }
    bool source(Slot s,VkFormat format,unsigned w,unsigned h) const {
        auto v=get(s.image.imageView);
        return s.type==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE && (v.use&VK_IMAGE_USAGE_SAMPLED_BIT) &&
            (s.image.imageLayout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ||
             s.image.imageLayout==VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL || s.image.imageLayout==VK_IMAGE_LAYOUT_GENERAL) &&
            v.format==format && v.w==w && v.h==h;
    }
    template<size_t N> bool uniform(Slot s,std::array<uint32_t,N>& words) const {
        auto b=s.buffer;
        if(s.type!=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER || range(b)!=sizeof(words))return false;
        auto it=buffers.find(b.buffer);
        if(it==buffers.end() || b.offset>VK_WHOLE_SIZE-it->second.offset)return false;
        auto j=maps.find(it->second.mem);
        if(j==maps.end())return false;
        auto map=j->second;
        if(map.size==VK_WHOLE_SIZE){
            auto a=allocationSizes.find(it->second.mem);
            if(a==allocationSizes.end() || map.offset>a->second)return false;
            map.size=a->second-map.offset;
        }
        if(b.offset+it->second.offset<map.offset)return false;
        auto delta=b.offset+it->second.offset-map.offset;
        if(!map.ptr || map.size==VK_WHOLE_SIZE || delta>map.size || sizeof(words)>map.size-delta)return false;
        std::memcpy(words.data(),map.ptr+delta,sizeof(words));
        return true;
    }
};
}
