#pragma once
#include <cstdio>
#include "renderer.hpp"
#include "post.hpp"
#include "bilateral.hpp"
#include "cascade.hpp"
#include <unordered_set>

namespace nvr {
// Screen-space shaders are selected by two complete SPIR-V fingerprints.
// Each row has distinct attachment and sample requirements. In particular,
// the single-sample cascade shader never handles the AA edge repair draw.
enum class ScreenPass { none, velocity, cascade, projectors, volume, fogH, fogV, composite, contour,
                        lut, smooth, depthAO, upsample };
inline unsigned postBit(ScreenPass p) {
    switch(p){
        case ScreenPass::lut: return post::lutBit;
        case ScreenPass::smooth: return post::smoothBit;
        case ScreenPass::depthAO: return post::depthBit;
        case ScreenPass::upsample: return post::upsampleBit;
        default: return 0;
    }
}
inline bool postState(const VkGraphicsPipelineCreateInfo& p,const VkPipelineRenderingCreateInfo& r,bool allowDepth=false) {
    const auto& ms=*p.pMultisampleState;
    const auto& blend=*p.pColorBlendState;
    // DXVK expands the full component mask of R8 to RGBA. Only R is
    // stored. Forbid blending or dynamic state that could consume alpha.
    if(r.pNext || !screenDepth(r,allowDepth) ||
       ms.pNext || ms.flags || ms.rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT ||
       ms.sampleShadingEnable || (ms.pSampleMask && !(*ms.pSampleMask&1)) ||
       blend.pNext || blend.flags || blend.logicOpEnable || !blend.pAttachments ||
       blend.pAttachments->blendEnable || blend.pAttachments->colorWriteMask!=15)return false;
    auto d=p.pDynamicState;
    if(!d)return true;
    if(d->pNext || d->flags || (d->dynamicStateCount && !d->pDynamicStates))return false;
    for(unsigned i=0;i<d->dynamicStateCount;++i)switch(d->pDynamicStates[i]){
        case VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT:
        case VK_DYNAMIC_STATE_SAMPLE_MASK_EXT:
        case VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT:
        case VK_DYNAMIC_STATE_ALPHA_TO_ONE_ENABLE_EXT:
        case VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT:
        case VK_DYNAMIC_STATE_COLOR_BLEND_EQUATION_EXT:
        case VK_DYNAMIC_STATE_COLOR_BLEND_ADVANCED_EXT:
        case VK_DYNAMIC_STATE_COLOR_WRITE_ENABLE_EXT:
        case VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT:
        case VK_DYNAMIC_STATE_LOGIC_OP_ENABLE_EXT:
        case VK_DYNAMIC_STATE_LOGIC_OP_EXT:return false;
        default:break;
    }
    return true;
}
inline bool filterPass(ScreenPass p) {
    return p==ScreenPass::fogH || p==ScreenPass::fogV;
}

inline ScreenPass screenPass(const VkGraphicsPipelineCreateInfo& p,unsigned postMode=0,bool opt4=requested4x()) {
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
    const bool aoTarget=(postMode&(post::smoothBit|post::depthBit|post::upsampleBit)) && target==VK_FORMAT_R8_UNORM;
    if(!mask && !aoTarget && target!=VK_FORMAT_B10G11R11_UFLOAT_PACK32)
        return none;
    const auto samples=p.pMultisampleState->rasterizationSamples;
    const bool single=samples==VK_SAMPLE_COUNT_1_BIT;
    if(mask && samples==VK_SAMPLE_COUNT_4_BIT && (r->pNext || p.pMultisampleState->pNext))return none;
    if(!single && (p.pMultisampleState->sampleShadingEnable ||
        (!nativeMsaa(samples,opt4) && (mask ||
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
            grade=!aoTarget && !mask && single && !p.pMultisampleState->sampleShadingEnable && contour::vertex==hash.data();
            if(!grade && strcmp(hash.data(),mask?shadowVS:screenVS))return none;
        }else if(aoTarget){
            if(!postState(p,*r,ao::upsampleId==hash.data() && fsrOptions()))return none;
            if((postMode&post::upsampleBit) && ao::upsampleId==hash.data())return ScreenPass::upsample;
            if((postMode&post::smoothBit) && ao::smoothId==hash.data())return ScreenPass::smooth;
            if((postMode&post::depthBit) && post::depthId==hash.data())return ScreenPass::depthAO;
            return none;
        }else if(grade){
            if(contour::fragment==hash.data()){
                if(postMode&post::lutBit)return postState(p,*r)?ScreenPass::lut:none;
                return ScreenPass::contour;
            }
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
    struct Alternate {
        VkPipeline replacement{},compact{};
        VkPipelineLayout layout{};
        ScreenPass pass=ScreenPass::none;
        VkPipeline fast{};
    };
    struct Bindings {
        VkPipeline original{};
        Alternate alternate{};
        VkDescriptorSet heap{};
        VkDescriptorSet sources{};
        int slot=-1,pointSlot=-1,s1=-1,s3=-1;
        bool matched=false;
        VkExtent2D matchedGrid{};
    };
    VkDevice device;
    Dispatch api;
    mutable std::mutex guard;
    std::unordered_map<VkPipeline,Alternate> variants;
    std::unordered_map<VkCommandBuffer,Bindings> commands;
    std::unordered_map<VkDescriptorSet,std::unordered_map<uint32_t,VkSampler>> descriptors;
    enum SamplerRole : unsigned {
        nearest=1,comparison=2,linear=4,point=8,strictComparison=16,lutSampler=32,aoSampler=64
    };
    std::unordered_map<VkSampler,unsigned> samplers;
    bool accepts(VkSampler s,SamplerRole role) const {
        auto i=samplers.find(s);
        return i!=samplers.end() && (i->second&role);
    }
    std::unordered_set<VkDescriptorPool> samplerPools;
    std::atomic<bool> active{true};
    std::atomic<unsigned> tracking{0},fastPipelines{0},postTracking{0};
    bool trackingImages() const {
        return inCascadeScope() || (postMode && postTracking.load(std::memory_order_relaxed));
    }
    static bool needsSources(const Alternate& a){
        return postBit(a.pass) || (a.fast && a.pass==ScreenPass::contour);
    }
    void leavePost(const Bindings& c){
        if(needsSources(c.alternate) && --postTracking==0 && !inCascadeScope())inputs.clearSets();
    }
public:
    std::atomic<uint64_t> contourBuilt{},contourDraws{},contourFallback{};
    std::atomic<uint64_t> built{},failures{},velocityBuilt{},draws{},fallback{};
    std::atomic<uint64_t> volumeBuilt{},volumeDraws{},volumeFallback{},projectorDraws{};
    std::atomic<uint64_t> shadowBuilt{},shadowDraws{},shadowFallback{};
    std::atomic<bool> enabled{true};
    BilateralInputs inputs;
    const bool opt4=requested4x();
    const bool motionDiscard=post::fastEnabled("NIER_MOTION_DISCARD");
    const CascadeMode cascadeMode;
    CascadeInputs cascade{inputs};
    const bool aoFast=post::fastEnabled("NIER_AO_FAST");
    const bool contourFast=post::fastEnabled("NIER_CONTOUR_FAST");
    const unsigned postMode;
    std::atomic<uint64_t> fusedDraws{};
    struct Counts {std::atomic<uint64_t> draws{},fallback{};};
    std::array<Counts,4> postStats{};
    ScreenPass identify(const VkGraphicsPipelineCreateInfo& p) const {
        // Explicit contour rendering uses the same starting shader as R50.
        return screenPass(p,inputs.contour ? postMode&~post::lutBit : postMode,opt4);
    }
    std::atomic<uint64_t> cascadeFastDraws{},cascadeSafe9Draws{},cascadeBaseDraws{},cascadeFastFallback{};
    std::array<std::atomic<uint64_t>,unsigned(CascadeMiss::count)> cascadeMiss{};
    bool fastMode() const {return cascadeMode==CascadeMode::fast || cascadeMode==CascadeMode::c4;}
    bool inCascadeScope() const {return fastMode() && cascade.rendering.load(std::memory_order_relaxed);}
    void rendering(VkCommandBuffer cmd,const VkRenderingInfo& r) noexcept {
        if(fastPipelines.load(std::memory_order_relaxed))
            update([&]{
                if(inCascadeScope()){
                    cascade.end(cmd);
                    if(!trackingImages())inputs.clearSets();
                }
                cascade.begin(cmd,r);
            });
    }
    void vertices(VkCommandBuffer cmd,CascadeStrip::Streams streams) noexcept {
        if(inCascadeScope())update([&]{cascade.vertices(cmd,streams);});
    }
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
        if(compactFog || cascade.strip.waiting())update([&]{
            if(cascade.strip.waiting())cascade.strip.reset(cmd);
            if(compactFog)viewports.erase(cmd);
        });
    }
    void viewport(VkCommandBuffer cmd,unsigned n,const VkViewport* v) noexcept {
        if(compactFog || inCascadeScope())update([&]{
            if(fastMode())cascade.viewport(cmd,n,v);
            if(!compactFog)return;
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
    Motion(VkDevice d,Dispatch a):device(d),api(a),cascadeMode(nvr::cascadeMode()),postMode(post::mode() | (aoFast?post::upsampleBit:0)){
        inputs.postMode=postMode;
    }
    ~Motion(){
        for(auto& [key,v]:variants) {
            if(v.fast)api.destroy(device,v.fast,nullptr);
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
    void prepare(VkPipeline key,ScreenPass pass,const VkGraphicsPipelineCreateInfo& model) noexcept {
        if(!key)return;
        if(filterPass(pass) && !inputs.supported)return;
        std::vector<uint32_t> modified;
        Words code;
        switch(pass) {
            case ScreenPass::cascade:
                code=cascadeMode==CascadeMode::base ? Words(shaders::cascade) : Words(shaders::cascade_safe9);
                break;
            case ScreenPass::projectors: code=shaders::cascade_projected; break;
            case ScreenPass::velocity:   code=motionDiscard?Words(shaders::motion_discard):Words(shaders::motion); break;
            case ScreenPass::fogH:       code=halfFog ? Words(shaders::fog_cell_h) : Words(shaders::fog_h); break;
            case ScreenPass::fogV:       code=halfFog ? Words(shaders::fog_cell_v) : Words(shaders::fog_v); break;
            case ScreenPass::volume:     code=halfFog ? Words(shaders::volume_half) : Words(shaders::volume); break;
            case ScreenPass::composite:
                if(!compactFog)return;
                code=shaders::fog_reconstruct;
                break;
            case ScreenPass::lut: case ScreenPass::smooth: case ScreenPass::depthAO: case ScreenPass::upsample: {
                const auto bit=postBit(pass);
                if(!(postMode&bit))return;
                const auto* m=static_cast<const VkShaderModuleCreateInfo*>(model.pStages[1].pNext);
                if(!post::rewrite({m->pCode,m->codeSize/4},bit,modified)){++failures;return;}
                code=modified;
                break;
            }
            case ScreenPass::contour: {
                if(!inputs.contour || !inputs.supported)return;
                const auto* m=static_cast<const VkShaderModuleCreateInfo*>(model.pStages[1].pNext);
                if(!contour::apply({m->pCode,m->codeSize/4},modified,contourFast)){++failures;return;}
                code=modified;
                break;
            }
            default: return;
        }
        VkPipeline p=PipelineFactory(device,api).fragment(model,code);
        if(!p) {++failures;return;}
        VkPipeline extra{},fast{};
        if(pass==ScreenPass::contour && contourFast && (postMode&post::lutBit) &&
           postState(model,*static_cast<const VkPipelineRenderingCreateInfo*>(model.pNext))){
            const auto* m=static_cast<const VkShaderModuleCreateInfo*>(model.pStages[1].pNext);
            post::Code lut;
            if(post::rewrite({m->pCode,m->codeSize/4},post::lutBit,lut) &&
               contour::apply(lut,modified,true,true))
                fast=PipelineFactory(device,api).fragment(model,modified);
            if(!fast)++failures;
        }
        if(pass==ScreenPass::cascade && fastMode() && cascadeLayout(model)){
            fast=PipelineFactory(device,api).fragment(model,cascadeMode==CascadeMode::c4 ?
                Words(shaders::cascade_c4):Words(shaders::cascade_fast));
            if(!fast)++failures;
        }
        if(compactFog)switch(pass) {
          case ScreenPass::volume: extra=PipelineFactory(device,api).fragment(model,shaders::volume_half);break;
          case ScreenPass::fogH: extra=PipelineFactory(device,api).fragment(model,shaders::fog_compact_h);break;
          case ScreenPass::fogV: extra=PipelineFactory(device,api).fragment(model,shaders::fog_compact_v);break;
          default: break;
        }
        update([&]{
            if(variants.emplace(key,Alternate{p,extra,model.layout,pass,fast}).second){
                if(pass==ScreenPass::contour)++contourBuilt;
                else if(filterPass(pass))++filterBuilt;
                else if(pass==ScreenPass::volume)++volumeBuilt;
                else if(pass==ScreenPass::velocity){
                    if(!velocityBuilt.fetch_add(1) && motionDiscard)
                        std::fprintf(stderr,"NVR motionDiscard=1\n");
                }
                else if(!postBit(pass))++shadowBuilt;
                if(extra || pass==ScreenPass::composite)++ready[unit(pass)];
                if(fast && pass==ScreenPass::cascade)++fastPipelines;
                p={};extra={};fast={}; ++built;
            }
        });
        if(fast)api.destroy(device,fast,nullptr);
        if(p) api.destroy(device,p,nullptr);
        if(extra) api.destroy(device,extra,nullptr);
    }
    void forget(VkPipeline key) {
        VkPipeline old{},extra{},fast{};
        {
            std::lock_guard lock(guard);
            auto it=variants.find(key);
            if(it==variants.end()) return;
            extra=it->second.compact;
            fast=it->second.fast;
            if(fast && it->second.pass==ScreenPass::cascade)--fastPipelines;
            if(extra || it->second.pass==ScreenPass::composite)--ready[unit(it->second.pass)];
            old=it->second.replacement;
            variants.erase(it);
            for(auto i=commands.begin();i!=commands.end();){
                if(i->second.original!=key){++i;continue;}
                leavePost(i->second);i=commands.erase(i);--tracking;
            }
        }
        if(fast)api.destroy(device,fast,nullptr);
        if(extra)api.destroy(device,extra,nullptr);
        api.destroy(device,old,nullptr);
    }
    void sampler(VkSampler s,const VkSamplerCreateInfo& p) noexcept {
        if(!s)return;
        unsigned roles=postMode&post::lutBit?unsigned(lutSampler):0;
        bool clamp=!p.anisotropyEnable && !p.unnormalizedCoordinates &&
            p.addressModeU==VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE &&
            p.addressModeV==VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if(clamp && p.minFilter==VK_FILTER_NEAREST && p.magFilter==VK_FILTER_NEAREST && !p.compareEnable){
            roles|=nearest;
            if(!p.pNext && p.minLod==0 && p.mipLodBias==0){
                if(fastMode() && !p.flags)roles|=point;
                if((postMode&(post::smoothBit|post::depthBit|post::upsampleBit)) && !(p.flags&~VK_SAMPLER_CREATE_NON_SEAMLESS_CUBE_MAP_BIT_EXT) &&
                   p.addressModeW==VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE &&
                   p.mipmapMode==VK_SAMPLER_MIPMAP_MODE_NEAREST)roles|=aoSampler;
            }
        }
        if(clamp && p.minFilter==VK_FILTER_LINEAR && p.magFilter==VK_FILTER_LINEAR &&
           p.minLod==0 && p.mipLodBias==0){
            if(inputs.contour && !p.compareEnable)roles|=linear;
            if(p.compareEnable && p.compareOp==VK_COMPARE_OP_GREATER){
                roles|=comparison;
                if(cascadeMode!=CascadeMode::base && !p.pNext && !p.flags)roles|=strictComparison;
            }
        }
        if(roles)update([&]{samplers[s]=roles;});
    }
    void release(VkSampler s) noexcept {
        update([&]{
            if(!samplers.erase(s))return;
            for(auto& [set,slots]:descriptors)
                std::erase_if(slots,[&](auto& entry){return entry.second==s;});
        });
    }
    void invalidate(VkDescriptorSet set){
        descriptors.erase(set);
        inputs.invalidate(set);
        for(auto& [key,c]:commands){
            if(c.heap==set)c.heap={};
            if(c.sources==set)c.sources={};
        }
    }
    void invalidateSets(uint32_t n,const VkDescriptorSet* sets) noexcept {
        update([&]{for(uint32_t i=0;i<n;++i)invalidate(sets[i]);});
    }
    // DXVK uses one long-lived sampler heap and frequently resets unrelated
    // image pools. Keep the heap across those resets. A concurrent reset can
    // conservatively discard a short-lived image proof, never manufacture one.
    void pool(VkDescriptorPool pool,const VkDescriptorPoolCreateInfo& p) noexcept {
        for(uint32_t i=0;i<p.poolSizeCount;++i)
            if(p.pPoolSizes[i].type==VK_DESCRIPTOR_TYPE_SAMPLER){
                update([&]{samplerPools.insert(pool);});
                break;
            }
    }
    bool trackingPost() const {return postTracking.load(std::memory_order_relaxed)!=0;}
    bool trackingSources() const {return trackingImages();}
    std::unordered_map<VkDescriptorSet,VkDescriptorPool> owners;
    void owner(VkDescriptorSet set,VkDescriptorPool pool) noexcept {
        update([&]{owners[set]=pool;inputs.invalidate(set);});
    }
    void clearPool(VkDescriptorPool pool,bool destroy) noexcept {
        update([&]{
            // The async recycler can reset an unrelated pool between the
            // fullscreen bind and draw. Keep only proven live sources.
            if(owners.empty())inputs.clearSets();
            else inputs.retain([&](VkDescriptorSet set){
                auto i=owners.find(set);
                return i!=owners.end() && i->second!=pool;
            });
            bool heap=destroy?samplerPools.erase(pool):samplerPools.count(pool);
            if(heap)descriptors.clear();
            for(auto& [key,c]:commands){
                if(heap)c.heap={};
                auto i=owners.find(c.sources);
                if(i==owners.end() || i->second==pool)c.sources={};
            }
            if(destroy)std::erase_if(owners,[&](auto& e){return e.second==pool;});
        });
    }
    void write(unsigned n,const VkWriteDescriptorSet* data,unsigned copies,const VkCopyDescriptorSet* copy) noexcept {
        const bool bilateral=(inputs.contour || filterBuilt.load(std::memory_order_relaxed)) &&
            tracking.load(std::memory_order_relaxed);
        const bool images=trackingImages();
        if(!bilateral && !images && !copies){
            unsigned i=0;
            while(i<n && data[i].descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLER)++i;
            if(i==n)return;
        }
        update([&]{
            if(bilateral)inputs.write(n,data,copies);
            const bool sources=images && trackingImages();
            for(unsigned i=0;i<n;++i){
                auto& w=data[i];
                if(sources){
                    if(!w.dstBinding && w.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLER &&
                       descriptors.count(w.dstSet))invalidate(w.dstSet);
                    inputs.writeSource(w);
                }
                if(w.descriptorType!=VK_DESCRIPTOR_TYPE_SAMPLER || w.dstBinding!=0)continue;
                if(!w.dstSet || w.pNext || !w.descriptorCount || !w.pImageInfo){
                    invalidate(w.dstSet);
                    continue;
                }
                auto& set=descriptors[w.dstSet];
                for(uint32_t j=0;j<w.descriptorCount;++j){
                    auto index=w.dstArrayElement+j;
                    auto s=w.pImageInfo[j].sampler;
                    if(samplers.count(s))set[index]=s;
                    else set.erase(index);
                }
            }
            // Vulkan applies descriptor copies after all ordinary writes.
            for(unsigned i=0;i<copies;++i)invalidate(copy[i].dstSet);
        });
    }
    void reset(VkCommandBuffer cmd) noexcept {
        if(tracking.load(std::memory_order_relaxed) || inCascadeScope())
            update([&]{
                auto i=commands.find(cmd);
                if(i!=commands.end()){leavePost(i->second);commands.erase(i);--tracking;}
                if(inCascadeScope()){
                    cascade.end(cmd);
                    if(!trackingImages())inputs.clearSets();
                }
            });
    }
    void bind(VkCommandBuffer cmd,VkPipeline p) noexcept {
        if(!built.load(std::memory_order_relaxed)) return;
        update([&]{
            auto it=variants.find(p);
            if(it==variants.end() || !enabled.load(std::memory_order_relaxed)){
                auto i=commands.find(cmd);
                if(i!=commands.end()){leavePost(i->second);commands.erase(i);--tracking;}
                return;
            }
            if(filterPass(it->second.pass) || it->second.pass==ScreenPass::contour)inputs.take(VK_NULL_HANDLE);
            auto [q,inserted]=commands.try_emplace(cmd);
            if(inserted)++tracking;
            else leavePost(q->second);
            q->second=Bindings{p,it->second};
            if(needsSources(it->second))++postTracking;
        });
    }
    void sets(VkCommandBuffer cmd,VkPipelineLayout layout,uint32_t first,uint32_t n,const VkDescriptorSet* sets) noexcept {
        if(!tracking.load(std::memory_order_relaxed))return;
        update([&]{
            auto it=commands.find(cmd);
            if(it==commands.end())return;
            auto& c=it->second;
            if(layout!=c.alternate.layout) {
                c.heap={};c.sources={};c.matched=false;
            } else {
                if(first==0 && n)c.heap=sets[0];
                if((c.alternate.pass==ScreenPass::cascade || needsSources(c.alternate)) && first<=1 && n>1-first)
                    c.sources=sets[1-first];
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
            c.slot=c.pointSlot=c.s1=c.s3=-1;
            if(postBit(c.alternate.pass)){
                const bool lut=c.alternate.pass==ScreenPass::lut;
                if(layout!=c.alternate.layout || offset || size!=(lut?8u:4u) || !bytes)return;
                // R50 s1/s3 are uint16 at offsets 2 and 6. AO reads t0 with s0.
                uint16_t slots[4]{};
                memcpy(slots,bytes,size);
                c.slot=slots[lut?1:0];
                if(lut)c.pointSlot=slots[3];
                return;
            }
            if(layout==c.alternate.layout && !offset && size==((c.alternate.pass==ScreenPass::volume || c.alternate.pass==ScreenPass::contour)?8u:4u) && bytes){
                if(c.alternate.pass==ScreenPass::contour){
                    uint16_t slots[4];
                    memcpy(slots,bytes,8);
                    c.s1=slots[1];c.s3=slots[3];
                }
                uint16_t slot{};
                // The grading fragment uses the third sampler for a linear,
                // clamped bloom fetch. Reuse it for the neighboring samples.
                size_t at=c.alternate.pass==ScreenPass::contour ? 4 : 2;
                memcpy(&slot,static_cast<const char*>(bytes)+at,2);
                uint16_t color{};
                memcpy(&color,bytes,2);
                c.pointSlot=color;
                if(!filterPass(c.alternate.pass) || color==slot)c.slot=slot;
            }
        });
    }
    // The pinned bridge writes the global sampler array through ordinary
    // descriptor writes and does not change a live slot until all its uses retire.
    Batch select(VkCommandBuffer cmd,bool strip=true) noexcept {
        Batch result{};
        if(!tracking.load(std::memory_order_relaxed))return result;
        update([&]{
            auto it=commands.find(cmd);
            if(it==commands.end())return;
            auto& c=it->second;
            auto heap=descriptors.find(c.heap);
            const auto pass=c.alternate.pass;
            auto samplerAt=[&](int slot){
                if(slot>=0 && heap!=descriptors.end()){
                    auto e=heap->second.find(unsigned(slot));
                    if(e!=heap->second.end())return e->second;
                }
                return VkSampler{};
            };
            if(const auto bit=postBit(pass)){
                auto& stats=postStats[unsigned(pass)-unsigned(ScreenPass::lut)];
                auto sampler=samplerAt(c.slot);
                const bool valid=bit==post::lutBit ? accepts(sampler,lutSampler) && sampler==samplerAt(c.pointSlot)
                                        : accepts(sampler,aoSampler);
                if(!strip || !c.original || !c.heap || !valid || !inputs.postSources(c.sources,bit)){
                    ++stats.fallback;
                    return;
                }
                result={c.original,c.alternate.replacement,Stream::other};
                ++stats.draws;
                return;
            }
            if(!strip){
                if(pass==ScreenPass::cascade){
                    ++shadowFallback;
                    ++cascadeMiss[unsigned(CascadeMiss::draw)];
                    if(fastMode())++cascadeFastFallback;
                }
                return;
            }
            if(pass==ScreenPass::cascade){
                auto tests=cascadeMode==CascadeMode::base?comparison:strictComparison;
                if(!c.original || !accepts(samplerAt(c.slot),tests)){
                    ++shadowFallback;
                    ++cascadeMiss[unsigned(CascadeMiss::test)];
                    if(fastMode())++cascadeFastFallback;
                    return;
                }
                ++shadowDraws;
                result={c.original,c.alternate.replacement,Stream::other};
                if(cascadeMode==CascadeMode::base){++cascadeBaseDraws;return;}
                if(fastMode()){
                    const auto reason=c.alternate.fast ?
                        cascade.check(cmd,c.sources,accepts(samplerAt(c.pointSlot),point)) : CascadeMiss::pipeline;
                    if(reason==CascadeMiss::none){
                        result.native=c.alternate.fast;
                        ++cascadeFastDraws;
                        return;
                    }
                    ++cascadeFastFallback;
                    ++cascadeMiss[unsigned(reason)];
                }
                ++cascadeSafe9Draws;
                return;
            }
            const bool volume=pass==ScreenPass::volume;
            const bool shadow=pass==ScreenPass::projectors;
            const bool fog=filterPass(pass);
            if(pass==ScreenPass::contour){
                if(!c.original || !c.matched || c.slot<0 || heap==descriptors.end() ||
                   (c.alternate.fast && !inputs.gradeSource(c.sources))) { ++contourFallback;return; }
                auto slot=heap->second.find(unsigned(c.slot));
                if(slot==heap->second.end() || !accepts(slot->second,linear)) { ++contourFallback;return; }
                result={c.original,c.alternate.replacement,Stream::other};
                if(c.alternate.fast){
                    auto s=samplerAt(c.s1);
                    const bool fused=accepts(s,lutSampler) && s==samplerAt(c.s3) &&
                                     inputs.postSources(c.sources,post::lutBit);
                    if(fused){
                        result.native=c.alternate.fast;
                        ++fusedDraws;
                    }else ++postStats[0].fallback;
                }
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
                auto accepted=shadow?comparison:nearest;
                if(entry==heap->second.end() || !accepts(entry->second,accepted)) { ++misses;return; }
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
                const bool reduce = pass == ScreenPass::volume || pass == ScreenPass::fogH;
                result={c.original,c.alternate.compact,Stream::other,reduce,fogGrid};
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
