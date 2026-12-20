#pragma once
#include "renderer.hpp"
#include "contour.hpp"
#include "bilateral.hpp"
#include <unordered_set>

namespace nvr {
// Screen-space shaders are selected by two complete SPIR-V fingerprints.
// Each row has distinct attachment and sample requirements. In particular,
// the single-sample cascade shader never handles the AA edge repair draw.
enum class ScreenPass { none, velocity, cascade, projectors, volume, fogH, fogV, composite, contour };
inline bool filterPass(ScreenPass p) {
    return p==ScreenPass::fogH || p==ScreenPass::fogV;
}

inline ScreenPass screenPass(const VkGraphicsPipelineCreateInfo& p) {
    constexpr auto none=ScreenPass::none;
    if(p.flags || p.renderPass || p.subpass || !p.layout || !p.pStages ||
       !p.pInputAssemblyState || p.pInputAssemblyState->topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP ||
       !p.pMultisampleState || !p.pRasterizationState || p.pRasterizationState->rasterizerDiscardEnable ||
       p.pRasterizationState->polygonMode!=VK_POLYGON_MODE_FILL ||
       p.pMultisampleState->alphaToCoverageEnable || p.pMultisampleState->alphaToOneEnable ||
       !p.pColorBlendState || p.pColorBlendState->attachmentCount!=1 || p.stageCount!=2)
        return none;
    const auto r=static_cast<const VkPipelineRenderingCreateInfo*>(p.pNext);
    if(!r || r->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO || (r->pNext && static_cast<const VkBaseInStructure*>(r->pNext)->sType!=VK_STRUCTURE_TYPE_ATTACHMENT_SAMPLE_COUNT_INFO_NV) ||
       r->viewMask || r->colorAttachmentCount!=1 || !r->pColorAttachmentFormats)
        return none;
    const auto target=*r->pColorAttachmentFormats;
    const bool mask=target==VK_FORMAT_R8G8B8A8_UNORM;
    if(!mask && target!=VK_FORMAT_B10G11R11_UFLOAT_PACK32)
        return none;
    const auto samples=p.pMultisampleState->rasterizationSamples;
    const bool single=samples==VK_SAMPLE_COUNT_1_BIT;
    if(!single && (p.pMultisampleState->sampleShadingEnable ||
        (samples!=VK_SAMPLE_COUNT_8_BIT && (mask ||
         (samples!=VK_SAMPLE_COUNT_2_BIT && samples!=VK_SAMPLE_COUNT_4_BIT)))))
        return none;

    constexpr auto shadowVS="3612f84b29c77e4205c034eae9eba31060f0f551074773d29747ad7fc26fd7c6";
    constexpr auto screenVS="47b85acb649db203cfc706a647e69f89537b2a01370d3e9d45d846bf69df6268";
    constexpr auto cascadeFS="2952dda34e38a08c46269f2937ec3d349f8797cbb1cfca473c83d13f7ea82757";
    constexpr auto projectorFS="80db319b9ae3a9978692ccf9636a48b0ad2794a9826a68883b184954507057e8";
    constexpr auto projectorCentroid="40b17179e6dffc32fe0c438ecc2b08c017c4424dc35cf7353438a338e2731501";
    constexpr auto velocityFS="7713bf84f7d4e1ad1cb1c6ab032c2eb5a5b3e646a728d0c31a1af98b223cd5b2";
    constexpr auto filterH="ed000ab006211cebfb646b537bc15b725ac1b4f2e8990a9d32a319adef845f85";
    constexpr auto filterV="2ca9b2e8f564083551fb5b80e0ccefb25414bd7ab12d442a1a67e5833d771710";
    constexpr auto volumeFS="9eb59039f7414060ee82445413ec4ed0782a6e5be176c40f52158aac1a5cc0f4";
    bool grade=false;
    for(unsigned i=0;i<2;++i){
        const auto& s=p.pStages[i];
        if(s.stage!=(i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT) ||
           s.flags || s.module || !s.pName || strcmp(s.pName,"main") ||
           (s.pSpecializationInfo && s.pSpecializationInfo->mapEntryCount)) return none;
        auto m=static_cast<const VkShaderModuleCreateInfo*>(s.pNext);
        if(!m || m->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO || m->flags ||
           m->pNext || !m->pCode || !m->codeSize || m->codeSize%4) return none;
        const auto hash=digest(m->pCode,m->codeSize);
        if(i==0){
            grade=!mask && single && !p.pMultisampleState->sampleShadingEnable && contour::vertex==hash.data();
            if(!grade && strcmp(hash.data(),mask?shadowVS:screenVS))return none;
        }else if(grade){
            if(contour::fragment==hash.data())return ScreenPass::contour;
            return none;
        }else if(mask){
            if(single && !strcmp(hash.data(),cascadeFS))return ScreenPass::cascade;
            if(!strcmp(hash.data(),single?projectorFS:projectorCentroid))return ScreenPass::projectors;
        }else if(!p.pMultisampleState->sampleShadingEnable){
            if(!strcmp(hash.data(),"b37e385d32e078e55890dad223dd5b4d5aacb5c4145655a21cc85600be3e11bd"))return ScreenPass::composite;
            if(!strcmp(hash.data(),velocityFS))return ScreenPass::velocity;
            if(single && !strcmp(hash.data(),filterH))return ScreenPass::fogH;
            if(single && !strcmp(hash.data(),filterV))return ScreenPass::fogV;
            if(single && !strcmp(hash.data(),volumeFS))return ScreenPass::volume;
        }
    }
    return none;
}

class Motion {
    struct Alternate { VkPipeline replacement{}; VkPipeline compact{}; VkPipelineLayout layout{}; ScreenPass pass=ScreenPass::none; };
    struct Bindings {
        VkPipeline original{};
        Alternate alternate{};
        VkDescriptorSet heap{};
        int slot=-1;
        bool matched=false;
        VkExtent2D matchedGrid{};
    };
    VkDevice device;
    Dispatch api;
    mutable std::mutex guard;
    std::unordered_map<VkPipeline,Alternate> variants;
    std::unordered_map<VkCommandBuffer,Bindings> commands;
    std::unordered_map<VkDescriptorSet,std::unordered_map<uint32_t,VkSampler>> descriptors;
    std::unordered_set<VkSampler> nearest,comparison,linear;
    std::atomic<bool> active{true};
    std::atomic<unsigned> tracking{0};
public:
    std::atomic<uint64_t> contourBuilt{},contourDraws{},contourFallback{};
    std::atomic<uint64_t> built{},failures{},velocityBuilt{},draws{},fallback{};
    std::atomic<uint64_t> volumeBuilt{},volumeDraws{},volumeFallback{},projectorDraws{};
    std::atomic<uint64_t> shadowBuilt{},shadowDraws{},shadowFallback{};
    std::atomic<bool> enabled{true};
    BilateralInputs inputs;
    bool halfFog=false;
    bool compactFog=false;
    std::atomic<uint64_t> compactPasses{},compactDraws{};
    // Keep the viewport with its command buffer. The application is free
    // to record command buffers on different threads or interleave them.
    std::unordered_map<VkCommandBuffer,VkViewport> viewports;
    unsigned ready[4]{};
    unsigned phase=0;
    VkExtent2D fogGrid{};
    bool onGrid(const VkViewport& vp,VkExtent2D g) const {
        return vp.width==float(g.width) && vp.height==-float(g.height);
    }
    void recording(VkCommandBuffer cmd) noexcept {
        reset(cmd);
        if(compactFog)update([&]{viewports.erase(cmd);});
    }
    void viewport(VkCommandBuffer cmd,unsigned n,const VkViewport* v) noexcept {
        if(compactFog)update([&]{
            if(n!=1 || !v || v->x!=0 || v->y!=-v->height ||
               !(v->width>=1 && v->width<=2560 && v->y>=1 && v->y<=1440) ||
               v->width!=float(uint32_t(v->width)) || v->y!=float(uint32_t(v->y)) ||
               !inputs.grid(uint32_t(v->width),uint32_t(v->y))
               || v->minDepth!=0 || v->maxDepth!=1) viewports.erase(cmd);
            else viewports[cmd]=*v;
        });
    }
    unsigned unit(ScreenPass pass) const {
        return pass==ScreenPass::volume ? 0u : pass==ScreenPass::fogH ? 1u : pass==ScreenPass::fogV ? 2u : 3u;
    }
    std::atomic<uint64_t> filterBuilt{},filterDraws{},filterFallback{},invalidViews{};
    Motion(VkDevice d,Dispatch a):device(d),api(a){}
    ~Motion(){
        for(auto& [key,v]:variants) {
            if(v.compact)api.destroy(device,v.compact,nullptr);
            api.destroy(device,v.replacement,nullptr);
        }
    }
    // A book-keeping failure never suppresses the title's own commands.
    template<class F> void update(F action) noexcept {
        if(!active.load(std::memory_order_relaxed)) return;
        try {
            std::lock_guard lock(guard);
            action();
        } catch(...) {
            ++failures;
            active=false;
        }
    }
    void prepare(VkPipeline key,const VkGraphicsPipelineCreateInfo& model) noexcept {
        if(!key)return;
        const auto pass=screenPass(model);
        if(filterPass(pass) && !inputs.supported)return;
        std::vector<uint32_t> modified;
        Words code;
        switch(pass) {
            case ScreenPass::cascade:    code=shaders::cascade; break;
            case ScreenPass::projectors: code=shaders::cascade_projected; break;
            case ScreenPass::velocity:   code=shaders::motion; break;
            case ScreenPass::fogH:       code=halfFog ? Words(shaders::fog_cell_h) : Words(shaders::fog_h); break;
            case ScreenPass::fogV:       code=halfFog ? Words(shaders::fog_cell_v) : Words(shaders::fog_v); break;
            case ScreenPass::volume:     code=halfFog ? Words(shaders::volume_half) : Words(shaders::volume); break;
            case ScreenPass::composite:
                if(!compactFog)return;
                code=shaders::fog_reconstruct;
                break;
            case ScreenPass::contour: {
                if(!inputs.contour || !inputs.supported)return;
                const auto* m=static_cast<const VkShaderModuleCreateInfo*>(model.pStages[1].pNext);
                if(!contour::apply({m->pCode,m->codeSize/4},modified)){++failures;return;}
                code=modified;
                break;
            }
            default: return;
        }
        VkPipeline p=PipelineFactory(device,api).fragment(model,code);
        if(!p) {++failures;return;}
        VkPipeline extra{};
        if(compactFog)switch(pass) {
          case ScreenPass::volume: extra=PipelineFactory(device,api).fragment(model,shaders::volume_half);break;
          case ScreenPass::fogH: extra=PipelineFactory(device,api).fragment(model,shaders::fog_compact_h);break;
          case ScreenPass::fogV: extra=PipelineFactory(device,api).fragment(model,shaders::fog_compact_v);break;
          default: break;
        }
        update([&]{
            if(variants.emplace(key,Alternate{p,extra,model.layout,pass}).second){
                if(pass==ScreenPass::contour)++contourBuilt;
                else if(filterPass(pass))++filterBuilt;
                else if(pass==ScreenPass::volume)++volumeBuilt;
                else if(pass==ScreenPass::velocity)++velocityBuilt;
                else ++shadowBuilt;
                if(extra || pass==ScreenPass::composite)++ready[unit(pass)];
                p={};extra={}; ++built;
            }
        });
        if(p) api.destroy(device,p,nullptr);
        if(extra) api.destroy(device,extra,nullptr);
    }
    void forget(VkPipeline key) {
        VkPipeline old{},extra{};
        {
            std::lock_guard lock(guard);
            auto it=variants.find(key);
            if(it==variants.end()) return;
            extra=it->second.compact;
            if(extra || it->second.pass==ScreenPass::composite)--ready[unit(it->second.pass)];
            old=it->second.replacement;
            variants.erase(it);
            for(auto i=commands.begin();i!=commands.end();){
                if(i->second.original!=key){++i;continue;}
                i=commands.erase(i);--tracking;
            }
        }
        if(extra)api.destroy(device,extra,nullptr);
        api.destroy(device,old,nullptr);
    }
    void sampler(VkSampler s,const VkSamplerCreateInfo& p) noexcept {
        if(!s || p.anisotropyEnable || p.unnormalizedCoordinates ||
           p.addressModeU!=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE ||
           p.addressModeV!=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE) return;
        if(inputs.contour && p.minFilter==VK_FILTER_LINEAR && p.magFilter==VK_FILTER_LINEAR &&
           !p.compareEnable && p.minLod==0.0f && p.mipLodBias==0.0f)
            update([&]{linear.insert(s);});
        if(p.minFilter==VK_FILTER_NEAREST && p.magFilter==VK_FILTER_NEAREST && !p.compareEnable)
            update([&]{nearest.insert(s);});
        if(p.minFilter==VK_FILTER_LINEAR && p.magFilter==VK_FILTER_LINEAR &&
           p.compareEnable && p.compareOp==VK_COMPARE_OP_GREATER &&
           p.minLod==0.0f && p.mipLodBias==0.0f)
            update([&]{comparison.insert(s);});
    }
    void release(VkSampler s) noexcept {
        update([&]{
            if(!nearest.erase(s) && !comparison.erase(s) && !linear.erase(s))return;
            for(auto& [set,slots]:descriptors)
                std::erase_if(slots,[&](auto& entry){return entry.second==s;});
        });
    }
    void write(unsigned n,const VkWriteDescriptorSet* data,unsigned copies,const VkCopyDescriptorSet* copy) noexcept {
        if((inputs.contour || filterBuilt.load(std::memory_order_relaxed)) &&
           tracking.load(std::memory_order_relaxed))
            update([&]{inputs.write(n,data,copies);});
        for(unsigned i=0;i<n;++i){
            auto& w=data[i];
            if(w.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLER || w.dstBinding!=0)continue;
            update([&]{
                auto& set=descriptors[w.dstSet];
                for(uint32_t j=0;j<w.descriptorCount;++j){
                    auto index=w.dstArrayElement+j;
                    auto s=w.pImageInfo?w.pImageInfo[j].sampler:VK_NULL_HANDLE;
                    if(nearest.count(s)||comparison.count(s)||linear.count(s))set[index]=s;
                    else set.erase(index);
                }
            });
        }
        if(copies)update([&]{for(unsigned i=0;i<copies;++i) descriptors.erase(copy[i].dstSet);});
    }
    void reset(VkCommandBuffer cmd) noexcept {
        if(tracking.load(std::memory_order_relaxed))
            update([&]{if(commands.erase(cmd))--tracking;});
    }
    void bind(VkCommandBuffer cmd,VkPipeline p) noexcept {
        if(!built.load(std::memory_order_relaxed)) return;
        update([&]{
            auto it=variants.find(p);
            if(it==variants.end() || !enabled.load(std::memory_order_relaxed)){
                if(commands.erase(cmd))--tracking;
            }else{
                if(filterPass(it->second.pass) || it->second.pass==ScreenPass::contour)inputs.take(VK_NULL_HANDLE);
                auto [q,inserted]=commands.insert_or_assign(cmd,Bindings{p,it->second});
                if(inserted)++tracking;
            }
        });
    }
    void sets(VkCommandBuffer cmd,VkPipelineLayout layout,uint32_t first,uint32_t n,const VkDescriptorSet* sets) noexcept {
        if(!tracking.load(std::memory_order_relaxed))return;
        update([&]{
            auto it=commands.find(cmd);
            if(it==commands.end())return;
            auto& c=it->second;
            if(layout!=c.alternate.layout) {
                c.heap={};c.matched=false;
            } else {
                if(first==0 && n)c.heap=sets[0];
                const bool grade=c.alternate.pass==ScreenPass::contour;
                if((filterPass(c.alternate.pass) || grade) && first<=1 && n>1-first)
                    c.matched=inputs.take(sets[1-first],grade,&c.matchedGrid);
            }
        });
    }
    void constants(VkCommandBuffer cmd,VkPipelineLayout layout,unsigned offset,unsigned size,const void* bytes) noexcept {
        if(!tracking.load(std::memory_order_relaxed))return;
        update([&]{
            auto it=commands.find(cmd);
            if(it==commands.end())return;
            auto& c=it->second;
            c.slot=-1;
            if(layout==c.alternate.layout && !offset && size==((c.alternate.pass==ScreenPass::volume || c.alternate.pass==ScreenPass::contour)?8u:4u) && bytes){
                uint16_t slot{};
                // The grading fragment uses the third sampler for a linear,
                // clamped bloom fetch. Reuse it for the neighboring samples.
                size_t at=c.alternate.pass==ScreenPass::contour ? 4 : 2;
                memcpy(&slot,static_cast<const char*>(bytes)+at,2);
                uint16_t color{};
                memcpy(&color,bytes,2);
                if(!filterPass(c.alternate.pass) || color==slot)c.slot=slot;
            }
        });
    }
    // The pinned bridge writes the global sampler array through ordinary
    // descriptor writes and does not change a live slot until all its uses retire.
    Batch select(VkCommandBuffer cmd) noexcept {
        Batch result{};
        if(!tracking.load(std::memory_order_relaxed))return result;
        update([&]{
            auto it=commands.find(cmd);
            if(it==commands.end())return;
            auto& c=it->second;
            auto heap=descriptors.find(c.heap);
            const auto pass=c.alternate.pass;
            const bool volume=pass==ScreenPass::volume;
            const bool shadow=pass==ScreenPass::cascade || pass==ScreenPass::projectors;
            const bool fog=filterPass(pass);
            if(pass==ScreenPass::contour){
                if(!c.original || !c.matched || c.slot<0 || heap==descriptors.end()) { ++contourFallback;return; }
                auto slot=heap->second.find(unsigned(c.slot));
                if(slot==heap->second.end() || !linear.count(slot->second)) { ++contourFallback;return; }
                result={c.original,c.alternate.replacement,Stream::other};
                ++contourDraws;
                return;
            }
            if(pass==ScreenPass::composite){
                if(phase==3 && viewports.count(cmd) && onGrid(viewports.at(cmd),fogGrid)) {
                    result={c.original,c.alternate.replacement,Stream::other};
                    ++compactDraws;
                }
                phase=0;
                return;
            }
            if(fog && (!c.matched || (inputs.menu && compactFog &&
                (!viewports.count(cmd) || !onGrid(viewports.at(cmd),c.matchedGrid))))){++invalidViews;return;}
            auto& misses=fog?filterFallback:volume?volumeFallback:shadow?shadowFallback:fallback;
            if(!c.original || c.slot<0 || heap==descriptors.end()) { ++misses;return; }
            // Volume integration samples through the original three slots.
            // Velocity and shadow filters require specific hardware filtering.
            if(!volume) {
                auto entry=heap->second.find(unsigned(c.slot));
                auto& accepted=shadow?comparison:nearest;
                if(entry==heap->second.end() || !accepted.count(entry->second)) { ++misses;return; }
            }
            if(pass==ScreenPass::projectors)++projectorDraws;
            ++(fog?filterDraws:volume?volumeDraws:shadow?shadowDraws:draws);
            if (volume) {
                phase=0;
                fogGrid={};
                if(auto vp=viewports.find(cmd);vp!=viewports.end())
                    fogGrid={uint32_t(vp->second.width),uint32_t(vp->second.y)};
            }
            if ((volume||fog) && compactFog && c.alternate.compact && viewports.count(cmd) &&
                onGrid(viewports.at(cmd),fogGrid) && phase==unit(pass) && ready[0] && ready[1] && ready[2] && ready[3]) {
                result={c.original,c.alternate.compact,Stream::other,true,fogGrid};
                ++phase;
                ++compactPasses;
                return;
            }
            result={c.original,c.alternate.replacement,Stream::other};
        });
        return result;
    }
};
}
