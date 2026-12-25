#include "post_common.hpp"
#include "../src/layer.cpp"

using namespace nvr;
static const auto app=handle<VkPipeline>(100),replacement=handle<VkPipeline>(101);
static const auto heap=handle<VkDescriptorSet>(200),sources=handle<VkDescriptorSet>(201);
static const auto sampler=handle<VkSampler>(300),other=handle<VkSampler>(301);
static const auto image=handle<VkImage>(400);
static const auto view=handle<VkImageView>(500),aliasView=handle<VkImageView>(501);
static const auto layout=handle<VkPipelineLayout>(600);
static constexpr auto graphics=VK_PIPELINE_BIND_POINT_GRAPHICS;
static constexpr auto readOnly=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
static std::vector<VkPipeline> events;
static Code emitted;
static int pipelines=0,modules=0;
static bool reject=false;
static VkResult VKAPI_CALL create(VkDevice,VkPipelineCache,unsigned n,const VkGraphicsPipelineCreateInfo* p,
        const VkAllocationCallbacks*,VkPipeline* out){
    assert(n==1 && p->stageCount==2 && p->layout==layout);
    assert(p->pMultisampleState->rasterizationSamples==VK_SAMPLE_COUNT_1_BIT);
    bool alt=p->pStages[1].module;
    assert(alt==!p->pStages[1].pNext);
    if(alt && reject)return VK_ERROR_UNKNOWN;
    *out=alt?replacement:app;
    ++pipelines;
    return VK_SUCCESS;
}
static VkResult VKAPI_CALL module(VkDevice,const VkShaderModuleCreateInfo* m,const VkAllocationCallbacks*,VkShaderModule* out){
    emitted.assign(m->pCode,m->pCode+m->codeSize/4);
    *out=handle<VkShaderModule>(1000);
    ++modules;
    return VK_SUCCESS;
}
static void VKAPI_CALL destroy(VkDevice,VkPipeline,const VkAllocationCallbacks*){--pipelines;}
static void VKAPI_CALL release(VkDevice,VkShaderModule,const VkAllocationCallbacks*){--modules;}
static void VKAPI_CALL bind(VkCommandBuffer,VkPipelineBindPoint,VkPipeline p){events.push_back(p);}

static fs::path inputs;
static constexpr const char* postNames[]={"R50","R14","R13","R16"};
static constexpr unsigned bits[]={1,2,8,4};
struct Fixture {
    unsigned index;
    bool lut;
    void* table=this;
    void* second=this;
    VkDevice d=reinterpret_cast<VkDevice>(&table);
    VkCommandBuffer cmd=reinterpret_cast<VkCommandBuffer>(&table);
    VkCommandBuffer cmd2=reinterpret_cast<VkCommandBuffer>(&second);
    Device* v;
    VkPipeline pipeline{};
    VkFormat format;
    VkPipelineShaderStageCreateInfo stages[2]{};
    VkShaderModuleCreateInfo shader[2]{};
    Code words[2];
    VkPipelineMultisampleStateCreateInfo ms{};
    VkPipelineInputAssemblyStateCreateInfo ia{};
    VkPipelineRasterizationStateCreateInfo rs{};
    VkPipelineColorBlendAttachmentState mask{};
    VkPipelineColorBlendStateCreateInfo blend{};
    VkPipelineDynamicStateCreateInfo dynamic{};
    VkDynamicState states[2]={VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT,VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE};
    VkPipelineRenderingCreateInfo rendering{};
    VkGraphicsPipelineCreateInfo p{};
    VkImageCreateInfo ci{};
    VkImageViewCreateInfo vi{};
    VkImageViewUsageCreateInfo usage{};
    VkSamplerCreateInfo si{};
    VkDescriptorImageInfo slots[4]{},tex[2]{};
    VkWriteDescriptorSet heapWrite{},w[2]{};
    uint16_t push[4]={6,8,7,7};

