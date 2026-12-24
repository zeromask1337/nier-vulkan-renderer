#pragma once
#include "material.hpp"
#include <mutex>
#include <unordered_set>
#include <unordered_map>

namespace nvr {
// Only creation-time metadata. A layout retains its contract even if the
// application subsequently releases the descriptor set layouts.
struct Bloom {
    static bool requested(){
        const char* s=std::getenv("NIER_BLOOM_OPT");
        return !s || !std::strcmp(s,"1");
    }
    const bool enabled=requested();
    std::mutex guard;
    std::unordered_map<VkDescriptorSetLayout,unsigned> sets;
    std::unordered_set<VkPipelineLayout> layouts;
    std::atomic<uint64_t> programs{};

    void remember(VkDescriptorSetLayout h,const VkDescriptorSetLayoutCreateInfo& p) noexcept {
        if(!enabled || !p.pBindings)return;
        unsigned mask=0;
        for(unsigned i=0;i<p.bindingCount;++i){
            auto& b=p.pBindings[i];
            if(!(b.stageFlags&VK_SHADER_STAGE_FRAGMENT_BIT) || !b.descriptorCount)continue;
            if(!b.binding && b.descriptorType==VK_DESCRIPTOR_TYPE_SAMPLER)mask|=1;
            if(!b.binding && b.descriptorType==VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE)mask|=2;
            if(b.binding<3 && b.descriptorType==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER)mask|=4u<<b.binding;
        }
        try { std::lock_guard lock(guard);sets.emplace(h,mask); } catch(...) {}
    }
    void remember(VkPipelineLayout h,const VkPipelineLayoutCreateInfo& p) noexcept {
        if(!enabled || p.setLayoutCount<3 || !p.pSetLayouts || !p.pPushConstantRanges)return;
        for(unsigned i=0;i<p.pushConstantRangeCount;++i){
            auto& r=p.pPushConstantRanges[i];
            if(r.offset || r.size<4 || !(r.stageFlags&VK_SHADER_STAGE_FRAGMENT_BIT))continue;
            try {
                std::lock_guard lock(guard);
                constexpr unsigned required[]={1,2,28};
                for(unsigned j=0;j<3;++j){
                    auto it=sets.find(p.pSetLayouts[j]);
                    if(it==sets.end() || (it->second&required[j])!=required[j])return;
                }
                layouts.insert(h);
            } catch(...) {}
            return;
        }
    }
    bool matches(const VkGraphicsPipelineCreateInfo& p){
        if(!enabled || !p.layout || p.flags || p.renderPass || p.subpass ||
           p.stageCount!=2 || !p.pStages || !p.pMultisampleState ||
           p.pMultisampleState->rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT)return false;
        auto r=static_cast<const VkPipelineRenderingCreateInfo*>(p.pNext);
        if(!r || r->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO ||
           r->colorAttachmentCount!=1 || !r->pColorAttachmentFormats ||
           *r->pColorAttachmentFormats!=VK_FORMAT_B10G11R11_UFLOAT_PACK32)return false;
        { std::lock_guard lock(guard);if(!layouts.count(p.layout))return false; }
        constexpr const char* sha[]={
            "47b85acb649db203cfc706a647e69f89537b2a01370d3e9d45d846bf69df6268",
            "4eb59fc8159f01e050fb630502e4d89dfcebe1c5623a66b82733b25aa0db4e7c"};
        for(unsigned i=0;i<2;++i){
            auto& s=p.pStages[i];
            if(s.stage!=(i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT) ||
               s.flags || s.module || !s.pName || strcmp(s.pName,"main") ||
               (s.pSpecializationInfo && s.pSpecializationInfo->mapEntryCount))return false;
            auto m=static_cast<const VkShaderModuleCreateInfo*>(s.pNext);
            if(!m || m->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO || m->flags ||
               m->pNext || !m->pCode || !m->codeSize || m->codeSize%4 ||
               strcmp(digest(m->pCode,m->codeSize).data(),sha[i]))return false;
        }
        return true;
    }
};
}
