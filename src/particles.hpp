#pragma once
#include "material.hpp"
#include "msaa.hpp"
#include "particle_work.hpp"
#if !defined(NVR_REPLAY) && !defined(NVR_SPRITE_BRIDGE)
#include "shaders.hpp"
#endif
#include <cstdlib>
#include <vector>
#include <cstring>
#include <vulkan/vulkan.h>

namespace nvr {
// The matched VS broadcasts one constant alpha per sprite. Its matched fragment
// shader discards the primitive when that multiplier is zero. Keep the entire
// original vertex interpolation on nonzero-alpha sprites. The mist material
// also draws triangle lists. Both of its measured pipelines use ordinary
// source-alpha blending, no depth test or stencil test, and no depth writes.
struct Particles {
    using U=uint32_t;
    static constexpr std::string_view vertex[]={
        "e4e16bbc82d099950c8919419e1d440efcf42c0298ee2a590dba69251fbd51db",
        "e48616102bdeea5dee46411b9200e714b316f840209ebb880b4740f7875fb183",
#ifdef NVR_REPLAY
        "5525802771422388d757466938e851e7b3164205dac650425420e68d4f8550ef",
#endif
    };
    static constexpr std::string_view fragment[]={
        "9c7050227b23256d4a852c2638d197f200378b8501be9a524efc2e3f35f22e82",
        "b3e58b6abe71b0ab082546f982a3301ad6dc45bf7009f637a4ae9359c7a46a70",
#ifdef NVR_REPLAY
        "6f3acc81be3a94fd0495d1a5414b319c494ecbd7c9ece553db6f2a6925144a9c",
#endif
    };
    static constexpr std::string_view mist="49588555fa7dcea8e2fa4353605dd49ca5757aecc5d2f77d99ef716cdc25f59e";
    template<size_t N> static bool known(std::string_view hash,const std::string_view (&ids)[N]) {
        for(auto id:ids) if(hash==id) return true;
        return false;
    }
    struct Effect {
        std::string_view vs,fs;
        VkPrimitiveTopology topology;
        U position,tint;
    };
    // These pairs all broadcast t27[cb1.x].color.w (stride 160, offset
    // 48) to location 1. The original FS multiplies its final finite alpha
    // by that lane before demoting at <= 1e-4. Keep that FS by default.
    static constexpr Effect effects[]={
        {vertex[1],particle_work::sprite,
         VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,25,27},
        {"bcb1963ad38b5327251d6092abc332a7cd58ab7790a48358b4dbb3a9681de083",
         "cbadcbe07e739cec27fcce2db705ccf206374a9c18d764a508e7aba04ca65832",
         VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,25,27},
        {"f5b77dbb1c13cbd56f6a98042b23b304eb12250e37a34d62912cbf1c385b7a1e",
         "ceb64564efe40edcca990646a9c55ccd4489a6e17e5e9ae190f30fdfeb32e26c",
         VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,21,23},
    };
    // Two exact post-link aliases from surface::simplify(words,0,true).
    // Only the bridge can establish t12 == t19. Never alias at this layer.
    static constexpr Effect extended[]={
        {effects[1].vs,"abd16ed83a5072879883d3c0ecc67833f567236202c5015f1a75c18b8de99ff7",
         VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,25,27},
        {effects[1].vs,particle_work::fog,
         VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,25,27},
        {effects[1].vs,"8edb58cd5892472b6a626f5e66b6ac13a1577a6b03277525ced24137435daa3d",
         VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,25,27},
    };
    static int extension() {
        auto opt=std::getenv("NIER_PARTICLES_EXT");
        return !opt || !std::strcmp(opt,"2") ? 2 : !std::strcmp(opt,"1") ? 1 : 0;
    }
    // The effects target keeps 8x raster coverage, with only 1x color.
    // Preserve the bridge's alpha coverage modulation.
    // Only vertices of sprites with exactly zero broadcast tint move.
    static bool effectsLayout(const VkPipelineRenderingCreateInfo& r,
                              const VkPipelineMultisampleStateCreateInfo& m) {
        const char* hdr=std::getenv("NIER_HDR");
        if(!hdr || std::strcmp(hdr,"effects") || m.rasterizationSamples!=VK_SAMPLE_COUNT_8_BIT ||
           !r.pNext || !m.pNext ||
           static_cast<const VkBaseInStructure*>(r.pNext)->sType!=VK_STRUCTURE_TYPE_ATTACHMENT_SAMPLE_COUNT_INFO_NV ||
           static_cast<const VkBaseInStructure*>(m.pNext)->sType!=VK_STRUCTURE_TYPE_PIPELINE_COVERAGE_MODULATION_STATE_CREATE_INFO_NV)
            return false;
        auto& samples=*static_cast<const VkAttachmentSampleCountInfoNV*>(r.pNext);
        auto& mod=*static_cast<const VkPipelineCoverageModulationStateCreateInfoNV*>(m.pNext);
        return !samples.pNext && samples.colorAttachmentCount==1 && samples.pColorAttachmentSamples &&
            *samples.pColorAttachmentSamples==VK_SAMPLE_COUNT_1_BIT &&
            samples.depthStencilAttachmentSamples==VK_SAMPLE_COUNT_8_BIT &&
            !mod.pNext && !mod.flags && mod.coverageModulationMode==VK_COVERAGE_MODULATION_MODE_ALPHA_NV &&
            !mod.coverageModulationTableEnable && !mod.coverageModulationTableCount;
    }
    static const Effect* match(std::string_view fs,const VkShaderModuleCreateInfo& vs,
                               const VkGraphicsPipelineCreateInfo& p,bool opt4){
        const int mode=extension();
        if(!mode)return nullptr;
        auto& b=*p.pColorBlendState->pAttachments;
        auto z=p.pDepthStencilState;
        auto m=p.pMultisampleState;
        auto r=static_cast<const VkPipelineRenderingCreateInfo*>(p.pNext);
        if(!z || z->depthWriteEnable || z->depthTestEnable || z->stencilTestEnable ||
           !m || m->alphaToCoverageEnable || m->alphaToOneEnable || m->sampleShadingEnable ||
           !nativeMsaa(m->rasterizationSamples,opt4) ||
           ((r->pNext || m->pNext) && !effectsLayout(*r,*m)) ||
           r->depthAttachmentFormat!=VK_FORMAT_D24_UNORM_S8_UINT ||
           r->stencilAttachmentFormat!=r->depthAttachmentFormat ||
           p.pColorBlendState->logicOpEnable || !b.blendEnable || b.colorBlendOp!=VK_BLEND_OP_ADD ||
           b.srcColorBlendFactor!=VK_BLEND_FACTOR_SRC_ALPHA ||
           b.dstColorBlendFactor!=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA)return nullptr;
        auto matches=[&](const Effect& e){
            return e.fs==fs && p.pInputAssemblyState->topology==e.topology &&
                   digest(vs.pCode,vs.codeSize).data()==e.vs;
        };
        for(auto& e:effects)if(matches(e))return &e;
        if(mode==2)for(auto& e:extended)if(matches(e))return &e;
        return nullptr;
    }
    static std::vector<U> clip(const std::vector<U>& words,const Effect* effect=nullptr) {
        if(words.size()<5)return {};
        auto hash=digest(words.data(),words.size()*sizeof(U));
        if(effect?effect->vs!=hash.data():!known(hash.data(),vertex))
            return {};
        // Both normal bridge layouts share these interface IDs. Position = 25,
        // color = 27. The postamble changes position only. The clip point
        // (2,0,0,1) lies beyond the right plane even with depth clamping.
        U end=0,declarations=0,boolean=0;
        for(U i=5;i<words.size();){
            U op=words[i]&0xffff, n=words[i]>>16;
            if(!n || i+n>words.size()) return {};
            if(op==54 && !declarations) declarations=i;
            if(op==20 && n==2) boolean=words[i+1];
            if(op==253) { if(end) return {}; end=i; }
            i+=n;
        }
        if(!end || !declarations || (!boolean && !effect) || end<=declarations) return {};
        U id=words[3],off=id++,col=id++,alpha=id++,zero=id++,pos=id++,picked=id++;
        std::vector<U> out(words.begin(),words.begin()+declarations);
        U two=44,origin=39,one=41,position=25,tint=27;
        if(effect){
            position=effect->position;tint=effect->tint;
            // These shaders use vec4 %6 and float %7. Factory lacks both
            // OpTypeBool and an FP32 zero. Allocate missing declarations.
            if(!boolean){boolean=id++;out.insert(out.end(),{(2u<<16)|20u,boolean});}
            origin=id++;one=id++;two=id++;
            out.insert(out.end(),{(4u<<16)|43u,7,origin,0,(4u<<16)|43u,7,one,0x3f800000,
                                  (4u<<16)|43u,7,two,0x40000000});
            out[1]=0x10500;
        }
        out[3]=id;
        out.insert(out.end(),{(7u<<16)|44u,6,off,two,origin,origin,one}); // OpConstantComposite
        out.insert(out.end(),words.begin()+declarations,words.begin()+end);
        out.insert(out.end(),{
            (4u<<16)|61u,6,col,tint,                    // OpLoad
            (5u<<16)|81u,7,alpha,col,3,              // OpCompositeExtract
            (5u<<16)|180u,boolean,zero,alpha,origin,     // OpFOrdEqual, +0 and -0
            (4u<<16)|61u,6,pos,position,
            (6u<<16)|169u,6,picked,zero,off,pos,     // OpSelect
            (3u<<16)|62u,position,picked                   // OpStore
        });
        out.insert(out.end(),words.begin()+end,words.end());
        return out;
    }

