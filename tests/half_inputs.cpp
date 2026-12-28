#include "particle_half_inputs.hpp"
#include <cassert>
#include <cstdio>
#include <thread>

template<class T> static T handle(uintptr_t n){return reinterpret_cast<T>(n);}

int main(){
    nvr::particle_half::Inputs inputs;
    const auto image=handle<VkImage>(1);
    const auto view=handle<VkImageView>(2);
    const auto pool=handle<VkDescriptorPool>(3),other=handle<VkDescriptorPool>(4);
    const auto set=handle<VkDescriptorSet>(5),second=handle<VkDescriptorSet>(6);
    const auto key=handle<VkDescriptorUpdateTemplate>(7);
    VkImageCreateInfo ci{};
    ci.imageType=VK_IMAGE_TYPE_2D;ci.format=VK_FORMAT_R32_SFLOAT;ci.extent={2560,1440,1};
    ci.samples=VK_SAMPLE_COUNT_1_BIT;ci.mipLevels=ci.arrayLayers=1;
    ci.usage=VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VkImageViewCreateInfo vi{};
    vi.image=image;vi.format=ci.format;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;
    vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    VkDescriptorImageInfo info{handle<VkSampler>(8),view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w{};
    w.dstSet=set;w.dstBinding=4;w.descriptorCount=1;
    w.descriptorType=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;w.pImageInfo=&info;
    auto depth=[&]{return inputs.depth(set).imageView;};
    auto write=[&]{inputs.write(1,&w,0,nullptr);};
    auto restore=[&]{inputs.image(image,ci);inputs.view(view,vi);write();};
    restore();assert(!depth());
    const VkDescriptorSet sets[]={set,second};
    inputs.allocate(pool,2,sets);
    write();assert(depth()==view && !inputs.depth(set).sampler);
    for(auto layout:{VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}){
        info.imageLayout=layout;write();
        assert(depth()==view && inputs.depth(set).imageLayout==layout);
    }
    auto reject=[&](auto& field,auto bad){
        auto old=field;field=bad;restore();assert(!depth());
        field=old;restore();assert(depth()==view);
    };
    reject(ci.extent.width,1280);reject(ci.extent.height,720);reject(ci.extent.depth,2);
    reject(ci.format,VK_FORMAT_R32_UINT);reject(ci.imageType,VK_IMAGE_TYPE_3D);
    reject(ci.samples,VK_SAMPLE_COUNT_8_BIT);reject(ci.mipLevels,2);reject(ci.arrayLayers,2);
    reject(ci.usage,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    reject(vi.format,VK_FORMAT_R32_UINT);reject(vi.viewType,VK_IMAGE_VIEW_TYPE_2D_ARRAY);
    reject(vi.subresourceRange.baseMipLevel,1);reject(vi.subresourceRange.layerCount,2);
    reject(vi.subresourceRange.aspectMask,VK_IMAGE_ASPECT_DEPTH_BIT);
    reject(vi.components.r,VK_COMPONENT_SWIZZLE_G);
    vi.components.r=VK_COMPONENT_SWIZZLE_R;
    VkImageViewUsageCreateInfo usage{};
    usage.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO;
    usage.usage=VK_IMAGE_USAGE_SAMPLED_BIT;vi.pNext=&usage;
    reject(usage.usage,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT);
    reject(info.imageLayout,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    reject(w.descriptorType,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    reject(w.dstArrayElement,1);reject(w.descriptorCount,2);reject(w.pImageInfo,nullptr);
    reject(w.pNext,&usage);
    inputs.forgetImage(image);assert(!depth());
    inputs.image(image,ci);inputs.view(view,vi);assert(!depth());write();assert(depth()==view);
    inputs.forgetView(view);inputs.view(view,vi);assert(!depth());write();assert(depth()==view);
    inputs.view(view,vi);assert(!depth());write();assert(depth()==view);

    // Unknown writes spilling into t13 and copies after a valid write must
    // invalidate it, while a later scalar overwrite can establish it again.
    auto spill=w;spill.dstBinding=3;spill.descriptorCount=2;
    VkWriteDescriptorSet batch[]={spill,w,spill};
    inputs.write(2,batch,0,nullptr);assert(depth()==view);
    inputs.write(3,batch,0,nullptr);assert(!depth());
    VkCopyDescriptorSet copy{};copy.dstSet=set;
    inputs.write(1,&w,1,&copy);assert(!depth());

    // Binding 4 appears at the end of a much larger, unsorted template.
    std::array<VkDescriptorUpdateTemplateEntry,14> entries{};
    for(unsigned i=0;i<entries.size();++i)
        entries[i]={i+5,0,1,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,0,0};
    entries.back()={4,0,1,VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,3,0};
    VkDescriptorUpdateTemplateCreateInfo t{};
    t.templateType=VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET;
    t.descriptorUpdateEntryCount=entries.size();t.pDescriptorUpdateEntries=entries.data();
    unsigned char bytes[3+sizeof(info)]{};
    std::memcpy(bytes+3,&info,sizeof(info));
    auto decode=[&]{inputs.decode(set,key,bytes);};
    inputs.save(key,t);decode();assert(depth()==view);
    inputs.decode(set,key,nullptr);assert(!depth());
    decode();inputs.forget(key);decode();assert(!depth());
    inputs.save(key,t);decode();assert(depth()==view);
    entries.back().offset=SIZE_MAX;inputs.save(key,t);decode();assert(!depth());
    entries.back().offset=3;inputs.save(key,t);decode();assert(depth()==view);
    entries.back().descriptorCount=2;inputs.save(key,t);decode();assert(!depth());
    entries.back().descriptorCount=1;inputs.save(key,t);decode();assert(depth()==view);

    inputs.decode(second,key,bytes);assert(inputs.depth(second).imageView==view);
    inputs.allocate(other,1,&set);assert(!depth());decode();assert(depth()==view);
    inputs.clearPool(pool);assert(!inputs.depth(second).imageView && depth()==view);
    inputs.freeSets(1,&set);decode();assert(!depth());
    inputs.allocate(other,2,sets);assert(!depth());decode();assert(depth()==view);
    // Independent recording threads may update separate sets simultaneously.
    std::thread worker([&]{
        for(unsigned j=0;j<1000;++j){
            inputs.decode(second,key,bytes);
            assert(inputs.depth(second).imageView==view);
        }
    });
    for(unsigned j=0;j<1000;++j){
        inputs.write(1,&w,1,&copy);assert(!depth());write();assert(depth()==view);
    }
    worker.join();
    inputs.clearPool(other);
    assert(!depth() && !inputs.depth(second).imageView);
    puts("PASS half-grid t13 views, writes, templates, pool reuse and concurrent updates");
}
