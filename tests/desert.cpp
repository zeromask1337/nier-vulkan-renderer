// Device-free first-use replay. DevBench supplies the linked shader pairs.
#include "post_common.hpp"
#include "../bridge/shading/src/layer.cpp"
#include "nier_surface.h"
#include <string_view>

static constexpr auto effectVS="254878dde1108e54b8620f9fe26c7dc8dd710e426167971dc5ee838ca3cc3581";
static constexpr auto effectFS="c43c65f91c9412bc1d12e2688b57d308c88c367dc170a63191f8f24e7d149910";
static constexpr auto readerVS="646c22306af91031d097ad203e9a37e114c6e61c55df63aae668cd62cf02f6a9";
static constexpr auto reader2="fa96f1f1f6b2aa215a1183547de3252024982b7e69475d3e33f58a07638983ad";
static constexpr auto reader3="015453ef095c346d40b1a64243cebaa52cff48ea4ecc5d8cea873badef54c25c";

// The two R26 inputs are independent fragment libraries. Model the pinned
// DXVK merged binding map for this VS (three UBOs, no sampler push data).
static void mergeReader(Code& words){
    using namespace spv;
    unsigned ubos=0,storage=0,push=0;
    for(size_t i=5;i<words.size();i+=words[i]>>16){
        auto* a=&words[i];
        if(a[0]==((4u<<16)|OpDecorate) && a[2]==DecorationBinding && a[3]>=14){
            assert(words[i-4]==((4u<<16)|OpDecorate) && words[i-3]==a[1] &&
                   words[i-2]==DecorationDescriptorSet && words[i-1]==1);
            if(a[3]<22){
                words[i-1]=2;a[3]=3+(a[3]-14);++ubos;
            }else{
                a[3]-=8;++storage;
            }
        }
        if(a[0]==((5u<<16)|OpMemberDecorate) && a[1]==207 && a[3]==DecorationOffset){
            assert(a[4]==192+2*a[2]);a[4]-=192;++push;
        }
    }
    assert(ubos==8 && storage==3 && push==12);
}

// Check every instruction, including the conditional demote and output stores.
static void checkCentroid(const Code& in,const Code& out,unsigned varyings){
    using namespace spv;
    unsigned coord=0,removed=0,changed=0,demotes=0;
    size_t j=5;
    assert(out.size()>=5 && std::equal(in.begin(),in.begin()+5,out.begin()));
    for(size_t i=5;i<in.size();i+=in[i]>>16){
        auto a=&in[i];
        auto n=a[0]>>16;
        if(a[0]==((4u<<16)|OpDecorate) && a[2]==DecorationBuiltIn && a[3]==BuiltInFragCoord)
            coord=a[1];
        if((a[0]&65535)==OpDemoteToHelperInvocation)++demotes;
        if(a[0]==((3u<<16)|OpDecorate) && a[2]==DecorationSample){
            if(a[1]==coord){++removed;continue;}
            assert(j+n<=out.size() && out[j]==a[0] && out[j+1]==a[1] && out[j+2]==DecorationCentroid);
            ++changed;
        }else assert(j+n<=out.size() && std::equal(a,a+n,out.begin()+j));
        j+=n;
    }
    assert(j==out.size() && removed==1 && changed==varyings && demotes==1);
}

static std::vector<Code> attempts;
static VkResult reject;
static VkResult VKAPI_CALL capture(VkDevice,VkPipelineCache,unsigned n,const VkGraphicsPipelineCreateInfo* p,
                                   const VkAllocationCallbacks*,VkPipeline* out){
    assert(n==1 && p->stageCount==2);
    auto m=static_cast<const VkShaderModuleCreateInfo*>(p->pStages[1].pNext);
    auto& ms=*p->pMultisampleState;
    assert(ms.rasterizationSamples==8 && *ms.pSampleMask==0xff);
    assert(ms.sampleShadingEnable==(level<2 || (attempts.size()==1 && reject!=VK_SUCCESS)));
    assert(ms.minSampleShading==float(ms.sampleShadingEnable));
    attempts.emplace_back(m->pCode,m->pCode+m->codeSize/4);
    if(attempts.size()==1 && reject!=VK_SUCCESS){*out={};return reject;}
    *out=handle<VkPipeline>(100+attempts.size());
    return VK_SUCCESS;
}

