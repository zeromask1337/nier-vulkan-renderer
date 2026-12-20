// Included by layer.cpp after its dispatch table and tiles.hpp.
probes::Pairing paired;
std::atomic<unsigned> packedPrograms{}, attenuations{}, pairedFallbacks{};
constexpr auto graphics=VK_PIPELINE_BIND_POINT_GRAPHICS;
constexpr auto compute=VK_PIPELINE_BIND_POINT_COMPUTE;

void VKAPI_CALL CmdBindPipeline(VkCommandBuffer cmd,VkPipelineBindPoint point,VkPipeline pipeline) {
    if (tiles && (point==graphics || point==compute)) {
        const auto candidate=paired.select(pipeline,point);
        if (candidate!=pipeline) {
            static std::atomic<bool> usedReader{false}, usedWriter{false};
            auto& flag=point==compute?usedWriter:usedReader;
            if (!flag.load(std::memory_order_relaxed) && !flag.exchange(true))
                std::fprintf(stderr,"NVR probe %s active.\n", point==compute?"writer":"reader");
            pipeline=candidate;
        }
    }
    realCmdBindPipeline(cmd,point,pipeline);
}

void VKAPI_CALL DestroyPipeline(VkDevice d,VkPipeline pipeline,const VkAllocationCallbacks* a) {
    if (tiles && d==device)
        if (auto fast=paired.remove(pipeline))
            realDestroyPipeline(d,fast,nullptr);
    realDestroyPipeline(d,pipeline,a);
}

bool ordinaryLayout() {
    const bool ok=paired.keepStandard();
    if (!pairedFallbacks.fetch_add(1) || !ok)
        std::fprintf(stderr,"NVR probe layout %s. Set NIER_TILES=0 to force the original layout.\n",
            ok?"kept standard before first use":"rejected an incompatible pipeline after activation");
    return ok;
}

// Compile the bridge pipeline as well as the optional private variant. Only
// the former belongs to the caller or uses the caller's allocator. Never mix
// layouts, even if a driver fails to compile a variant late in a session.
template<class Original,class Optimized>
VkResult makePair(VkDevice d,VkPipelineBindPoint point,VkPipeline* out,
                  const VkAllocationCallbacks* a,Original original,Optimized optimized) {
    auto result=original();
    if (result!=VK_SUCCESS || !*out) return result;
    if (paired.stats().state==probes::Pairing::State::standard) return result;
    VkPipeline fast=VK_NULL_HANDLE;
    auto alt=optimized(&fast);
    if (alt==VK_SUCCESS && fast && paired.remember(*out,fast,point)) {
        auto n=packedPrograms.fetch_add(1);
        if (!n || point==compute)
            std::fprintf(stderr,"NVR probe %s prepared, %u paired pipelines.\n",
                         point==compute?"writer":"reader",n+1);
        return result;
    }
    if (fast) realDestroyPipeline(d,fast,nullptr);
    const bool base=ordinaryLayout();
    if (base && alt!=VK_ERROR_DEVICE_LOST) return result;
    realDestroyPipeline(d,*out,a);
    *out=VK_NULL_HANDLE;
    return alt<0?alt:VK_ERROR_INITIALIZATION_FAILED;
}

// Recognise raw and structured accesses, including shader layouts emitted
// with NV_raw_access_chains disabled. Validate both loads before changing one.
VkResult buildGraphics(VkDevice d,VkPipelineCache c,uint32_t n,
                     const VkGraphicsPipelineCreateInfo* p,const VkAllocationCallbacks* a,VkPipeline* out,
                     bool allowed) {
    auto original=[&]{return realCreateGraphicsPipelines(d,c,n,p,a,out);};
    if (!tiles || d!=device) return original();
    auto unsupported=[&]{
        if (ordinaryLayout()) return original();
        for(uint32_t i=0;i<n;++i) out[i]=VK_NULL_HANDLE;
        return VK_ERROR_INITIALIZATION_FAILED;
    };
    try {
        for (uint32_t j=0;j<n;++j) {
            if (!p[j].pStages) continue;
            for (uint32_t i=0;i<p[j].stageCount;++i) {
                const auto& s=p[j].pStages[i];
                if (s.stage!=VK_SHADER_STAGE_FRAGMENT_BIT || s.module) continue;
                auto node=static_cast<const VkBaseInStructure*>(s.pNext);
                while (node && node->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO) node=node->pNext;
                if (!node) continue;
                auto m=reinterpret_cast<const VkShaderModuleCreateInfo*>(node);
                std::vector<uint32_t> v;
                auto match=probes::readers(m->pCode,m->codeSize/4,v);
                if (match==probes::Match::none) continue;
                if (match!=probes::Match::compact || n!=1 || m->pNext || node!=s.pNext || m->flags ||
                    m->codeSize%4 || !s.pName || std::strcmp(s.pName,"main") ||
                    (p->flags & (VK_PIPELINE_CREATE_LIBRARY_BIT_KHR | VK_PIPELINE_CREATE_DERIVATIVE_BIT)))
                    return unsupported();
                // DXVK also sets sampleShadingEnable on ordinary 1x pipelines.
                // Exclude incomplete pipeline libraries and any alpha coverage.
                // This gate is independent of the MSAA shading rewrite above.
                auto ms=p->pMultisampleState;
                static const bool reachOne=dxvk::nvr_fsr::available &&
                    dxvk::nvr_fsr::enabled("NIER_FSR_ATTENUATION");
                bool single=reachOne && ms && p->stageCount==2 &&
                    ms->rasterizationSamples==VK_SAMPLE_COUNT_1_BIT &&
                    !ms->alphaToCoverageEnable && !ms->alphaToOneEnable;
                if ((allowed || single) && nier::reach::filter(v,2)) {
                    if(!attenuations.fetch_add(1) && single)
                        std::fprintf(stderr,"NVR single-sample light attenuation active.\n");
                }
                auto mod=*m;
                mod.codeSize=v.size()*sizeof(uint32_t);
                mod.pCode=v.data();
                std::vector<VkPipelineShaderStageCreateInfo> stages(p->pStages,p->pStages+p->stageCount);
                stages[i].pNext=&mod;
                auto alt=*p;
                alt.pStages=stages.data();
                return makePair(d,graphics,out,a,original,[&](VkPipeline* fast){
                    return realCreateGraphicsPipelines(d,c,1,&alt,nullptr,fast);
                });
            }
        }
        return original();
    } catch (const std::bad_alloc&) {
        return unsupported();
    } catch (const std::out_of_range&) {
        return unsupported();
    }
}