    explicit Fixture(unsigned i):index(i),lut(i==0){
        assert(!pipelines && !modules);
        emitted.clear();
        devices[table]=std::make_unique<Device>();v=devices.at(table).get();
        Dispatch api{create,destroy,module,release,bind,nullptr};
        v->backend=std::make_unique<Renderer>(d,api);
        v->motion=std::make_unique<Motion>(d,api);
        v->CreateGraphicsPipelines=create;
        v->DestroyPipeline=destroy;
        v->CmdBindPipeline=bind;
        v->CmdDraw=[](VkCommandBuffer,uint32_t,uint32_t,uint32_t,uint32_t){events.push_back({});};
        v->CmdBindDescriptorSets=[](VkCommandBuffer,VkPipelineBindPoint,VkPipelineLayout,uint32_t,uint32_t,
                                    const VkDescriptorSet*,uint32_t,const uint32_t*){};
        v->CmdPushConstants=[](VkCommandBuffer,VkPipelineLayout,VkShaderStageFlags,uint32_t,uint32_t,const void*){};
        v->CreateImage=[](VkDevice,const VkImageCreateInfo*,const VkAllocationCallbacks*,VkImage*){return VK_SUCCESS;};
        v->CreateImageView=[](VkDevice,const VkImageViewCreateInfo*,const VkAllocationCallbacks*,VkImageView*){return VK_SUCCESS;};
        v->CreateSampler=[](VkDevice,const VkSamplerCreateInfo*,const VkAllocationCallbacks*,VkSampler*){return VK_SUCCESS;};
        v->DestroyImage=[](VkDevice,VkImage,const VkAllocationCallbacks*){};
        v->DestroyImageView=[](VkDevice,VkImageView,const VkAllocationCallbacks*){};
        v->DestroySampler=[](VkDevice,VkSampler,const VkAllocationCallbacks*){};
        v->UpdateDescriptorSets=[](VkDevice,uint32_t,const VkWriteDescriptorSet*,uint32_t,const VkCopyDescriptorSet*){};
        v->UpdateDescriptorSetWithTemplate=v->UpdateDescriptorSetWithTemplateKHR=
            [](VkDevice,VkDescriptorSet,VkDescriptorUpdateTemplate,const void*){};
        v->CmdExecuteCommands=[](VkCommandBuffer,uint32_t,const VkCommandBuffer*){};
        v->CmdEndRendering=[](VkCommandBuffer){};
        v->ResetCommandBuffer=[](VkCommandBuffer,VkCommandBufferResetFlags){return VK_SUCCESS;};
        v->BeginCommandBuffer=[](VkCommandBuffer,const VkCommandBufferBeginInfo*){return VK_SUCCESS;};
        v->FreeDescriptorSets=[](VkDevice,VkDescriptorPool,uint32_t,const VkDescriptorSet*){return VK_SUCCESS;};
        v->ResetDescriptorPool=[](VkDevice,VkDescriptorPool,VkDescriptorPoolResetFlags){return VK_SUCCESS;};
        v->DestroyDescriptorPool=[](VkDevice,VkDescriptorPool,const VkAllocationCallbacks*){};

        words[0]=load(inputs/(lut?"VS_R50.spv":"VS_AO.spv"));
        words[1]=load(inputs/(std::string(postNames[i])+"_BASE.spv"));
        for(unsigned j=0;j<2;++j){
            shader[j].sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
            shader[j].pCode=words[j].data();shader[j].codeSize=4*words[j].size();
            stages[j].stage=j?VK_SHADER_STAGE_FRAGMENT_BIT:VK_SHADER_STAGE_VERTEX_BIT;
            stages[j].pName="main";stages[j].pNext=&shader[j];
        }
        format=lut?VK_FORMAT_B10G11R11_UFLOAT_PACK32:VK_FORMAT_R8_UNORM;
        ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
        mask.colorWriteMask=15;
        blend.attachmentCount=1;blend.pAttachments=&mask;
        dynamic.dynamicStateCount=2;dynamic.pDynamicStates=states;
        rendering.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        rendering.colorAttachmentCount=1;rendering.pColorAttachmentFormats=&format;
        p.pStages=stages;p.stageCount=2;p.pNext=&rendering;p.pColorBlendState=&blend;
        p.pMultisampleState=&ms;p.pRasterizationState=&rs;p.pInputAssemblyState=&ia;
        p.pDynamicState=&dynamic;p.layout=layout;
        ci.imageType=VK_IMAGE_TYPE_2D;ci.extent=lut?VkExtent3D{256,16,1}:VkExtent3D{1280,720,1};
        ci.mipLevels=ci.arrayLayers=1;ci.samples=VK_SAMPLE_COUNT_1_BIT;
        ci.format=lut?VK_FORMAT_B8G8R8A8_UNORM:i==2?VK_FORMAT_R32_SFLOAT:VK_FORMAT_R8_UNORM;
        ci.usage=VK_IMAGE_USAGE_SAMPLED_BIT;
        usage.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO;
        usage.usage=VK_IMAGE_USAGE_SAMPLED_BIT;
        vi.image=image;vi.pNext=&usage;vi.viewType=VK_IMAGE_VIEW_TYPE_2D;
        vi.format=ci.format;vi.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.magFilter=si.minFilter=lut?VK_FILTER_LINEAR:VK_FILTER_NEAREST;
        si.maxLod=15.99609375f;
        slots[0].sampler=sampler;slots[1].sampler=sampler;slots[2].sampler=other;slots[3].sampler=sampler;
        heapWrite.dstSet=heap;heapWrite.dstArrayElement=6;heapWrite.descriptorCount=4;
        heapWrite.descriptorType=VK_DESCRIPTOR_TYPE_SAMPLER;heapWrite.pImageInfo=slots;
        for(unsigned j=0;j<2;++j){
            tex[j].imageView=view;tex[j].imageLayout=readOnly;
            w[j].dstSet=sources;w[j].dstBinding=lut?1+2*j:j;
            w[j].descriptorType=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;w[j].descriptorCount=1;w[j].pImageInfo=&tex[j];
        }
        if(lut){push[0]=4;push[1]=7;}
    }
    void samplerWrite(){UpdateDescriptorSets(d,1,&heapWrite,0,nullptr);}
    void addView(){
        auto h=view;
        assert(CreateImageView(d,&vi,nullptr,&h)==VK_SUCCESS);
        h=aliasView;
        assert(CreateImageView(d,&vi,nullptr,&h)==VK_SUCCESS);
    }
    void init(){
        auto h=image;
        assert(CreateImage(d,&ci,nullptr,&h)==VK_SUCCESS);
        addView();
        for(auto s:{sampler,other})assert(CreateSampler(d,&si,nullptr,&s)==VK_SUCCESS);
        samplerWrite();
        assert(CreateGraphicsPipelines(d,nullptr,1,&p,nullptr,&pipeline)==VK_SUCCESS && pipeline==app && !modules);
        if(pipelines==2 && !v->motion->inputs.contour){
            Code reference;
            assert(post::rewrite(words[1],bits[index],reference) && emitted==reference);
        }
    }
    void write(){UpdateDescriptorSets(d,lut?2:1,w,0,nullptr);}
    void pushSlots(){CmdPushConstants(cmd,layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,lut?8:4,push);}
    void record(){
        CmdBindPipeline(cmd,graphics,app);
        CmdBindDescriptorSets(cmd,graphics,layout,0,1,&heap,0,nullptr);
        write();
        VkDescriptorSet sets[]={sources,handle<VkDescriptorSet>(202)};
        CmdBindDescriptorSets(cmd,graphics,layout,1,2,sets,0,nullptr);
        pushSlots();
    }
    void expect(bool use,unsigned n=4,unsigned instances=1,unsigned first=0,unsigned base=0,bool tracked=true){
        auto& stats=v->motion->postStats[index];
        auto a=stats.draws.load(),b=stats.fallback.load();
        events.clear();
        CmdDraw(cmd,n,instances,first,base);
        if(use)assert((events==std::vector<VkPipeline>{replacement,nullptr,app}));
        else assert((events==std::vector<VkPipeline>{nullptr}));
        assert(stats.draws==a+use && stats.fallback==b+(!use && tracked));
    }
    void bypass(){expect(false,4,1,0,0,false);}
    ~Fixture(){
        if(pipeline)DestroyPipeline(d,pipeline,nullptr);
        devices.erase(table);
        assert(!pipelines && !modules);
    }
};