static void replay(Code vs,Code fs,bool reader,const char* expected,const fs::path& out){
    if(reader){
        assert(nier::known(nier::fingerprint(fs.data(),fs.size())));
        auto profile=fs;
        assert(dxvk::nier::surface::simplify(profile,1,false)>0); // cube alias without CB1 folding
        mergeReader(fs);
        save(out.string()+"-merged.spv",fs);
    }
    VkShaderModuleCreateInfo modules[2]{};
    VkPipelineShaderStageCreateInfo stages[2]{};
    for(unsigned i=0;i<2;++i){
        auto& code=i?fs:vs;
        modules[i].sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        modules[i].pCode=code.data();modules[i].codeSize=code.size()*4;
        stages[i].stage=i?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;
        stages[i].pName="main";stages[i].pNext=&modules[i];
    }
    VkFormat format=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    VkPipelineRenderingCreateInfo render{};
    render.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    render.colorAttachmentCount=1;render.pColorAttachmentFormats=&format;
    render.depthAttachmentFormat=render.stencilAttachmentFormat=VK_FORMAT_D24_UNORM_S8_UINT;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.attachmentCount=1;
    VkSampleMask mask=0xff;
    VkPipelineMultisampleStateCreateInfo ms{};
    ms.rasterizationSamples=VK_SAMPLE_COUNT_8_BIT;ms.pSampleMask=&mask;
    ms.sampleShadingEnable=true;ms.minSampleShading=1;
    VkGraphicsPipelineCreateInfo p{};
    p.pNext=&render;p.pStages=stages;p.stageCount=2;p.pMultisampleState=&ms;p.pColorBlendState=&blend;
    auto kind=[&]{return Variant{}.prepare(p);};
    shadingExt=2;
    assert(kind()==Kind::discard);
    auto skip=[&](auto& field,auto value){
        auto old=field;field=value;assert(kind()==Kind::skip);field=old;
    };
    skip(ms.rasterizationSamples,VK_SAMPLE_COUNT_1_BIT);
    skip(ms.alphaToCoverageEnable,true);
    skip(p.flags,VK_PIPELINE_CREATE_LIBRARY_BIT_KHR);
    skip(p.stageCount,1);
    skip(fs[2],fs[2]^1);
    if(!reader){
        skip(shadingExt,0);skip(shadingExt,1);
        skip(ms.rasterizationSamples,VK_SAMPLE_COUNT_4_BIT);
        skip(ms.alphaToOneEnable,true);
        skip(vs[2],vs[2]^1);
        skip(format,VK_FORMAT_R8_UNORM);
        skip(render.depthAttachmentFormat,VK_FORMAT_D32_SFLOAT);
        skip(render.stencilAttachmentFormat,VK_FORMAT_UNDEFINED);
        skip(stages[0].pName,"other");
        skip(stages[1].pName,"other");
        skip(modules[0].pNext,&render);
        skip(modules[1].pNext,&render);
        VkDynamicState sample=VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT;
        VkPipelineDynamicStateCreateInfo dyn{};
        dyn.dynamicStateCount=1;dyn.pDynamicStates=&sample;
        skip(p.pDynamicState,&dyn);
    }
    VkPipeline result{};
    auto run=[&](VkResult failure){
        attempts.clear();reject=failure;
        auto status=CreateGraphicsPipelines(device,nullptr,1,&p,nullptr,&result);
        assert(ms.sampleShadingEnable && ms.minSampleShading==1 && p.pStages==stages && stages[1].pNext==&modules[1]);
        return status;
    };
    tiles=false;
    for(level=0;level<2;++level)
        assert(run(VK_SUCCESS)==VK_SUCCESS && attempts.size()==1 && attempts[0]==fs);
    assert(run(VK_ERROR_UNKNOWN)==VK_SUCCESS && attempts.size()==2 && attempts[1]==fs);
    checkCentroid(fs,attempts[0],reader?4:2);
    assert(run(VK_ERROR_DEVICE_LOST)==VK_ERROR_DEVICE_LOST && attempts.size()==1);
    tiles=reader;
    assert(run(VK_SUCCESS)==VK_SUCCESS && attempts.size()==1u+reader);
    checkCentroid(fs,attempts[0],reader?4:2);
    save(out.string()+"-centroid.spv",attempts[0]);
    if(reader){
        assert(paired.remove(result)==handle<VkPipeline>(102));
        save(out.string()+"-paired.spv",attempts[1]);
    }
    // Both merged readers must match the captured steady-state pipelines.
    assert(scan::hash(attempts.back().data(),attempts.back().size())==expected);
    std::printf("Desert linked %s final %s\n",scan::hash(fs.data(),fs.size()).c_str(),expected);
}

int main(int argc,char** argv){
    assert(argc==4);
    active=true;level=2;coarseMode=1;r26Mask=6;r26Ext=2;
    device=handle<VkDevice>(1);realCreateGraphicsPipelines=capture;
    auto selected=[&](const char* id){return std::string_view(argv[2]).find(id)!=std::string_view::npos;};
    auto input=[&](const char* id){
        auto c=load(fs::path(argv[1])/(std::string(id)+".spv"));
        assert(scan::hash(c.data(),c.size())==id);
        return c;
    };
    auto pair=[&](const char* vs,const char* fsId,const char* expected){
        if(!selected(vs) || !selected(fsId))return false;
        replay(input(vs),input(fsId),std::string_view(vs)==readerVS,expected,fs::path(argv[3])/fsId);
        std::printf("PASS SPIR-V replay %s\n",fsId);
        return true;
    };
    if(pair(effectVS,effectFS,"b88f8a501f13ab616602c9e1de401b4afa2c5dbdd145e5c4ca94ca33250a3064"))
        std::printf("PASS SPIR-V replay %s\n",effectVS);
    bool mask2=pair(readerVS,reader2,"a90965c9e4514469b90f377575b0eb9a7535ac8d0e60c61edf1a85d4a1119fb7");
    bool mask3=pair(readerVS,reader3,"3c941e7b1639f11e7bbcdede3392d5bb724a893a4729a7f117522f97680f8e05");
    if(mask2 || mask3)std::printf("PASS SPIR-V replay %s\n",readerVS);
}
