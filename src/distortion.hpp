#pragma once
#include "material.hpp"
#include <spirv/unified1/spirv.hpp>
#include <vulkan/vulkan.h>
#include <cstring>
#include <span>
#include <vector>

namespace nvr::distortion {
using Code=std::span<const uint32_t>;

// Fingerprint the instruction stream after --strip-debug --compact-ids,
// excluding the five header words. This pins the complete DXVK shader pair,
// including types, decorations, constants and every def-use edge. A missing
// OpString can shift all subsequent IDs even in an otherwise identical build.
inline constexpr std::string_view vertex="0daaf8c8db7f4e1611e8b3cc2c98ac848f9431ce0754407f1633f23f9e461461";
inline constexpr std::string_view fragment="a94af49de733c28539cca97fca057a46d250d8f54ffca03de5b2ea703c61bf35";

// Operand positions for the two pinned modules only. Keep literals (including
// locations, components and GLSL.std.450 operations) verbatim. Any different
// opcode or word count also changes the signature.
inline bool idOperand(spv::Op op,unsigned i) {
    switch(op) {
        case spv::OpCapability: case spv::OpMemoryModel: return false;
        case spv::OpEntryPoint: return i==2 || i>=5; // "main"
        case spv::OpExtInstImport: case spv::OpExecutionMode:
        case spv::OpDecorate: case spv::OpMemberDecorate:
        case spv::OpTypeInt: case spv::OpTypeFloat: return i==1;
        case spv::OpTypeImage: case spv::OpTypeVector: case spv::OpConstant: return i<=2;
        case spv::OpTypePointer: return i!=2;
        case spv::OpVariable: case spv::OpFunction: return i!=3;
        case spv::OpCompositeExtract: return i<=3;
        case spv::OpExtInst: return i!=4;
        default: return true;
    }
}

inline bool matches(Code src,spv::ExecutionModel stage) {
    if(src.size()<6 || src.size()>4096 || src[0]!=spv::MagicNumber ||
       src[1]!=spv::Version || !src[3] || src[3]>4096 || src[4])return false;
    std::vector<uint32_t> ids(src[3]),signature;
    signature.reserve(src.size());
    uint32_t next=1;
    for(size_t p=5;p<src.size();) {
        auto* a=src.data()+p;
        const auto n=a[0]>>16;
        if(!n || n>src.size()-p)return false;
        p+=n;
        const auto op=spv::Op(a[0]&spv::OpCodeMask);
        switch(op) {
            case spv::OpSource: case spv::OpSourceContinued: case spv::OpSourceExtension:
            case spv::OpName: case spv::OpMemberName: case spv::OpString:
            case spv::OpLine: case spv::OpNoLine: case spv::OpModuleProcessed: continue;
            case spv::OpEntryPoint:
                if(n<5 || a[1]!=stage || std::memcmp(a+3,"main",5))return false;
                break;
            default: break;
        }
        signature.push_back(a[0]);
        for(unsigned i=1;i<n;++i) {
            auto word=a[i];
            if(idOperand(op,i)) {
                if(!word || word>=ids.size())return false;
                if(!ids[word])ids[word]=next++;
                word=ids[word];
            }
            signature.push_back(word);
        }
    }
    const auto expected=stage==spv::ExecutionModelFragment ? fragment : vertex;
    return expected==digest(signature.data(),signature.size()*sizeof(uint32_t)).data();
}

// Resolve the actual IDs from the typed inputs. Neither the debug names nor
// the numeric IDs from a particular capture are part of the rewrite.
struct Inputs {
    uint32_t coord=0,uv=0,size=0,scalar=0,pointer=0,index[2]{};
    bool read(Code src) {
        if(!matches(src,spv::ExecutionModelFragment))return false;
        struct Field { uint32_t location=UINT32_MAX,component=UINT32_MAX; };
        std::vector<Field> fields(src[3]);
        uint32_t vec2=0,vec4=0,input2=0,input4=0,uintType=0;
        constexpr unsigned locations[]={2,3,5,6};
        unsigned extra=0;
        for(size_t p=5;p<src.size();p+=src[p]>>16) {
            auto* a=src.data()+p;
            const auto n=a[0]>>16;
            const auto op=spv::Op(a[0]&spv::OpCodeMask);
            if(op==spv::OpFunction)break;
            if(op==spv::OpDecorate && n==4) {
                if(a[2]==spv::DecorationBuiltIn && a[3]==spv::BuiltInFragCoord)coord=a[1];
                if(a[2]==spv::DecorationLocation)fields[a[1]].location=a[3];
                if(a[2]==spv::DecorationComponent)fields[a[1]].component=a[3];
            }
            if(op==spv::OpTypeFloat && n==3 && a[2]==32)scalar=a[1];
            if(op==spv::OpTypeInt && n==4 && a[2]==32 && !a[3])uintType=a[1];
            if(op==spv::OpConstant && n==4 && a[1]==uintType && a[3]<2)index[a[3]]=a[2];
            if(op==spv::OpTypeVector && n==4 && a[2]==scalar) {
                if(a[3]==2)vec2=a[1];
                if(a[3]==4)vec4=a[1];
            }
            if(op==spv::OpTypePointer && n==4 && a[2]==spv::StorageClassInput) {
                if(a[3]==scalar)pointer=a[1];
                if(a[3]==vec2)input2=a[1];
                if(a[3]==vec4)input4=a[1];
            }
            if(op!=spv::OpVariable || n!=4 || a[3]!=spv::StorageClassInput)continue;
            const auto& f=fields[a[2]];
            if(a[2]==coord && a[1]==input4)continue;
            if(a[1]==input2 && f.location==1 && f.component==0)uv=a[2];
            else if(a[1]==input2 && f.location==1 && f.component==2)size=a[2];
            else if(a[1]==input4 && f.component==0 && extra<std::size(locations) &&
                    f.location==locations[extra])++extra;
            else return false;
        }
        return coord && uv && size && scalar && pointer && index[0] && index[1] &&
               extra==std::size(locations);
    }
};

// Keep the original result IDs consumed by the two center FMAs. Only the
// FragCoord access chains and loads change. UV * S is in the same internal
// pixel space as S/2 even when the UI is promoted to a larger viewport.
inline bool apply(Code src,std::vector<uint32_t>& out) noexcept try {
    Inputs in;
    if(!in.read(src))return false;
    uint32_t extent[2]{};
    unsigned edits=0;
    std::vector<uint32_t> words;
    words.reserve(src.size()+10);
    size_t start=0;
    for(size_t p=5;p<src.size();p+=src[p]>>16) {
        auto* a=src.data()+p;
        if(a[0]!=((5u<<16)|spv::OpAccessChain) || (a[3]!=in.coord && a[3]!=in.size))continue;
        if(a[1]!=in.pointer || src.size()-p<9 ||
           a[5]!=((4u<<16)|spv::OpLoad) || a[6]!=in.scalar || a[8]!=a[2])return false;
        const unsigned axis=a[4]==in.index[0]?0:1;
        if(a[4]!=in.index[axis])return false;
        if(a[3]==in.size) {
            if(extent[axis])return false;
            extent[axis]=a[7];
            continue;
        }
        if(!extent[axis] || axis!=edits)return false;
        const uint32_t temp=src[3]+edits++;
        words.insert(words.end(),src.begin()+start,src.begin()+p+3);
        words.insert(words.end(),{in.uv,a[4],a[5],in.scalar,temp,a[2],
            (5u<<16)|spv::OpFMul,in.scalar,a[7],temp,extent[axis]});
        start=p+9;
    }
    if(edits!=2)return false;
    words.insert(words.end(),src.begin()+start,src.end());
    words[3]+=edits;
    out.swap(words);
    return true;
} catch(...) {
    return false;
}

inline bool prepare(const VkGraphicsPipelineCreateInfo& p,std::vector<uint32_t>& out) noexcept try {
    const auto* ms=p.pMultisampleState;
    if(p.flags || p.renderPass || p.subpass || !p.layout || !p.pStages || p.stageCount!=2 ||
       !p.pInputAssemblyState || p.pInputAssemblyState->topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST ||
       !p.pRasterizationState || p.pRasterizationState->rasterizerDiscardEnable ||
       p.pRasterizationState->polygonMode!=VK_POLYGON_MODE_FILL ||
       !ms || ms->rasterizationSamples!=VK_SAMPLE_COUNT_1_BIT || ms->sampleShadingEnable ||
       ms->alphaToCoverageEnable || ms->alphaToOneEnable || !p.pColorBlendState ||
       p.pColorBlendState->attachmentCount!=1 || !p.pColorBlendState->pAttachments)return false;
    auto* r=static_cast<const VkPipelineRenderingCreateInfo*>(p.pNext);
    if(!r || r->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO || r->pNext || r->viewMask ||
       r->colorAttachmentCount!=1 || !r->pColorAttachmentFormats ||
       *r->pColorAttachmentFormats!=VK_FORMAT_B10G11R11_UFLOAT_PACK32)return false;
    if(auto* d=p.pDynamicState) {
        if(d->dynamicStateCount && !d->pDynamicStates)return false;
        for(unsigned i=0;i<d->dynamicStateCount;++i)
            if(d->pDynamicStates[i]==VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY ||
               d->pDynamicStates[i]==VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT)return false;
    }
    Code modules[2];
    for(unsigned i=0;i<2;++i) {
        const auto& s=p.pStages[i];
        if(s.stage!=(i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT) ||
           s.flags || s.module || !s.pName || std::strcmp(s.pName,"main") ||
           (s.pSpecializationInfo && s.pSpecializationInfo->mapEntryCount))return false;
        auto* m=static_cast<const VkShaderModuleCreateInfo*>(s.pNext);
        if(!m || m->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO || m->pNext ||
           m->flags || !m->pCode || !m->codeSize || m->codeSize%4)return false;
        modules[i]={m->pCode,m->codeSize/4};
    }
    return matches(modules[0],spv::ExecutionModelVertex) && distortion::apply(modules[1],out);
} catch(...) {
    return false;
}
}