static void toggleMatrix(){
    unsetenv("NIER_POST_OPT");
    unsetenv("NIER_CASCADE_FAST");
    assert(post::mode()==11 && cascadeMode()==CascadeMode::c4);
    if(!inputs.empty())for(unsigned i=0;i<std::size(bits);i++){
        Fixture f(i);
        f.init();f.record();f.expect(true);
    }
    for(const char* x:{"","-1","16"," 1","1 ","+1","1x","0x1","4294967296","abc","1.5"}){
        setenv("NIER_POST_OPT",x,1);assert(!post::mode());
    }
    for(unsigned mode=0;mode<16;mode++)for(unsigned c=0;c<4;c++){
        setenv("NIER_POST_OPT",std::to_string(mode).c_str(),1);
        setenv("NIER_CASCADE_FAST",std::to_string(c).c_str(),1);
        assert(post::mode()==(mode&11) && unsigned(cascadeMode())==c);
        if(inputs.empty())continue;
        for(unsigned i=0;i<std::size(bits);i++){
            Fixture f(i);
            assert(f.v->motion->postMode==((mode&11)|post::upsampleBit) && unsigned(f.v->motion->cascadeMode)==c);
            f.init();f.record();
            if(i==3 || (mode&bits[i])){
                assert(pipelines==2);
                f.expect(true);f.expect(false,3);
            }else{
                assert(pipelines==1 && emitted.empty());
                f.bypass();
            }
        }
    }
    std::puts("PASS default cascade=3, post=11, opt-outs, invalid controls and 64 switch combinations");
    if(!inputs.empty())std::puts("PASS all switch combinations on four post shader pairs and original pipeline restoration");
}

