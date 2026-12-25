#pragma once
#include "rewrite.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include <cstdlib>
#include <cstring>
#include <unordered_set>
#include <vulkan/vulkan.h>

namespace nier {
inline unsigned option(const char* key,unsigned limit){
    const char* s=std::getenv(key);
    if(!s)return 2;
    return s[0]>='1' && unsigned(s[0]-'0')<=limit && !s[1]?unsigned(s[0]-'0'):0;
}
inline bool known(uint64_t hash,unsigned ext){
    if(known(hash))return true;
    if(!ext)return false;
    switch(hash){
        case 0xd4dedde3f2728dc4ull:
        case 0x279674ee51f9722aull:
        case 0x9e99d4b6dc732590ull:return true;
        case 0x0f9f463d4a60d756ull:return ext>=2;
        default:return false;
    }
}
// The extensions only infer rasterization state from complete pipelines.
inline bool fixedSamples(const VkGraphicsPipelineCreateInfo& p){
    auto r=static_cast<const VkPipelineRenderingCreateInfo*>(p.pNext);
    auto m=p.pMultisampleState;
    if(p.renderPass || !r || r->sType!=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO ||
       r->viewMask || r->pNext || r->colorAttachmentCount!=1 || !r->pColorAttachmentFormats ||
       !*r->pColorAttachmentFormats || !m || m->pNext || m->alphaToCoverageEnable ||
       m->alphaToOneEnable || !p.pColorBlendState || p.pColorBlendState->attachmentCount!=1 ||
       p.stageCount!=2 || !p.pStages || p.pStages[0].stage!=VK_SHADER_STAGE_VERTEX_BIT ||
       p.pStages[1].stage!=VK_SHADER_STAGE_FRAGMENT_BIT)return false;
    if(auto d=p.pDynamicState){
        if(d->pNext || (d->dynamicStateCount && !d->pDynamicStates))return false;
        for(unsigned j=0;j<d->dynamicStateCount;++j)switch(d->pDynamicStates[j]){
            case VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT:
            case VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT:
            case VK_DYNAMIC_STATE_ALPHA_TO_ONE_ENABLE_EXT:return false;
            default:break;
        }
    }
    return true;
}

// Additional constraints for unknown modules, on top of convert(). Accept
// only ordinary float varyings, one location-zero float color and stores
// rooted at that output. Unknown instructions (including extension atomics,
// barriers, interlocks and termination) stay on the original path.
inline bool ordinary(const Word* p,size_t count){
    using namespace spv;
    if(!p || count<6 || p[0]!=MagicNumber)return false;
    std::unordered_set<Word> locations,sampled,colors,floats,pointers,destinations;
    Word coord=0,glsl=0,output=0;
    unsigned inputs=0,stores=0;
    for(size_t i=5;i<count;){
        auto a=p+i;
        Word n=a[0]>>16,op=a[0]&65535;
        if(!n || n>count-i)return false;
        i+=n;
        switch(op){
        case OpExecutionMode:
            if(n<3 || (a[2]!=ExecutionModeOriginUpperLeft &&
                       a[2]!=ExecutionModeSignedZeroInfNanPreserve))return false;
            break;
        case OpExtInstImport:
            if(n!=6 || std::memcmp(a+2,"GLSL.std.450",13) || glsl)return false;
            glsl=a[1];break;
        case OpExtInst:
            if(n<5 || !glsl || a[3]!=glsl || a[4]==GLSLstd450Modf || a[4]==GLSLstd450Frexp ||
               (a[4]>=GLSLstd450InterpolateAtCentroid && a[4]<=GLSLstd450InterpolateAtOffset) ||
               a[4]>GLSLstd450NClamp)return false;
            break;
        case OpTypeFloat:
            if(n==3 && a[2]==32)floats.insert(a[1]);
            break;
        case OpTypeVector:
            if(n==4 && floats.count(a[2]))floats.insert(a[1]);
            break;
        case OpTypePointer:
            if(n==4 && floats.count(a[3]))pointers.insert(a[1]);
            break;
        case OpTypeImage:
            if(n<9 || a[6] || a[7]!=1)return false;
            break;
        case OpDecorate:
            if(n<3)return false;
            switch(a[2]){
                case DecorationLocation:
                    if(n!=4)return false;
                    locations.insert(a[1]);if(!a[3])colors.insert(a[1]);break;
                case DecorationBuiltIn:
                    if(n!=4 || a[3]!=BuiltInFragCoord || coord)return false;
                    coord=a[1];break;
                case DecorationSample:sampled.insert(a[1]);break;
                case DecorationNoPerspective:if(!coord || a[1]!=coord)return false;break;
                case DecorationComponent:if(n!=4 || a[3])return false;break;
                case DecorationFlat:case DecorationCentroid:
                case DecorationIndex:case DecorationPatch:return false;
                default:break;
            }
            break;
        case OpVariable:
            if(n<4)return false;
            if(a[3]==StorageClassInput){
                if(!pointers.count(a[1]) || !sampled.count(a[2]) ||
                   (a[2]!=coord && !locations.count(a[2])))return false;
                if(a[2]!=coord)++inputs;
            }else if(a[3]==StorageClassOutput){
                if(output || !colors.count(a[2]) || !pointers.count(a[1]))return false;
                destinations.insert(output=a[2]);
            }
            break;
        case OpAccessChain:case OpInBoundsAccessChain:
            if(n<4)return false;
            if(destinations.count(a[3]))destinations.insert(a[2]);
            break;
        case OpLoad:
            if(n<4 || (n>4 && (a[4]&MemoryAccessVolatileMask)))return false;
            break;
        case OpStore:
            if(n!=3 || !destinations.count(a[1]))return false;
            ++stores;break;
        case OpString:case OpNop:case OpUndef:case OpName:case OpMemberName:case OpSource:case OpSourceExtension:
        case OpExtension:case OpMemoryModel:case OpEntryPoint:case OpCapability:case OpMemberDecorate:
        case OpFunction:case OpFunctionParameter:case OpFunctionEnd:case OpFunctionCall:
        case OpArrayLength:case OpRawAccessChainNV:case OpReturn:case OpReturnValue:
            break;
        default:
            if((op>=OpTypeVoid && op<=OpTypeFunction) || (op>=OpConstantTrue && op<=OpSpecConstantOp) ||
               (op>=OpVectorExtractDynamic && op<=OpTranspose) ||
               (op>=OpSampledImage && op<=OpImageDrefGather) ||
               (op>=OpImage && op<=OpImageQueryLevels) ||
               (op>=OpConvertFToU && op<=OpBitCount) || (op>=OpPhi && op<=OpSwitch))break;
            return false;
        }
    }
    return inputs && output && stores;
}
}
