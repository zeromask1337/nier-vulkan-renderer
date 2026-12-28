#pragma once
#include <vulkan/vulkan.h>
#include <atomic>
#include <cstring>
#include <mutex>
#include <span>
#include <unordered_map>
#include "material.hpp"
#include "particles.hpp"
#include "shaders.hpp"

namespace nvr {
using Words = std::span<const uint32_t>;
inline constexpr Words programs[] = { shaders::rigid, shaders::instanced, shaders::skinned };
struct Dispatch {
    PFN_vkCreateGraphicsPipelines create;
    PFN_vkDestroyPipeline destroy;
    PFN_vkCreateShaderModule module;
    PFN_vkDestroyShaderModule release;
    PFN_vkCmdBindPipeline bind;
    PFN_vkCmdDrawIndexed draw;
};

struct Target {
    Stream stream=Stream::other;
    const VkPipelineRenderingCreateInfo* rendering=nullptr;
};

// Admit a complete pipeline only. No library fragments, unknown shader wrappers,
// specializations, foreign layouts, shader objects or state-changing extensions.
inline Target classify(const VkGraphicsPipelineCreateInfo& src) {
    auto* ms=src.pMultisampleState;
    if(src.flags || src.stageCount!=2 || src.renderPass || src.subpass || !src.layout ||
       !src.pStages || !src.pVertexInputState || !src.pInputAssemblyState ||
       src.pInputAssemblyState->topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST ||
       !src.pDepthStencilState || !src.pRasterizationState || !src.pViewportState ||
       !src.pColorBlendState || src.pColorBlendState->attachmentCount!=1 ||
       !ms || (ms->rasterizationSamples!=VK_SAMPLE_COUNT_8_BIT &&
               ms->rasterizationSamples!=VK_SAMPLE_COUNT_4_BIT &&
               ms->rasterizationSamples!=VK_SAMPLE_COUNT_2_BIT) || ms->sampleShadingEnable ||
       ms->alphaToCoverageEnable || ms->alphaToOneEnable)
        return {};
    const uint32_t allSamples=(1u<<unsigned(ms->rasterizationSamples))-1u;
    if(ms->pSampleMask && (*ms->pSampleMask & allSamples)!=allSamples)
        return {};
    auto* r=static_cast<const VkPipelineRenderingCreateInfo*>(src.pNext);
    if(!r || r->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO || r->pNext ||
       r->viewMask || r->colorAttachmentCount!=1 || !r->pColorAttachmentFormats ||
       *r->pColorAttachmentFormats!=VK_FORMAT_R32_SFLOAT ||
       r->depthAttachmentFormat!=VK_FORMAT_D24_UNORM_S8_UINT ||
       r->stencilAttachmentFormat!=VK_FORMAT_D24_UNORM_S8_UINT) return {};
    std::array<char,65> vs{},fs{};
    for(unsigned i=0;i<2;++i) {
        auto& s=src.pStages[i];
        if(s.flags || s.module || !s.pName || strcmp(s.pName,"main") ||
           (s.pSpecializationInfo && s.pSpecializationInfo->mapEntryCount)) return {};
        auto* m=static_cast<const VkShaderModuleCreateInfo*>(s.pNext);
        if(!m || m->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO || m->flags ||
           m->pNext || !m->pCode || !m->codeSize || m->codeSize%4) return {};
        if(s.stage==VK_SHADER_STAGE_VERTEX_BIT) vs=digest(m->pCode,m->codeSize);
        else if(s.stage==VK_SHADER_STAGE_FRAGMENT_BIT) fs=digest(m->pCode,m->codeSize);
        else return {};
    }
    return {stream(vs.data(),fs.data()),r};
}

inline bool eligible(const VkRenderingInfo& r) {
    return !r.flags && !r.viewMask && r.layerCount==1 && r.colorAttachmentCount==1 &&
        r.pColorAttachments && r.pColorAttachments->imageView && r.pDepthAttachment &&
        r.pDepthAttachment->imageView && !r.renderArea.offset.x && !r.renderArea.offset.y &&
        r.renderArea.extent.width==2560 && r.renderArea.extent.height==1440;
}
// The bridge supplies vertex buffer formats, the four existing descriptor
// bindings, and DXVK's full dynamic-state contract. The depth renderer owns its
// modules and pipeline. It neither edits nor replaces the caller's create info.
class PipelineFactory {
    VkDevice device;
    Dispatch api;
    struct Module {
        VkDevice device;
        PFN_vkDestroyShaderModule release;
        VkShaderModule handle{};
        Module(VkDevice d,const Dispatch& vk,Words code): device(d),release(vk.release) {
            VkShaderModuleCreateInfo info{};
            info.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
            info.codeSize=code.size_bytes(); info.pCode=code.data();
            if(vk.module(d,&info,nullptr,&handle)!=VK_SUCCESS) handle={};
        }
        Module(const Module&)=delete;
        ~Module() { if(handle) release(device,handle,nullptr); }
    };
public:
    PipelineFactory(VkDevice d,Dispatch vk): device(d),api(vk) {}
    VkPipeline fragment(const VkGraphicsPipelineCreateInfo& model,Words code) {
        Module pixel(device,api,code);
        if(!pixel.handle) return {};
        VkPipelineShaderStageCreateInfo stages[]={model.pStages[0],model.pStages[1]};
        stages[1].pNext=nullptr;
        stages[1].module=pixel.handle;
        VkGraphicsPipelineCreateInfo info=model;
        info.pStages=stages;
        VkPipeline result{};
        if(api.create(device,VK_NULL_HANDLE,1,&info,nullptr,&result)!=VK_SUCCESS)return {};
        return result;
    }
    VkPipeline create(Target target,const VkGraphicsPipelineCreateInfo& model) const {
        if(target.stream==Stream::other) return {};
        Module vertex(device,api,programs[unsigned(target.stream)]);
        if(!vertex.handle) return {};
        Module fragment(device,api,shaders::depth);
        if(!fragment.handle) return {};
        VkPipelineShaderStageCreateInfo stages[2]{};
        for(auto& stage:stages) {
            stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stage.pName="main";
        }
        stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT; stages[0].module=vertex.handle;
        stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].module=fragment.handle;
        VkPipelineInputAssemblyStateCreateInfo triangles=*model.pInputAssemblyState;
        VkPipelineMultisampleStateCreateInfo sampling=*model.pMultisampleState;
        sampling.sampleShadingEnable=VK_FALSE; sampling.minSampleShading=0;
        VkGraphicsPipelineCreateInfo info{};
        info.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        info.pNext=target.rendering;
        info.stageCount=2; info.pStages=stages;
        info.pVertexInputState=model.pVertexInputState;
        info.pInputAssemblyState=&triangles;
        info.pViewportState=model.pViewportState;
        info.pRasterizationState=model.pRasterizationState;
        info.pMultisampleState=&sampling;
        info.pDepthStencilState=model.pDepthStencilState;
        info.pColorBlendState=model.pColorBlendState;
        info.pDynamicState=model.pDynamicState;
        info.layout=model.layout;
        info.basePipelineIndex=-1;
        VkPipeline result{};
        if(api.create(device,VK_NULL_HANDLE,1,&info,nullptr,&result)!=VK_SUCCESS) return {};
        return result;
    }
};