static void state(unsigned i){
    Fixture f(i);
    auto fails=[&]{assert(f.v->motion->identify(f.p)==ScreenPass::none);};
    assert(postBit(f.v->motion->identify(f.p))==bits[i]);
    for(auto& code:f.words){code.back()^=1;fails();code.back()^=1;}
    f.ms.rasterizationSamples=VK_SAMPLE_COUNT_8_BIT;fails();f.ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
    f.ms.sampleShadingEnable=1;fails();f.ms.sampleShadingEnable=0;
    f.ms.alphaToCoverageEnable=1;fails();f.ms.alphaToCoverageEnable=0;
    f.mask.blendEnable=1;fails();f.mask.blendEnable=0;
    f.mask.colorWriteMask=0;fails();f.mask.colorWriteMask=15;
    f.blend.logicOpEnable=1;fails();f.blend.logicOpEnable=0;
    f.blend.pAttachments=nullptr;fails();f.blend.pAttachments=&f.mask;
    auto fmt=f.format;f.format=VK_FORMAT_R8G8B8A8_UNORM;fails();f.format=fmt;
    VkAttachmentSampleCountInfoNV count{};
    count.sType=VK_STRUCTURE_TYPE_ATTACHMENT_SAMPLE_COUNT_INFO_NV;
    f.rendering.pNext=&count;fails();f.rendering.pNext=nullptr;
    f.rendering.depthAttachmentFormat=VK_FORMAT_D32_SFLOAT;fails();f.rendering.depthAttachmentFormat={};
    for(auto s:{VK_DYNAMIC_STATE_RASTERIZATION_SAMPLES_EXT,VK_DYNAMIC_STATE_ALPHA_TO_COVERAGE_ENABLE_EXT,
                VK_DYNAMIC_STATE_COLOR_BLEND_ENABLE_EXT,VK_DYNAMIC_STATE_COLOR_WRITE_MASK_EXT}){
        f.states[0]=s;fails();
    }
    f.states[0]=VK_DYNAMIC_STATE_VIEWPORT;
    f.stages[1].pName="other";fails();f.stages[1].pName="main";
    VkSpecializationInfo spec{};spec.mapEntryCount=1;f.stages[1].pSpecializationInfo=&spec;fails();
    f.stages[1].pSpecializationInfo=nullptr;
    if(f.lut){
        f.v->motion->inputs.contour=true;
        assert(f.v->motion->identify(f.p)==ScreenPass::contour);
        f.v->motion->inputs.contour=false;
    }
    reject=true;f.init();reject=false;
    f.record();f.bypass();
    assert(pipelines==1 && f.v->motion->failures==1);
}

