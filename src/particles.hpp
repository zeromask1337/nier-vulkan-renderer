#pragma once
#include "material.hpp"
#ifndef NVR_REPLAY
#include "shaders.hpp"
#endif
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
    static std::vector<U> clip(const std::vector<U>& words) {
        if(words.size()<5 || !known(digest(words.data(),words.size()*sizeof(U)).data(),vertex))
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
        if(!end || !declarations || !boolean || end<=declarations) return {};
        U id=words[3],off=id++,col=id++,alpha=id++,zero=id++,pos=id++,picked=id++;
        std::vector<U> out(words.begin(),words.begin()+declarations);
        out[3]=id;
        out.insert(out.end(),{(7u<<16)|44u,6,off,44,39,39,41}); // OpConstantComposite
        out.insert(out.end(),words.begin()+declarations,words.begin()+end);
        out.insert(out.end(),{
            (4u<<16)|61u,6,col,27,                    // OpLoad
            (5u<<16)|81u,7,alpha,col,3,              // OpCompositeExtract
            (5u<<16)|180u,boolean,zero,alpha,39,     // OpFOrdEqual, +0 and -0
            (4u<<16)|61u,6,pos,25,
            (6u<<16)|169u,6,picked,zero,off,pos,     // OpSelect
            (3u<<16)|62u,25,picked                   // OpStore
        });
        out.insert(out.end(),words.begin()+end,words.end());
        return out;
    }

    VkGraphicsPipelineCreateInfo model{};
    VkPipelineShaderStageCreateInfo stages[2]{};
    VkShaderModuleCreateInfo module{}, pixel{};
    std::vector<U> code;
    bool prepare(const VkGraphicsPipelineCreateInfo& p) {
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
                    return false;
                }
#ifndef NVR_REPLAY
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
        code=clip({module.pCode,module.pCode+module.codeSize/4});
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
