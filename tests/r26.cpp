#include "post_common.hpp"
#include "nier_program.h"
#include "nier_surface.h"
#include "../bridge/shading/src/layer.cpp"

static Code captured[3];
static bool reject=false;
static VkSampleCountFlagBits samples;
static unsigned calls;
static VkResult VKAPI_CALL capture(VkDevice,VkPipelineCache,unsigned n,const VkGraphicsPipelineCreateInfo* info,
                                   const VkAllocationCallbacks*,VkPipeline* out){
    assert(n==1 && calls<3);
    assert(info->pMultisampleState->rasterizationSamples==samples);
    auto* words=static_cast<const VkShaderModuleCreateInfo*>(info->pStages[1].pNext);
    captured[calls].assign(words->pCode,words->pCode+words->codeSize/4);
    *out=handle<VkPipeline>(100+(calls++));
    if(reject && calls==2){*out=nullptr;return VK_ERROR_UNKNOWN;}
    return VK_SUCCESS;
}

// Each row is rebuilt from the pre-specialization capture. No SPIR-V
// words from the application are compiled into the product or test.
static void hook(Code raw,unsigned rank,unsigned mask,unsigned profile,bool alias,
                 const Code& base,const fs::path& output) {
    assert(dxvk::nier::scope::remove(raw,mask)==int(mask));
    Code unspecialized=raw;
    dxvk::nier::surface::simplify(raw,profile,alias);
    if(rank==1 || rank==5 || rank==6 || rank==7){
        assert(profile==1);
        // Verify that this key cannot arise without the required zero
        // coefficients, including the unspecialized cube-only path.
        for(unsigned other:{0u,2u,3u})for(bool cube:{false,true}){
            Code candidate=unspecialized;
            dxvk::nier::surface::simplify(candidate,other,cube);
            assert(candidate!=raw);
        }
    }
    VkShaderModuleCreateInfo m{};
    m.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    m.pCode=raw.data();m.codeSize=4*raw.size();
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;
    stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT; stages[1].pName="main"; stages[1].pNext=&m;
    VkPipelineMultisampleStateCreateInfo ms{};
    ms.rasterizationSamples=VK_SAMPLE_COUNT_8_BIT;
    ms.sampleShadingEnable=VK_TRUE;ms.minSampleShading=1.0f;
    VkPipelineColorBlendStateCreateInfo color{};
    color.attachmentCount=1;
    VkGraphicsPipelineCreateInfo p{};
    p.stageCount=2;p.pStages=stages;p.pMultisampleState=&ms;p.pColorBlendState=&color;
    active=tiles=true;level=2;
    device=handle<VkDevice>(1);realCreateGraphicsPipelines=capture;
    for(auto countFlag:{VK_SAMPLE_COUNT_8_BIT,VK_SAMPLE_COUNT_4_BIT,VK_SAMPLE_COUNT_2_BIT})
    for(unsigned bits:{0u,2u,4u,6u}){
        r26Mask=bits;
        samples=ms.rasterizationSamples=countFlag;
        Code changed;
        bool edit=samples==VK_SAMPLE_COUNT_8_BIT && nier::r26::rewrite(base,bits,changed);
        assert(edit==(samples==VK_SAMPLE_COUNT_8_BIT && bits));
        for(int fail=0;fail<=(edit && bits==6);++fail){
            VkPipeline out{};
            reject=fail;calls=0;
            assert(CreateGraphicsPipelines(device,nullptr,1,&p,nullptr,&out)==VK_SUCCESS);
            assert(calls==2u+reject && out==handle<VkPipeline>(100));
            assert(captured[1]==(edit?changed:base));
            if(reject)assert(captured[2]==base);
            assert(paired.remove(out)==handle<VkPipeline>(101+reject));
            assert(ms.rasterizationSamples==countFlag && ms.sampleShadingEnable);
            if(edit && !fail)save(output.string()+"-"+std::to_string(bits)+".spv",changed);
        }
    }
    // Force tier rejection through the actual layer and verify that the
    // compact retry has the same coarse ABI, on every pinned material.
    for(unsigned mode:{1u,2u,3u}){
        coarseMode=mode;r26Mask=6;
        samples=ms.rasterizationSamples=VK_SAMPLE_COUNT_8_BIT;
        Code fast,compact=base;
        assert(nier::r26::rewrite(base,6,fast));
        assert(probes::coarsen(fast,mode) && probes::coarsen(compact,mode));
        calls=0;reject=true;
        VkPipeline out{};
        assert(CreateGraphicsPipelines(device,nullptr,1,&p,nullptr,&out)==VK_SUCCESS);
        assert(calls==3 && captured[1]==fast && captured[2]==compact);
        assert(paired.remove(out)==handle<VkPipeline>(102));
        coarseMode=0;reject=false;
    }
    if(output.string().ends_with("_BP")){
        Code centroid,packed;
        assert(nier::convert(raw.data(),raw.size(),centroid)!=nier::Kind::skip);
        assert(probes::readers(centroid.data(),centroid.size(),packed)==probes::Match::compact);
        m.pCode=centroid.data();m.codeSize=4*centroid.size();
        ms.sampleShadingEnable=false;ms.minSampleShading=0;
        samples=ms.rasterizationSamples=VK_SAMPLE_COUNT_8_BIT;
        VkSampleCountFlagBits single=VK_SAMPLE_COUNT_1_BIT;
        VkAttachmentSampleCountInfoNV count{};
        count.sType=VK_STRUCTURE_TYPE_ATTACHMENT_SAMPLE_COUNT_INFO_NV;
        count.colorAttachmentCount=1;count.pColorAttachmentSamples=&single;
        count.depthStencilAttachmentSamples=VK_SAMPLE_COUNT_8_BIT;
        VkPipelineRenderingCreateInfo render{};
        VkFormat hdr=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
        render.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        render.pNext=&count;render.colorAttachmentCount=1;render.pColorAttachmentFormats=&hdr;
        p.pNext=&render;
        save(output.parent_path().parent_path()/"direct-input"/(output.filename().string()+".spv"),packed);
        for(unsigned bits:{0u,2u,4u,6u}){
            Code changed;
            assert(nier::r26::rewrite(packed,bits,changed)==bool(bits));
            r26Mask=bits;
            for(unsigned trial=0;trial<5;++trial){
                reject=trial==1 && bits;
                calls=0;
                VkPipeline out{};
                ms.alphaToCoverageEnable=trial==2;
                render.pNext=trial==3?nullptr:&count;
                single=trial==4?VK_SAMPLE_COUNT_4_BIT:VK_SAMPLE_COUNT_1_BIT;
                assert(CreateGraphicsPipelines(device,nullptr,1,&p,nullptr,&out)==VK_SUCCESS);
                assert(calls==2u+reject && captured[1]==(bits && trial<2?changed:packed));
                if(reject)assert(captured[2]==packed);
                assert(paired.remove(out)==handle<VkPipeline>(101+reject));
            }
            if(bits)save(output.string()+"-direct-"+std::to_string(bits)+".spv",changed);
        }
        printf("PASS direct rank %u masks 0/2/4/6 %s\n",rank,scan::hash(packed.data(),packed.size()).c_str());
    }
    Code result{999};
    for(unsigned bad:{1u,3u,5u,7u,8u,14u})
        assert(!nier::r26::rewrite(base,bad,result) && result==Code{999});
    for(size_t i=0;i<base.size();++i){
        auto bad=base;bad[i]^=1;
        assert(!nier::r26::rewrite(bad,6,result) && result==Code{999});
    }
    printf("PASS %s, masks 0/2/4/6 at 2x/4x/8x, failed compile retry, %zu mutated words rejected\n",
           output.filename().c_str(),base.size());
}

int main(int argc,char** argv){
    assert(argc==3);
    unsetenv("NIER_R26_FAST");assert(nier::r26::mode()==6);
    for(const char* x:{"","-1","1","3","5","7","8","16"," 1","1 ","+1","1x","0x1","4294967296","abc","1.5"}){
        setenv("NIER_R26_FAST",x,1);assert(!nier::r26::mode());
    }
    for(unsigned i:{0u,2u,4u,6u}){
        setenv("NIER_R26_FAST",std::to_string(i).c_str(),1);
        assert(nier::r26::mode()==i);
    }
    std::ifstream input(argv[1]);
    std::string name,original,compiled;
    unsigned rank,mask,profile,alias;
    unsigned count=0;
    while(input>>name>>rank>>mask>>profile>>alias>>original>>compiled){
        hook(load(original),rank,mask,profile,alias,load(compiled),fs::path(argv[2])/name);
        ++count;
    }
    assert(count==20);
}