struct Batch { VkPipeline original{}, native{}; Stream stream=Stream::other; bool small=false; VkExtent2D grid{}; };
struct Counters {
    std::atomic<uint64_t> particlePrograms{}, particleBinds{}, particleFailures{};
    std::atomic<uint64_t> built{}, failed{}, passes{}, switches{};
    std::atomic<uint64_t> draws[3]{}, indices[3]{};
};
struct Indexed {
    uint32_t count,instances,firstIndex;
    int32_t vertexOffset;
    uint32_t firstInstance;
};

class Renderer {
    VkDevice device;
    Dispatch api;
    std::mutex guard;
    std::unordered_map<VkPipeline,Batch> programsByPipeline;
    std::unordered_map<VkCommandBuffer,Batch> scopes;
    std::atomic<uint32_t> activeScopes{0};
    // Writers hold guard. Only the empty check is allowed outside the lock.
    void publishScopeCount() {
        activeScopes.store(static_cast<uint32_t>(scopes.size()),std::memory_order_relaxed);
    }
public:
    const bool opt4=requested4x();
    Counters stats;
    std::atomic<bool> enabled{true}, particles{true};
#ifdef NVR_LAB
    std::atomic<bool> pairedSprites{false};
#endif
    Renderer(VkDevice d,Dispatch vk): device(d),api(vk) {}
    Renderer(const Renderer&)=delete;
    ~Renderer() {
        for(auto& [key,batch]:programsByPipeline) api.destroy(device,batch.native,nullptr);
    }
    void prepare(VkPipeline original,Target target,const VkGraphicsPipelineCreateInfo& model) noexcept {
        if(!original) return;
        if(target.stream==Stream::other) {
            VkPipeline replacement{};

            try {
                Particles sprite;
                if(!sprite.prepare(model,opt4)) return;
                auto& program=sprite.model;
                if(api.create(device,VK_NULL_HANDLE,1,&program,nullptr,&replacement)==VK_SUCCESS &&
                   replacement) {
                    std::lock_guard lock(guard);
                    if(programsByPipeline.emplace(original,Batch{original,replacement,Stream::other}).second) {
                        ++stats.particlePrograms;
                        return;
                    }
                }
            } catch(...) {}
            if(replacement) api.destroy(device,replacement,nullptr);
            ++stats.particleFailures;
            return;
        }
        auto native=PipelineFactory(device,api).create(target,model);
        if(native) {
            try {
                std::lock_guard lock(guard);
                if(programsByPipeline.emplace(original,Batch{original,native,target.stream}).second) {
                    ++stats.built;
                    return;
                }
            } catch(...) { /* Allocation failure leaves the bridge's pipeline usable. */ }
            api.destroy(device,native,nullptr);
        }
        ++stats.failed;
    }
    void forget(VkPipeline original) {
        VkPipeline old{};
        {
            std::lock_guard lock(guard);
            auto it=programsByPipeline.find(original);
            if(it==programsByPipeline.end()) return;
            old=it->second.native;
            programsByPipeline.erase(it);
            // Forget the binding, but keep the scope open for subsequent binds.
            for(auto& [cmd,scope]:scopes)
                if(scope.original==original) scope={};
        }
        api.destroy(device,old,nullptr);
    }
    void begin(VkCommandBuffer cmd,const VkRenderingInfo& r) noexcept {
        if(!eligible(r) || !enabled.load(std::memory_order_relaxed)) return;
        try {
            std::lock_guard lock(guard);
            if(scopes.insert_or_assign(cmd,Batch{}).second) publishScopeCount();
            ++stats.passes;
        } catch(...) { /* No scope means the bridge records normally. */ }
    }
    void cancel(VkCommandBuffer cmd) {
        if(!activeScopes.load(std::memory_order_relaxed)) return;
        std::lock_guard lock(guard);
        if(scopes.erase(cmd)) publishScopeCount();
    }
    void end(VkCommandBuffer cmd) {
        if(!activeScopes.load(std::memory_order_relaxed)) return;
        VkPipeline original{};
        {
            std::lock_guard lock(guard);
            auto it=scopes.find(cmd);
            if(it==scopes.end()) return;
            original=it->second.original;
            scopes.erase(it);
            publishScopeCount();
        }
        // Vulkan retains bound pipelines across rendering scopes.
        if(original) api.bind(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,original);
    }
    VkPipeline bind(VkCommandBuffer cmd,VkPipelineBindPoint point,VkPipeline original) {
        VkPipeline selected=original;
        if(point==VK_PIPELINE_BIND_POINT_GRAPHICS) {
            std::lock_guard lock(guard);
            auto scope=scopes.find(cmd);
            auto p=programsByPipeline.find(original);
            if(p!=programsByPipeline.end() && p->second.stream==Stream::other) {
                if(scope!=scopes.end()) scope->second={};
                bool active=particles.load(std::memory_order_relaxed);
#ifdef NVR_LAB
                if(pairedSprites.load(std::memory_order_relaxed)){
                    timespec t{};
                    clock_gettime(CLOCK_MONOTONIC,&t);
                    fprintf(stderr,"NVR paired particles %lld %d\n",
                        static_cast<long long>(t.tv_sec)*1000000000+t.tv_nsec,int(active));
                }
#endif
                if(active) {
                    selected=p->second.native;
                    ++stats.particleBinds;
                }
            } else if(scope!=scopes.end()) {
                scope->second=(p==programsByPipeline.end()) ? Batch{} : p->second;
                if(scope->second.native) {
                    selected=scope->second.native;
                    ++stats.switches;
                }
            }
        }
        api.bind(cmd,point,selected);
        return selected;
    }
    void draw(VkCommandBuffer cmd,Indexed args) {
        if(activeScopes.load(std::memory_order_relaxed)) {
            Stream s=Stream::other;
            {
                std::lock_guard lock(guard);
                auto scope=scopes.find(cmd);
                if(scope!=scopes.end()) s=scope->second.stream;
            }
            if(s!=Stream::other) {
                const unsigned i=unsigned(s);
                stats.draws[i].fetch_add(1,std::memory_order_relaxed);
                stats.indices[i].fetch_add(uint64_t(args.count)*args.instances,std::memory_order_relaxed);
            }
        }
        // Preserve the original index range, signed base vertex and instance
        // origin. The skinning palette and the following color pass depend on it.
        api.draw(cmd,args.count,args.instances,args.firstIndex,args.vertexOffset,args.firstInstance);
    }
};
}
