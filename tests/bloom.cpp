#include "post_common.hpp"
#include "../src/layer.cpp"
static void stub(){}
static bool substituted,fail;
static VkResult VKAPI_CALL capture(VkDevice,VkPipelineCache,unsigned,const VkGraphicsPipelineCreateInfo* p,
                                   const VkAllocationCallbacks*,VkPipeline* out){
    auto m=static_cast<const VkShaderModuleCreateInfo*>(p->pStages[1].pNext);
    substituted=m->pCode==nvr::shaders::bloom_a;
    if(substituted && fail)return VK_ERROR_UNKNOWN;
    *out=handle<VkPipeline>(200);
    return VK_SUCCESS;
}
int main(int argc,char** argv){
    assert(argc==3);
    auto vs=load(argv[1]),fsCode=load(argv[2]);
    void* table=handle<void*>(11);
    auto d=reinterpret_cast<VkDevice>(&table);
    auto i=reinterpret_cast<VkInstance>(&table);
    instances[table]={i,[](VkInstance,const char*)->PFN_vkVoidFunction{return stub;},true};
    for(auto ao:{"0","3"})for(auto setting:{"","0","1","2"}){
        if(!*setting)unsetenv("NIER_BLOOM_OPT");else setenv("NIER_BLOOM_OPT",setting,1);
        setenv("NIER_AO_V3",ao,1);
        bool enabled=!*setting || !strcmp(setting,"1");
        auto& v=devices[table]=std::make_unique<Device>();
        v->next=[](VkDevice,const char*)->PFN_vkVoidFunction{return stub;};
        if(*ao=='3')v->ao=std::make_unique<AoV3>();
        assert(v->bloom.enabled==enabled);
        v->backend=std::make_unique<nvr::Renderer>(d,nvr::Dispatch{});
        v->CreateGraphicsPipelines=capture;
        v->DestroyDescriptorSetLayout=[](VkDevice,VkDescriptorSetLayout,const VkAllocationCallbacks*){};
        v->DestroyPipelineLayout=[](VkDevice,VkPipelineLayout,const VkAllocationCallbacks*){};
        auto check=[&](const char* n,bool hook){
            assert((GetDeviceProcAddr(d,n)!=stub)==hook);
            assert((GetInstanceProcAddr(i,n)!=stub)==hook);
        };
#define BASE(n) check("vk" #n,true);
#define LAYOUT(n) check("vk" #n,enabled || v->ao);
        INTERCEPT(BASE) BLOOM_INTERCEPT(LAYOUT)
        for(auto name:{"vkCmdDispatch","vkCreateShaderModule"})check(name,false);
        check("vkAllocateDescriptorSets",bool(v->ao));
        VkDescriptorSetLayout sets[]={handle<VkDescriptorSetLayout>(1),handle<VkDescriptorSetLayout>(2),handle<VkDescriptorSetLayout>(3)};
        VkDescriptorSetLayoutBinding bindings[3]{};
        VkDescriptorSetLayoutCreateInfo info{};info.pBindings=bindings;
        for(unsigned j=0;j<3;++j){
            info.bindingCount=j==2?3:1;
            for(unsigned k=0;k<info.bindingCount;++k){
                bindings[k]={k,j==0?VK_DESCRIPTOR_TYPE_SAMPLER:j==1?VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:
                             VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
            }
            v->bloom.remember(sets[j],info);
        }
        VkPipelineLayoutCreateInfo ci{};ci.setLayoutCount=3;ci.pSetLayouts=sets;
        VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT,0,4};
        ci.pushConstantRangeCount=1;ci.pPushConstantRanges=&range;
        VkPipelineShaderStageCreateInfo stages[2]{};
        VkShaderModuleCreateInfo modules[2]{};
        for(unsigned j=0;j<2;++j){
            auto& code=j?fsCode:vs;
            modules[j].sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
            modules[j].pCode=code.data();modules[j].codeSize=code.size()*4;
            stages[j].pNext=&modules[j];stages[j].pName="main";
            stages[j].stage=j?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;
        }
        VkPipelineRenderingCreateInfo render{};render.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        VkFormat fmt=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
        render.pColorAttachmentFormats=&fmt;render.colorAttachmentCount=1;
        VkPipelineMultisampleStateCreateInfo ms{};ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        VkGraphicsPipelineCreateInfo p{};p.pStages=stages;p.stageCount=2;p.pNext=&render;
        p.layout=handle<VkPipelineLayout>(10);p.pMultisampleState=&ms;
        auto create=[&](bool eligible){
            VkPipeline out{};
            assert(CreateGraphicsPipelines(d,nullptr,1,&p,nullptr,&out)==VK_SUCCESS);
            assert(out && substituted==(enabled && eligible));
        };
        range.size=0;v->bloom.remember(p.layout,ci);create(false);
        range.size=4;std::swap(sets[1],sets[2]);v->bloom.remember(p.layout,ci);create(false);
        std::swap(sets[1],sets[2]);v->bloom.remember(p.layout,ci);
        for(auto set:sets)DestroyDescriptorSetLayout(d,set,nullptr);
        create(true);
        stages[1].stage=VK_SHADER_STAGE_VERTEX_BIT;create(false);stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;
        fsCode.back()^=1;create(false);fsCode.back()^=1;
        vs.back()^=1;create(false);vs.back()^=1;
        fail=true;create(false);fail=false;
        assert(v->bloom.programs==unsigned(enabled));
        DestroyPipelineLayout(d,p.layout,nullptr);create(false);
        v->report();++deviceEpoch;devices.erase(table);
    }
    puts("PASS exact bloom pair, default and opt-out hooks with AO off/on, layouts, push range, stages, hashes and retry");
}