static void lifetime(unsigned i){
    Fixture f(i);
    f.init();f.record();f.expect(true);
    f.expect(false,4,2);f.expect(false,4,1,1);f.expect(false,4,1,0,1);
    CmdPushConstants(f.cmd,layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,f.lut?4:8,f.push);f.expect(false);
    CmdPushConstants(f.cmd,layout,VK_SHADER_STAGE_FRAGMENT_BIT,4,4,f.push);f.expect(false);
    CmdPushConstants(f.cmd,nullptr,VK_SHADER_STAGE_FRAGMENT_BIT,0,4,f.push);f.expect(false);
    f.pushSlots();f.expect(true);
    CmdBindDescriptorSets(f.cmd,graphics,nullptr,0,1,&heap,0,nullptr);f.expect(false);
    f.record();
    auto old=f.push[f.lut?1:0];f.push[f.lut?1:0]=10;f.pushSlots();f.expect(false);
    f.push[f.lut?1:0]=old;f.pushSlots();f.expect(true);
    if(f.lut){
        f.tex[1].imageView=aliasView;f.write();f.expect(false);
        f.tex[1].imageView=view;f.tex[1].imageLayout=VK_IMAGE_LAYOUT_GENERAL;f.write();f.expect(false);
        f.tex[1].imageLayout=readOnly;f.write();f.expect(true);
        f.push[3]=8;f.pushSlots();f.expect(false);
        f.push[3]=9;f.pushSlots();f.expect(true); // distinct slots, same handle
        f.slots[3].sampler=other;f.samplerWrite();f.expect(false);
        f.slots[3].sampler=sampler;f.samplerWrite();f.expect(true);
        f.push[3]=7;f.pushSlots();f.expect(true);
    }
    auto save=f.w[0];
    f.w[0].pNext=&f.usage;f.write();f.expect(false);f.w[0]=save;
    f.w[0].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;f.write();f.expect(false);f.w[0]=save;
    f.w[0].descriptorCount=2;f.write();f.expect(false);f.w[0]=save;
    f.w[0].dstArrayElement=1;f.write();f.expect(false);f.w[0]=save;
    f.w[0].pImageInfo=nullptr;f.write();f.expect(false);f.w[0]=save;
    f.tex[0].imageView=nullptr;f.write();f.expect(false);
    f.tex[0].imageView=view;f.tex[0].imageLayout=VK_IMAGE_LAYOUT_UNDEFINED;f.write();f.expect(false);
    f.tex[0].imageLayout=readOnly;f.write();f.expect(true);
    for(auto set:{sources,heap}){
        VkCopyDescriptorSet copy{};copy.dstSet=set;
        UpdateDescriptorSets(f.d,1,&f.heapWrite,1,&copy);f.expect(false);
        f.samplerWrite();f.record();f.expect(true);
        for(auto fn:{UpdateDescriptorSetWithTemplate,UpdateDescriptorSetWithTemplateKHR}){
            fn(f.d,set,nullptr,nullptr);f.expect(false);
            f.samplerWrite();f.record();f.expect(true);
        }
        FreeDescriptorSets(f.d,nullptr,1,&set);f.expect(false);f.samplerWrite();f.record();
    }
    ResetDescriptorPool(f.d,nullptr,0);f.expect(false);f.record();f.expect(true);
    auto own=handle<VkDescriptorPool>(811);
    f.v->motion->owner(sources,own);f.record();
    f.v->motion->clearPool(handle<VkDescriptorPool>(812),false);f.expect(true);
    f.v->motion->clearPool(own,true);f.expect(false);f.record();
    DestroyDescriptorPool(f.d,nullptr,nullptr);f.expect(false);f.record();f.expect(true);
    DestroyImageView(f.d,view,nullptr);f.expect(false);
    auto h=view;CreateImageView(f.d,&f.vi,nullptr,&h);f.expect(false);
    f.write();f.expect(true);
    DestroyImage(f.d,image,nullptr);f.expect(false);
    auto im=image;CreateImage(f.d,&f.ci,nullptr,&im);f.addView();f.expect(false);
    f.write();f.expect(true);
    DestroySampler(f.d,sampler,nullptr);f.expect(false);
    auto sm=sampler;CreateSampler(f.d,&f.si,nullptr,&sm);f.expect(false);
    f.samplerWrite();f.expect(true);
    f.heapWrite.pNext=&f.usage;f.samplerWrite();f.expect(false);
    f.heapWrite.pNext=nullptr;f.samplerWrite();f.record();f.expect(true);
    f.heapWrite.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    f.samplerWrite();f.expect(false);
    f.heapWrite.descriptorType=VK_DESCRIPTOR_TYPE_SAMPLER;
    f.samplerWrite();f.record();f.expect(true);
    f.slots[f.lut?1:0].sampler=nullptr;f.samplerWrite();f.expect(false);
    f.slots[f.lut?1:0].sampler=sampler;f.samplerWrite();f.expect(true);
    // Interleaving must never leak a heap, source or push from one buffer to another.
    std::swap(f.cmd,f.cmd2);
    CmdBindPipeline(f.cmd,graphics,app);f.expect(false);
    f.record();f.expect(true);
    ResetCommandBuffer(f.cmd,0);f.bypass();
    std::swap(f.cmd,f.cmd2);f.expect(true);
    CmdExecuteCommands(f.cmd,0,nullptr);f.bypass();f.record();
    CmdEndRendering(f.cmd);f.bypass();f.record();
    BeginCommandBuffer(f.cmd,nullptr);f.bypass();
    CmdBindPipeline(f.cmd,graphics,app);
    CmdBindDescriptorSets(f.cmd,graphics,layout,0,1,&heap,0,nullptr);
    CmdBindDescriptorSets(f.cmd,graphics,layout,1,1,&sources,0,nullptr);
    f.pushSlots();f.expect(false);
    f.record();f.expect(true);
    CmdBindPipeline(f.cmd,graphics,handle<VkPipeline>(900));f.bypass();
    f.v->report();
}

