// Device-free capture of both pipeline attempts. Inputs are supplied locally.
#include "post_common.hpp"
#include "../bridge/shading/src/layer.cpp"
#include <iostream>

static std::vector<Code> captured;
static bool failTier=false;
static VkResult VKAPI_CALL capture(VkDevice,VkPipelineCache,unsigned n,const VkGraphicsPipelineCreateInfo* p,
                                   const VkAllocationCallbacks*,VkPipeline* out){
    assert(n==1);
    auto m=static_cast<const VkShaderModuleCreateInfo*>(p->pStages[1].pNext);
    captured.emplace_back(m->pCode,m->pCode+m->codeSize/4);
    if(failTier && captured.size()==2){*out={};return VK_ERROR_UNKNOWN;}
    *out=handle<VkPipeline>(100+captured.size());
    return VK_SUCCESS;
}
static std::string hash(const Code& c){return scan::hash(c.data(),c.size());}
static Code findModule(fs::path dir,std::string prefix){
    for(auto& f:fs::directory_iterator(dir))if(f.path().stem().string().starts_with(prefix)){
        auto c=load(f.path());assert(hash(c)==f.path().stem());return c;
    }
    throw std::runtime_error(prefix);
}
struct Pipeline {
    VkShaderModuleCreateInfo m{};
    VkPipelineShaderStageCreateInfo stages[2]{};
    VkPipelineMultisampleStateCreateInfo ms{};
    VkPipelineColorBlendStateCreateInfo blend{};
    VkGraphicsPipelineCreateInfo p{};
    VkPipelineRenderingCreateInfo render{};
    VkFormat hdr=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    Pipeline(){
        m.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;
        stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;stages[1].pName="main";stages[1].pNext=&m;
        ms.sampleShadingEnable=true;ms.minSampleShading=1;
        render.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        render.colorAttachmentCount=blend.attachmentCount=1;render.pColorAttachmentFormats=&hdr;
        render.depthAttachmentFormat=render.stencilAttachmentFormat=VK_FORMAT_D24_UNORM_S8_UINT;
        p.stageCount=2;p.pStages=stages;p.pMultisampleState=&ms;p.pColorBlendState=&blend;p.pNext=&render;
    }
    Code run(const Code& c,VkSampleCountFlagBits samples=VK_SAMPLE_COUNT_8_BIT){
        captured.clear();m.pCode=c.data();m.codeSize=c.size()*4;ms.rasterizationSamples=samples;
        VkPipeline out{};
        assert(CreateGraphicsPipelines(device,nullptr,1,&p,nullptr,&out)==VK_SUCCESS);
        assert(out==handle<VkPipeline>(101));
        if(captured.size()>1)assert(paired.remove(out)==handle<VkPipeline>(100+captured.size()));
        return captured.back();
    }
};
static void structural(Pipeline& p,Code c){
    c[2]^=1; // generator metadata only, outside both lists
    assert(!nier::known(nier::fingerprint(c.data(),c.size()),3));
    for(auto samples:{VK_SAMPLE_COUNT_2_BIT,VK_SAMPLE_COUNT_4_BIT,VK_SAMPLE_COUNT_8_BIT}){
        shadingExt=2;p.run(c,samples);assert(captured.front()==c);
        shadingExt=3;p.run(c,samples);assert(captured.front()!=c);
    }
    p.ms.alphaToCoverageEnable=true;p.run(c);assert(captured.front()==c);p.ms.alphaToCoverageEnable=false;
    p.render.colorAttachmentCount=2;p.run(c);assert(captured.front()==c);p.render.colorAttachmentCount=1;
    using namespace spv;
    for(auto op:{OpAtomicIAdd,OpImageWrite,OpCopyMemory,OpControlBarrier,OpDemoteToHelperInvocation,OpDPdx}){
        auto bad=c;bad.push_back((1u<<16)|op);assert(!nier::ordinary(bad.data(),bad.size()));
    }
    for(size_t i=5;i<c.size();i+=c[i]>>16){
        auto op=c[i]&65535;
        auto reject=[&](unsigned j,unsigned v){
            auto bad=c;bad[i+j]=v;assert(!nier::ordinary(bad.data(),bad.size()));
        };
        if(op==OpTypeImage)reject(6,1);
        if(op==OpExtInst)for(unsigned inst:{35u,51u,77u})reject(4,inst);
        if(op==OpStore)reject(1,0);
        if(op==OpDecorate && c[i+2]==DecorationBuiltIn)
            for(auto b:{BuiltInSampleId,BuiltInSamplePosition,BuiltInSampleMask,BuiltInFragDepth})reject(3,b);
    }
}
int main(int argc,char** argv){
    assert(argc>=2);
    auto dir=fs::path(argv[1]),out=argc>2?fs::path(argv[2]):dir/"new";
    for(auto key:{"NIER_SHADING_EXT","NIER_R26_EXT"}){
        unsigned limit=key[5]=='S'?3:2;
        unsetenv(key);assert(nier::option(key,limit)==2);
        for(auto s:{"0","-1","4","1x","01",""}){setenv(key,s,1);assert(!nier::option(key,limit));}
        for(unsigned i=1;i<=limit;++i){setenv(key,std::to_string(i).c_str(),1);assert(nier::option(key,limit)==i);}
    }
    active=tiles=true;level=2;coarseMode=1;r26Mask=6;
    device=handle<VkDevice>(1);realCreateGraphicsPipelines=capture;
    Pipeline p;
    struct Row {const char *input,*old,*final;};
    for(Row row: {Row{"22215c21","bd55193a","53a532e8f4a66ee6"},
                  Row{"b801bee7","9c022828","84f79eb79002bfc7"},
                  Row{"9fd2ad95","55e206ad","a6c5a313e5cad9c0"},
                  Row{"8a1fd552","8a1fd552","0c054df3723d162b"}}){
        auto c=findModule(dir/"cache",row.input);
        for(auto mode:{"","0","1","2","3"}){
            if(*mode)setenv("NIER_SHADING_EXT",mode,1);else unsetenv("NIER_SHADING_EXT");
            shadingExt=nier::option("NIER_SHADING_EXT",3);
            assert(shadingExt==(*mode?unsigned(*mode-'0'):2u));
            unsigned before=shadingExtConverted;
            auto got=p.run(c);
            bool change=shadingExt>=(row.input[0]=='8'?2u:1u);
            assert(shadingExtConverted==before+change && hash(got).starts_with(change?row.final:row.old));
            std::cout<<row.input<<" mode="<<shadingExt<<" "<<hash(got)<<std::endl;
            if(change){
                save(out/(std::string(row.input)+"-converted.spv"),captured.front());
                save(out/(std::string(row.input)+"-final.spv"),got);
            }
        }
        if(row.input[0]=='2')structural(p,c);
    }
    const char* msaa=std::getenv("NIER_MSAA");
    const bool opt4=msaa && !std::strcmp(msaa,"4");
    shadingExt=0;
    using namespace nier::r26;
    unsigned zone=0;
    for(auto prefix:{"83ab8d22","90e10074","c448d979","4882f692","d724cade"}){
        auto c=findModule(dir/"cache",prefix);
        auto& z=zones[zone++];
        for(bool one:{false,true}){
            Code v=c,packed;
            if(!one)assert(nier::convert(c.data(),c.size(),v)!=nier::Kind::skip);
            assert(probes::readers(v.data(),v.size(),packed,true)==probes::Match::compact);
            assert(nier::reach::filter(packed,2) && hash(packed)==(one?z.single:z.centroid));
            auto ext=one?Extension::single:Extension::msaa;
            auto name=std::string("zone")+std::to_string(zone)+(one?"-one":"");
            save(out/(name+".spv"),packed);
            Code bad=packed,unused;bad.back()^=1;
            assert(!rewrite(bad,6,unused,ext) && !rewrite(packed,6,unused));
            for(unsigned bits:{2u,4u,6u}){
                Code edited;
                if(z.excluded==3 && bits==2){assert(!rewrite(packed,bits,edited,ext));edited=packed;}
                else assert(rewrite(packed,bits,edited,ext));
                save(out/(name+"-"+std::to_string(bits)+".spv"),edited);
            }
            auto samples=one?VK_SAMPLE_COUNT_1_BIT:VK_SAMPLE_COUNT_8_BIT;
            Code retry=packed;
            if(one && !dxvk::nvr_fsr::available)
                assert(probes::readers(v.data(),v.size(),retry,true)==probes::Match::compact);
            for(coarseMode=1;coarseMode<=3;++coarseMode){
                Code fast,base=retry;
                assert(rewrite(packed,6,fast,ext) && probes::coarsen(fast,coarseMode) && probes::coarsen(base,coarseMode));
                for(auto mode:{"","0","1","2"}){
                    if(*mode)setenv("NIER_R26_EXT",mode,1);else unsetenv("NIER_R26_EXT");
                    r26Ext=nier::option("NIER_R26_EXT",2);
                    assert(r26Ext==(*mode?unsigned(*mode-'0'):2u));
                    auto before=r26ExtHits.load();
                    bool hit=r26Ext>=(one?2u:1u);
                    assert(p.run(c,samples)==(hit?fast:base) && r26ExtHits==before+hit);
                    if(hit){
                        failTier=true;
                        assert(p.run(c,samples)==base && captured.size()==3 && captured[1]==fast && r26ExtHits==before+1);
                        failTier=false;
                    }
                }
                save(out/(name+"-fast"+std::to_string(coarseMode)+".spv"),fast);
                save(out/(name+"-retry"+std::to_string(coarseMode)+".spv"),base);
            }
            coarseMode=1;r26Ext=2;
            auto before=r26ExtHits.load();
            p.ms.alphaToCoverageEnable=true;p.run(c,samples);p.ms.alphaToCoverageEnable=false;
            p.run(c,VK_SAMPLE_COUNT_2_BIT);
            assert(r26ExtHits==before);
            if(!one){
                auto four=p.run(c,VK_SAMPLE_COUNT_4_BIT);
                assert(r26ExtHits==before+opt4);
                auto eight=p.run(c,VK_SAMPLE_COUNT_8_BIT);
                assert(r26ExtHits==before+opt4+1 && (four==eight)==opt4);
                p.ms.alphaToOneEnable=true;p.run(c,VK_SAMPLE_COUNT_4_BIT);p.ms.alphaToOneEnable=false;
                assert(r26ExtHits==before+opt4+1);
            }
        }
    }
    for(auto& m:singles){
        Code v=load(dir/"ir"/(std::string(m.sha)+".spv")),centroid,fast,ref,converted;
        assert(nier::convert(v.data(),v.size(),centroid)!=nier::Kind::skip);
        for(unsigned bits:{2u,4u,6u}){
            assert(rewrite(v,bits,fast,Extension::single) && rewrite(centroid,bits,ref));
            assert(nier::convert(fast.data(),fast.size(),converted)!=nier::Kind::skip && converted==ref);
            save(out/(std::string(m.sha)+"-"+std::to_string(bits)+".spv"),fast);
        }
    }
    printf("PASS R26 opt4=%d, five zones and 8x control\n",int(opt4));
    printf("PASS shadingExtConverted=%u r26ExtHits=%u\n",shadingExtConverted.load(),r26ExtHits.load());
}
