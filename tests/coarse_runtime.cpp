// Device-free layer test. Arguments are a live reader and original C2 writer.
#include "post_common.hpp"
#include "../bridge/shading/src/layer.cpp"
#include <chrono>
#include <array>
static VkPipeline last;
static unsigned sx,sy,sz;
static uintptr_t serial;
static Code emitted;
static void stub(){}
static void VKAPI_CALL bind(VkCommandBuffer,VkPipelineBindPoint,VkPipeline p){last=p;}
static void VKAPI_CALL dispatch(VkCommandBuffer,unsigned x,unsigned y,unsigned z){sx=x;sy=y;sz=z;}
static VkResult record(const VkPipelineShaderStageCreateInfo& stage,VkPipeline* out){
    auto m=static_cast<const VkShaderModuleCreateInfo*>(stage.pNext);
    emitted.assign(m->pCode,m->pCode+m->codeSize/4);
    *out=handle<VkPipeline>(++serial);
    return VK_SUCCESS;
}
static void configure(unsigned mode,int trim){
    if(mode==4)unsetenv("NIER_C2_COARSE");
    else setenv("NIER_C2_COARSE",std::to_string(mode).c_str(),1);
    if(trim<0)unsetenv("NIER_C2_DISPATCH");
    else setenv("NIER_C2_DISPATCH",std::to_string(trim).c_str(),1);
    configureCoarse();
    assert(coarseMode==(mode==4?1:mode) && trimDispatch==bool(coarseMode && trim));
    auto check=[](const char* n,bool hook){
        assert((GetDeviceProcAddr(device,n)!=stub)==hook);
        assert((GetInstanceProcAddr(inst,n)!=stub)==hook);
    };
#define CHECK_TRIM(n) check("vk" #n,trimDispatch);
#define CHECK_BASE(n) check("vk" #n,true);
    TRIM_HOOKS(CHECK_TRIM) HOOKS(CHECK_BASE)
    for(auto n:{"vkCmdDraw","vkCmdDrawIndexed","vkCmdBindDescriptorSets","vkUpdateDescriptorSets",
                "vkCmdDispatchIndirect","vkCmdDispatchBase"})check(n,false);
}
int main(int argc,char** argv){
    assert(argc==3 || argc==4);
    setenv("NIER_TILES","1",1);
    active=shortLoop=tiles=true;device=handle<VkDevice>(1);inst=handle<VkInstance>(2);
    next_i=[](VkInstance,const char*)->PFN_vkVoidFunction{return stub;};
    next_d=[](VkDevice,const char*)->PFN_vkVoidFunction{return stub;};
    realCmdBindPipeline=bind;realCmdDispatch=dispatch;
    realCreateGraphicsPipelines=[](VkDevice,VkPipelineCache,unsigned,const VkGraphicsPipelineCreateInfo* p,
        const VkAllocationCallbacks*,VkPipeline* out){return record(p->pStages[1],out);};
    realCreateComputePipelines=[](VkDevice,VkPipelineCache,unsigned,const VkComputePipelineCreateInfo* p,
        const VkAllocationCallbacks*,VkPipeline* out){return record(p->stage,out);};
    realDestroyPipeline=[](VkDevice,VkPipeline,const VkAllocationCallbacks*){};
    realDestroyDevice=[](VkDevice,const VkAllocationCallbacks*){};
    realBeginCommandBuffer=[](VkCommandBuffer,const VkCommandBufferBeginInfo*){return VK_SUCCESS;};
    realResetCommandBuffer=[](VkCommandBuffer,VkCommandBufferResetFlags){return VK_SUCCESS;};
    realFreeCommandBuffers=[](VkDevice,VkCommandPool,unsigned,const VkCommandBuffer*){};
    auto reader=load(argv[1]),writer=load(argv[2]);
    unsigned name=0;
    size_t binding=0,set=0,coord=0;
    for(size_t p=5;p<reader.size();p+=reader[p]>>16){
        if(reader[p]==(3u<<16|spv::OpName) && !memcmp(&reader[p+2],"t25",4))name=reader[p+1];
        if(reader[p]!=(4u<<16|spv::OpDecorate))continue;
        if(reader[p+1]==name && reader[p+2]==spv::DecorationBinding)binding=p+3;
        if(reader[p+1]==name && reader[p+2]==spv::DecorationDescriptorSet)set=p+3;
        if(reader[p+2]==spv::DecorationBuiltIn && reader[p+3]==spv::BuiltInFragCoord)coord=p+3;
    }
    assert(name && binding && set && coord);
    VkShaderModuleCreateInfo m{};m.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;
    stages[1].pNext=&m;stages[1].pName="main";stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;
    VkGraphicsPipelineCreateInfo g{};g.stageCount=2;g.pStages=stages;
    VkComputePipelineCreateInfo c{};c.stage.pName="main";c.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;c.stage.pNext=&m;
    auto create=[&](VkPipeline* out){
        m.pCode=reader.data();m.codeSize=4*reader.size();
        return CreateGraphicsPipelines(device,nullptr,1,&g,nullptr,out);
    };
    auto cmd=handle<VkCommandBuffer>(55),other=handle<VkCommandBuffer>(56);
    for(auto invalid:{"","01","-1","4","1x"," 1"}){
        setenv("NIER_C2_COARSE",invalid,1);
        configureCoarse();
        assert(!coarseMode && !trimDispatch);
        unsetenv("NIER_C2_COARSE");
        setenv("NIER_C2_DISPATCH",invalid,1);
        configureCoarse();
        assert(coarseMode==1 && !trimDispatch);
    }
    configure(4,-1);
    for(unsigned mode:{0,1,2,3})for(int trim:{0,1,-1}){
        configure(mode,trim);
        coarseReaders=coarseDispatches=coarseFallbacks=0;
        std::array<VkPipeline,228> keys{};
        for(unsigned j=0;j<keys.size();++j){
            if(mode){
                reader[binding]=j%64;reader[set]=3+j%3;
                reader[3]=j==227?0xfffe0000u:70000;
            }
            assert(create(&keys[j])==VK_SUCCESS);
            Code expected;
            assert(probes::readers(reader.data(),reader.size(),expected,mode)==probes::Match::compact);
            if(mode)assert(probes::coarsen(expected,mode));
            assert(emitted==expected);
        }
        assert(coarseReaders==(mode?228:0));
        m.pCode=writer.data();m.codeSize=4*writer.size();
        VkPipeline w{};
        assert(CreateComputePipelines(device,nullptr,1,&c,nullptr,&w)==VK_SUCCESS);
        const char* sha[]={tileHash,tiles_aHash,tiles_ctwoHash,tiles_cfullHash};
        assert(scan::hash(emitted.data(),emitted.size())==sha[mode]);
        auto call=trimDispatch?CmdDispatch:dispatch;
        auto activate=[&]{CmdBindPipeline(cmd,compute,w);assert(last==handle<VkPipeline>(uintptr_t(w)+1));};
        auto odd=[&](VkCommandBuffer b,bool activeWriter){
            call(b,81,79,1);
            assert(sx==(activeWriter && trimDispatch?41u:81u) && sy==(activeWriter && trimDispatch?40u:79u) && sz==1);
        };
        activate();
        call(cmd,80,80,1);
        assert(sx==(trimDispatch?40u:80u) && sy==sx && sz==1);
        for(auto k:keys){CmdBindPipeline(cmd,graphics,k);assert(last==handle<VkPipeline>(uintptr_t(k)+1));}
        odd(cmd,true);odd(other,false);
        call(cmd,9,10,2);assert(sx==9 && sy==10 && sz==2);
        call(cmd,0,9,1);assert(!sx && sy==9);
        call(cmd,~0u,1,1);assert(sx==(trimDispatch?0x80000000u:~0u));
        CmdBindPipeline(cmd,compute,handle<VkPipeline>(900000));odd(cmd,false);
        if(trimDispatch){
            activate();BeginCommandBuffer(cmd,nullptr);odd(cmd,false);
            activate();ResetCommandBuffer(cmd,0);odd(cmd,false);
            activate();FreeCommandBuffers(device,nullptr,1,&cmd);odd(cmd,false);
            assert(coarseDispatches==3);
        }
        if(argc==4 && mode==1 && trim>=0){
            for(unsigned draws:{64,128,228}){
                std::array<double,101> times{};
                for(auto& d:times){
                    auto start=std::chrono::steady_clock::now();
                    for(unsigned frame=0;frame<100;++frame){
                        CmdBindPipeline(cmd,compute,w);call(cmd,80,80,1);
                        for(unsigned k=0;k<draws;++k)CmdBindPipeline(cmd,graphics,keys[k]);
                        CmdBindPipeline(cmd,compute,handle<VkPipeline>(900000));call(cmd,80,80,1);
                    }
                    d=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count()/100;
                }
                std::sort(times.begin(),times.end());
                printf("D%d graphics=%u compute=2 dispatch=2 median=%.4f p95=%.4f us/frame\n",trim,draws,times[50],times[95]);
            }
        }
        if(mode){
            VkComputePipelineCreateInfo batch[]={c,c};
            VkPipeline outputs[2]={w,w};
            assert(CreateComputePipelines(device,nullptr,2,batch,nullptr,outputs)==VK_ERROR_INITIALIZATION_FAILED);
            assert(!outputs[0] && !outputs[1]);
            reader[coord]=spv::BuiltInPosition;
            VkPipeline bad{};
            assert(create(&bad)==VK_ERROR_INITIALIZATION_FAILED && !bad);
            paired.reset([](VkPipeline){});
            assert(create(&bad)==VK_SUCCESS && bad && paired.stats().state==probes::Pairing::State::standard);
            reader[coord]=spv::BuiltInFragCoord;
        }
        DestroyDevice(device,nullptr);
    }
    puts("PASS hooks, 228 pairs, writer identity, D0/D1, reset/free, fail closed");
}