static void aoGuards(unsigned i){
    auto bad=[&](auto edit){
        Fixture f(i);edit(f);f.init();f.record();f.expect(false);
    };
    bad([](auto& f){f.vi.components.g=VK_COMPONENT_SWIZZLE_R;});
    bad([](auto& f){f.vi.components.a=VK_COMPONENT_SWIZZLE_ZERO;});
    bad([](auto& f){f.vi.components.r=VK_COMPONENT_SWIZZLE_G;});
    bad([](auto& f){f.vi.components.b=VK_COMPONENT_SWIZZLE_R;});
    bad([](auto& f){f.vi.subresourceRange.levelCount=2;});
    bad([](auto& f){f.vi.subresourceRange.baseMipLevel=1;});
    bad([](auto& f){f.vi.subresourceRange.layerCount=2;});
    bad([](auto& f){f.vi.viewType=VK_IMAGE_VIEW_TYPE_2D_ARRAY;});
    bad([](auto& f){f.vi.format=VK_FORMAT_R16_UNORM;});
    bad([](auto& f){f.vi.pNext=&f.rendering;});
    bad([](auto& f){f.usage.usage=VK_IMAGE_USAGE_STORAGE_BIT;});
    bad([](auto& f){f.ci.samples=VK_SAMPLE_COUNT_8_BIT;});
    bad([](auto& f){f.ci.mipLevels=2;});
    bad([](auto& f){f.si.minFilter=VK_FILTER_LINEAR;});
    bad([](auto& f){f.si.magFilter=VK_FILTER_LINEAR;});
    bad([](auto& f){f.si.addressModeU=VK_SAMPLER_ADDRESS_MODE_REPEAT;});
    bad([](auto& f){f.si.addressModeV=VK_SAMPLER_ADDRESS_MODE_REPEAT;});
    bad([](auto& f){f.si.addressModeW=VK_SAMPLER_ADDRESS_MODE_REPEAT;});
    bad([](auto& f){f.si.compareEnable=true;});
    bad([](auto& f){f.si.unnormalizedCoordinates=true;});
    bad([](auto& f){f.si.anisotropyEnable=true;});
    bad([](auto& f){f.si.pNext=&f.usage;});
    bad([](auto& f){f.si.mipLodBias=1;});
    bad([](auto& f){f.si.minLod=1;});
    bad([](auto& f){f.si.mipmapMode=VK_SAMPLER_MIPMAP_MODE_LINEAR;});
    bad([](auto& f){f.w[0].dstBinding=1;});
    Fixture f(i);
    f.vi.components={VK_COMPONENT_SWIZZLE_R,VK_COMPONENT_SWIZZLE_G,VK_COMPONENT_SWIZZLE_B,VK_COMPONENT_SWIZZLE_A};
    f.init();f.record();f.expect(true);
}
static void fused(bool fast,bool reuse,const fs::path& out){
    Fixture f(0);
    auto& m=*f.v->motion;
    m.inputs.contour=m.inputs.supported=true;
    f.init();
    auto h=handle<VkImage>(410);
    auto v=handle<VkImageView>(510);
    f.ci.extent={2560,1440,1};f.ci.format=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    f.vi.format=f.ci.format;f.vi.image=h;
    CreateImage(f.d,&f.ci,nullptr,&h);CreateImageView(f.d,&f.vi,nullptr,&v);
    bool active=fast&&reuse;
    assert(pipelines==2+active);
    Code ref,lut;
    if(active)assert(post::rewrite(f.words[1],1,lut));
    assert(contour::apply(active?lut:f.words[1],ref,fast,active) && ref==emitted);
    save(out/(active?"R50_fused.spv":fast?"R50_fast.spv":"R50_contour.spv"),emitted);
    VkDescriptorImageInfo scene{nullptr,v,readOnly};
    for(unsigned test=0;test<(active?6u:5u);++test){
        CmdBindPipeline(f.cmd,graphics,app);
        VkWriteDescriptorSet w[]={f.w[0],f.w[0],f.w[1]};
        w[0].dstBinding=0;w[0].pImageInfo=&scene;
        f.tex[1].imageView=test==1?aliasView:view;
        f.tex[1].imageLayout=test==2?VK_IMAGE_LAYOUT_GENERAL:readOnly;
        f.push[3]=test==3?8:7;
        f.push[2]=test==4?99:7;
        UpdateDescriptorSets(f.d,3,w,0,nullptr);
        VkDescriptorSet sets[]={heap,sources};
        CmdBindDescriptorSets(f.cmd,graphics,layout,0,2,sets,0,nullptr);
        f.pushSlots();
        if(test==5)DestroyImageView(f.d,v,nullptr);
        CmdDraw(f.cmd,4,1,0,0);
        assert(m.contourDraws==std::min(test+1,4u) && m.fusedDraws==unsigned(active));
    }
}