    VkGraphicsPipelineCreateInfo model{};
    VkPipelineShaderStageCreateInfo stages[2]{};
    VkShaderModuleCreateInfo module{}, pixel{};
    std::vector<U> code,fragmentCode;
    bool prepare(const VkGraphicsPipelineCreateInfo& p,bool opt4=requested4x()) {
        if(p.flags || p.renderPass || p.subpass || !p.layout || !p.pStages ||
           p.stageCount!=2 || !p.pInputAssemblyState ||
           !p.pColorBlendState || p.pColorBlendState->attachmentCount!=1 ||
           !p.pColorBlendState->pAttachments ||
           !p.pRasterizationState || p.pRasterizationState->rasterizerDiscardEnable ||
           p.pRasterizationState->polygonMode!=VK_POLYGON_MODE_FILL) return false;
        auto r=static_cast<const VkPipelineRenderingCreateInfo*>(p.pNext);
        if(!r || r->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO ||
           (r->pNext && static_cast<const VkBaseInStructure*>(r->pNext)->sType!=VK_STRUCTURE_TYPE_ATTACHMENT_SAMPLE_COUNT_INFO_NV) || r->viewMask || r->colorAttachmentCount!=1 || !r->pColorAttachmentFormats ||
           *r->pColorAttachmentFormats!=VK_FORMAT_B10G11R11_UFLOAT_PACK32) return false;
        const Effect* effect=nullptr;
        for(unsigned i=0;i<2;++i) {
            const auto& s=p.pStages[i];
            if(s.stage!=(i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT) ||
               s.flags || s.module || !s.pName || strcmp(s.pName,"main") ||
               (s.pSpecializationInfo && s.pSpecializationInfo->mapEntryCount)) return false;
            auto m=static_cast<const VkShaderModuleCreateInfo*>(s.pNext);
            if(!m || m->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO || m->flags ||
               m->pNext || !m->pCode || !m->codeSize || m->codeSize%4) return false;
            stages[i]=s;
            if(i==0) module=*m;
            else {
                auto hash=digest(m->pCode,m->codeSize);
                bool veil=mist==hash.data();
                auto topology=p.pInputAssemblyState->topology;
                if(veil) {
                    const auto* z=p.pDepthStencilState;
                    const auto& blend=p.pColorBlendState->pAttachments[0];
                    if((topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST &&
                        topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP) ||
                       !z || z->depthTestEnable || z->depthWriteEnable || z->stencilTestEnable ||
                       !blend.blendEnable || blend.srcColorBlendFactor!=VK_BLEND_FACTOR_SRC_ALPHA ||
                       blend.dstColorBlendFactor!=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA ||
                       blend.colorBlendOp!=VK_BLEND_OP_ADD ||
                       digest(module.pCode,module.codeSize).data()!=vertex[1]) return false;
                } else if(topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP || !known(hash.data(),fragment)) {
                    effect=match(hash.data(),module,p,opt4);
                    if(!effect)return false;
                }
                if(effect) {
                    if(particle_work::rewrite({m->pCode,m->codeSize/4},particle_work::mode(),fragmentCode)) {
                        pixel=*m;
                        pixel.pCode=fragmentCode.data();
                        pixel.codeSize=fragmentCode.size()*4;
                        stages[i].pNext=&pixel;
                    }
                    continue;
                }
#if !defined(NVR_REPLAY) && !defined(NVR_SPRITE_BRIDGE)
                pixel=*m;
                if(veil) {
                    pixel.pCode=shaders::mist;
                    pixel.codeSize=sizeof(shaders::mist);
                } else {
                    bool library=hash.data()==fragment[0];
                    pixel.pCode=library?shaders::dust_library:shaders::dust;
                    pixel.codeSize=library?sizeof(shaders::dust_library):sizeof(shaders::dust);
                }
                stages[i].pNext=&pixel;
#endif
            }
        }
        code=clip({module.pCode,module.pCode+module.codeSize/4},effect);
        if(code.empty()) return false;
        module.codeSize=code.size()*4;
        module.pCode=code.data();
        stages[0].pNext=&module;
        model=p;
        model.pStages=stages;
        return true;
    }
};
}
