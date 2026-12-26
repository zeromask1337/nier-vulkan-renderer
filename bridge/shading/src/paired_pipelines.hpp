// Included by layer.cpp after its dispatch table and tiles.hpp.
probes::Pairing paired;
std::atomic<unsigned> packedPrograms{}, attenuations{}, pairedFallbacks{};
constexpr auto graphics=VK_PIPELINE_BIND_POINT_GRAPHICS;
constexpr auto compute=VK_PIPELINE_BIND_POINT_COMPUTE;

void VKAPI_CALL CmdBindPipeline(VkCommandBuffer cmd,VkPipelineBindPoint point,VkPipeline pipeline) {
    if (tiles && (point==graphics || point==compute)) {
        const auto candidate=paired.select(pipeline,point);
        if(point==compute && trimDispatch)bindCoarse(cmd,candidate!=pipeline);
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
    if(coarseMode && !coarseFallbacks.fetch_add(1))
        std::fprintf(stderr,"NVR C2 coarse pairing failed, %s.\n",ok?"using standard layout":"rejecting incompatible pipeline");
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
        if(coarseMode && point==graphics)++coarseReaders;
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

// Direct HDR has already lowered the fragment inputs to centroid. Its
// 1x color / 8x depth pipeline never enters Variant::prepare's conversion.
// Require the bridge's exact mixed-sample contract and a known reader.
bool directReader(const VkGraphicsPipelineCreateInfo& p){
    auto r=static_cast<const VkPipelineRenderingCreateInfo*>(p.pNext);
    if(!r || r->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO || r->colorAttachmentCount!=1 ||
       !r->pColorAttachmentFormats || *r->pColorAttachmentFormats!=VK_FORMAT_B10G11R11_UFLOAT_PACK32 ||
       p.stageCount!=2 || !p.pColorBlendState || p.pColorBlendState->attachmentCount!=1 ||
       p.pMultisampleState->sampleShadingEnable)return false;
    auto c=static_cast<const VkAttachmentSampleCountInfoNV*>(r->pNext);
    return c && c->sType==VK_STRUCTURE_TYPE_ATTACHMENT_SAMPLE_COUNT_INFO_NV && !c->pNext &&
        c->colorAttachmentCount==1 && c->pColorAttachmentSamples && *c->pColorAttachmentSamples==VK_SAMPLE_COUNT_1_BIT &&
        c->depthStencilAttachmentSamples==VK_SAMPLE_COUNT_8_BIT;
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
                auto match=probes::readers(m->pCode,m->codeSize/4,v,coarseMode!=0);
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
                static const bool nativeAA=[]{
                    auto fsr=std::getenv("NIER_FSR");
                    return dxvk::nvr_fsr::authorized() && fsr && !std::strcmp(fsr,"native-aa") &&
                        dxvk::nvr_fsr::enabled("NIER_FSR_ATTENUATION");
                }();
                bool single=(reachOne || (r26Ext==2 && nativeAA)) && ms && p->stageCount==2 &&
                    ms->rasterizationSamples==VK_SAMPLE_COUNT_1_BIT &&
                    !ms->alphaToCoverageEnable && !ms->alphaToOneEnable;
                if ((allowed || (single && reachOne)) && nier::reach::filter(v,2)) {
                    if(!attenuations.fetch_add(1) && single)
                        std::fprintf(stderr,"NVR single-sample light attenuation active.\n");
                }
                const unsigned mask=r26Mask;
                std::vector<uint32_t> edited;
                using Ext=nier::r26::Extension;
                bool added=false;
                const bool one=r26Ext==2 && single && nier::fixedSamples(*p) &&
                    *static_cast<const VkPipelineRenderingCreateInfo*>(p->pNext)->pColorAttachmentFormats==
                        VK_FORMAT_B10G11R11_UFLOAT_PACK32;
                static const bool opt4=nier::option("NIER_MSAA",4)==4;
                const bool multi=ms && !ms->alphaToCoverageEnable && !ms->alphaToOneEnable &&
                    ((ms->rasterizationSamples==VK_SAMPLE_COUNT_8_BIT && (allowed || directReader(*p))) ||
                     (opt4 && ms->rasterizationSamples==VK_SAMPLE_COUNT_4_BIT && allowed));
                const auto ext=one?Ext::single:r26Ext && allowed?Ext::msaa:Ext::off;
                const auto tier=[&]{
                    if(!mask || !(multi || one))return false;
                    if(one && !reachOne){
                        auto candidate=v;
                        nier::reach::filter(candidate,2);
                        return nier::r26::rewrite(candidate,mask,edited,ext,&added);
                    }
                    return nier::r26::rewrite(v,mask,edited,ext,&added);
                }();
                // Hash the original compact ABI first. Both compilation
                // attempts must consume the same record layout.
                if(coarseMode && (!probes::coarsen(v,coarseMode) ||
                   (tier && !probes::coarsen(edited,coarseMode))))return unsupported();
                auto mod=*m;
                mod.codeSize=v.size()*sizeof(uint32_t);
                mod.pCode=v.data();
                std::vector<VkPipelineShaderStageCreateInfo> stages(p->pStages,p->pStages+p->stageCount);
                stages[i].pNext=&mod;
                auto alt=*p;
                alt.pStages=stages.data();
                bool compiled=false;
                auto result=makePair(d,graphics,out,a,original,[&](VkPipeline* fast){
                    if(tier){
                        mod.pCode=edited.data();
                        mod.codeSize=edited.size()*sizeof(uint32_t);
                        auto result=realCreateGraphicsPipelines(d,c,1,&alt,nullptr,fast);
                        if(result==VK_SUCCESS){
                            compiled=added && *fast;
                            static std::atomic<unsigned> hits{};
                            if(!hits.fetch_add(1))std::fprintf(stderr,"NVR R26 mask %u active.\n",mask);
                            return result;
                        }
                        if(result==VK_ERROR_DEVICE_LOST || result==VK_ERROR_OUT_OF_HOST_MEMORY ||
                           result==VK_ERROR_OUT_OF_DEVICE_MEMORY)return result;
                        if(*fast)realDestroyPipeline(d,*fast,nullptr);
                        *fast={};
                        mod.pCode=v.data();mod.codeSize=v.size()*sizeof(uint32_t);
                        std::fprintf(stderr,"NVR R26 mask %u rejected, retrying compact reader.\n",mask);
                    }
                    return realCreateGraphicsPipelines(d,c,1,&alt,nullptr,fast);
                });
                if(compiled && result==VK_SUCCESS && paired.stats().state!=probes::Pairing::State::standard)
                    ++r26ExtHits;
                return result;
            }
        }
        return original();
    } catch (const std::bad_alloc&) {
        return unsupported();
    } catch (const std::out_of_range&) {
        return unsupported();
    }
}