static void fastPaths(const fs::path& output){
    for(auto key:{"NIER_CONTOUR_FAST","NIER_AO_FAST"}){
        unsetenv(key);assert(post::fastEnabled(key));
        for(auto bad:{""," 1","-1","1 ","1a","2","3","0x1","4294967296"}){
            setenv(key,bad,1);assert(!post::fastEnabled(key));
        }
        unsetenv(key);
    }
    fused(true,true,output);
    for(unsigned mode=0;mode<16;mode++)for(unsigned i=0;i<4;++i){
        setenv("NIER_POST_OPT",std::to_string(mode).c_str(),1);
        setenv("NIER_AO_FAST",i&1?"1":"0",1);
        setenv("NIER_CONTOUR_FAST",i&2?"1":"0",1);
        for(unsigned pass:{2u,3u}){
            Fixture f(pass);
            auto& m=*f.v->motion;
            assert(m.aoFast==bool(i&1) && m.contourFast==bool(i&2));
            assert(!m.inputs.contour);
            bool active=pass==2?bool(mode&8):bool(i&1);
            f.init();f.record();
            if(active)f.expect(true);
            else {assert(pipelines==1 && emitted.empty());f.bypass();}
        }
        fused(i&2,mode&1,output);
    }
    puts("PASS 64 post, AO and contour combinations, fusion, fallback and opt-outs");
}

int main(int argc,char** argv){
    unsetenv("NIER_CONTOUR_FAST");
    unsetenv("NIER_AO_FAST");
    if(argc>1)inputs=argv[1];
    toggleMatrix();
    if(inputs.empty())return 0;
    unsetenv("NIER_POST_OPT");
    setenv("NIER_CASCADE_FAST","1",1);
    for(unsigned i=0;i<std::size(bits);++i){
        state(i);lifetime(i);
        if(i)aoGuards(i);
        std::printf("PASS %s pipeline, descriptor, push, lifetime and draw guards\n",postNames[i]);
    }
    for(auto mode:{"","0","1","01"}){
        if(*mode)setenv("NIER_FSR_OPTS",mode,1);else unsetenv("NIER_FSR_OPTS");
        for(unsigned pass:{1u,2u,3u}){
            Fixture f(pass);
            f.rendering.depthAttachmentFormat=f.rendering.stencilAttachmentFormat=VK_FORMAT_D24_UNORM_S8_UINT;
            auto got=f.v->motion->identify(f.p);
            assert(got==((!*mode || !strcmp(mode,"1")) && pass==3?ScreenPass::upsample:ScreenPass::none));
            f.ms.rasterizationSamples=VK_SAMPLE_COUNT_8_BIT;
            assert(f.v->motion->identify(f.p)==ScreenPass::none);
        }
    }
    unsetenv("NIER_FSR_OPTS");
    if(argc==3)fastPaths(argv[2]);
}
