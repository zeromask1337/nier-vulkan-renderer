// CPU recorder for the pinned x64 DXVK cascade path. No Vulkan loader.
#include "../src/layer.cpp"
#include <cassert>
#include <cstdio>
#include <thread>
using namespace nvr;
template<class T> static T h(uintptr_t x){return reinterpret_cast<T>(x);}
static const auto app=h<VkPipeline>(1),base=h<VkPipeline>(2),safe=h<VkPipeline>(3),
    fast=h<VkPipeline>(4),projector=h<VkPipeline>(5);
static const auto graphics=h<VkCommandBuffer>(10),other=h<VkCommandBuffer>(11),upload=h<VkCommandBuffer>(12);
static const auto layout=h<VkPipelineLayout>(20);
static const auto heap=h<VkDescriptorSet>(21),images=h<VkDescriptorSet>(22),uniforms=h<VkDescriptorSet>(23);
static const auto samplerPool=h<VkDescriptorPool>(24);
static const auto stage=h<VkBuffer>(30),vertex=h<VkBuffer>(2793);
static const auto mapping=h<VkDeviceMemory>(32),local=h<VkDeviceMemory>(33);
static const auto nearest=h<VkSampler>(503),compare=h<VkSampler>(505);
static int livePipelines=0,modules=0;
static bool failFast=false;
static VkResult VKAPI_CALL module(VkDevice,const VkShaderModuleCreateInfo* p,const VkAllocationCallbacks*,VkShaderModule* out){
    if(p->pCode==shaders::cascade_fast || p->pCode==shaders::cascade_c4)
        assert((p->pCode==shaders::cascade_c4)==(cascadeMode()==CascadeMode::c4));
    if(p->pCode==shaders::motion || p->pCode==shaders::motion_discard){
        const auto value=std::getenv("NIER_MOTION_DISCARD");
        assert((p->pCode==shaders::motion_discard)==bool(!value || !strcmp(value,"1")));
        ++modules;*out=reinterpret_cast<VkShaderModule>(base);return VK_SUCCESS;
    }
    VkPipeline id=p->pCode==shaders::cascade?base:p->pCode==shaders::cascade_safe9?safe:
        (p->pCode==shaders::cascade_fast || p->pCode==shaders::cascade_c4)?fast:p->pCode==shaders::cascade_projected?projector:nullptr;
    assert(id && p->codeSize);
    if(failFast && id==fast)return VK_ERROR_OUT_OF_HOST_MEMORY;
    ++modules;
    *out=reinterpret_cast<VkShaderModule>(id);
    return VK_SUCCESS;
}
static void VKAPI_CALL release(VkDevice,VkShaderModule,const VkAllocationCallbacks*){--modules;}
static VkResult VKAPI_CALL create(VkDevice,VkPipelineCache,uint32_t n,const VkGraphicsPipelineCreateInfo* p,
        const VkAllocationCallbacks*,VkPipeline* out){
    assert(n==1 && p->stageCount==2 && !p->pStages[1].pNext && p->layout==layout);
    *out=reinterpret_cast<VkPipeline>(p->pStages[1].module);
    assert(*out==projector || p->pMultisampleState->rasterizationSamples==VK_SAMPLE_COUNT_1_BIT);
    ++livePipelines;
    return VK_SUCCESS;
}
static void VKAPI_CALL destroy(VkDevice,VkPipeline,const VkAllocationCallbacks*){--livePipelines;}
struct Fixture {
    Motion m{nullptr,{create,destroy,module,release,nullptr,nullptr}};
    VkPipelineShaderStageCreateInfo stages[2]{};
    VkVertexInputBindingDescription binding[2]={{0,0,VK_VERTEX_INPUT_RATE_VERTEX},{1,0,VK_VERTEX_INPUT_RATE_VERTEX}};
    VkVertexInputAttributeDescription attr[2]={{0,0,VK_FORMAT_R32G32B32_SFLOAT,0},{1,1,VK_FORMAT_R32G32_SFLOAT,0}};
    VkPipelineVertexInputStateCreateInfo vi{};
    VkPipelineMultisampleStateCreateInfo ms{};
    VkDynamicState states[2]={VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT,VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE};
    VkPipelineDynamicStateCreateInfo dynamic{};
    VkPipelineRenderingCreateInfo formats{};
    VkGraphicsPipelineCreateInfo model{};
    VkImageCreateInfo ci[3]{};
    VkImageViewCreateInfo view[3]{};
    VkImageViewUsageCreateInfo usage[3]{};
    VkSamplerCreateInfo point{},test{};
    VkRenderingAttachmentInfo color{};
    VkRenderingInfo rendering{};
    VkViewport vp{0,1440,2560,-1440,0,1};
    VkDescriptorImageInfo infos[2]{};
    VkWriteDescriptorSet writes[6]{};
    uint16_t push[2]={6,8};
    VkBuffer buffers[2]={vertex,vertex};
    VkDeviceSize offsets[2]={7951616,7952128},sizes[2]={48,32},strides[2]={12,8};
    float data[20]={-1,0,0, 0,0,0, -1,-1,0, 0,-1,0, 0,0, 1,0, 0,1, 1,1};
    Fixture(){
        vi.vertexBindingDescriptionCount=vi.vertexAttributeDescriptionCount=2;
        vi.pVertexBindingDescriptions=binding;vi.pVertexAttributeDescriptions=attr;
        ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;ms.sampleShadingEnable=VK_TRUE;ms.minSampleShading=1;
        dynamic.pDynamicStates=states;dynamic.dynamicStateCount=2;
        formats.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        formats.colorAttachmentCount=1;formats.pColorAttachmentFormats=&ci[2].format;
        model.stageCount=2;model.pStages=stages;model.layout=layout;model.pNext=&formats;
        model.pVertexInputState=&vi;model.pDynamicState=&dynamic;model.pMultisampleState=&ms;
        for(unsigned i=0;i<3;++i){
            auto& p=ci[i];
            p.imageType=VK_IMAGE_TYPE_2D;p.extent=i==1?VkExtent3D{2048,2048,1}:VkExtent3D{2560,1440,1};
            p.mipLevels=p.arrayLayers=1;p.samples=VK_SAMPLE_COUNT_1_BIT;
            p.format=i==0?VK_FORMAT_R32_SFLOAT:i==1?VK_FORMAT_D32_SFLOAT:VK_FORMAT_R8G8B8A8_UNORM;
            p.flags=i==2?VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT:0;
            p.usage=i==1?39:23;
            usage[i].sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO;
            usage[i].usage=i==2?VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT:VK_IMAGE_USAGE_SAMPLED_BIT;
            view[i].pNext=&usage[i];view[i].image=h<VkImage>(40+i);
            view[i].viewType=VK_IMAGE_VIEW_TYPE_2D;view[i].format=p.format;
            view[i].subresourceRange.aspectMask=i==1?VK_IMAGE_ASPECT_DEPTH_BIT:VK_IMAGE_ASPECT_COLOR_BIT;
            view[i].subresourceRange.levelCount=view[i].subresourceRange.layerCount=1;
        }
        for(unsigned i=0;i<6;++i){
            auto& w=writes[i];
            w.dstSet=i<2?images:uniforms;w.dstBinding=i<2?i:i-2;w.descriptorCount=1;
            w.descriptorType=i<2?VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE:VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            if(i<2){infos[i].imageView=h<VkImageView>(50+i);w.pImageInfo=&infos[i];}
        }
        color.imageView=h<VkImageView>(52);
        rendering.pColorAttachments=&color;rendering.colorAttachmentCount=rendering.layerCount=1;
        rendering.renderArea.extent={2560,1440};
        point.addressModeU=point.addressModeV=point.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        point.maxLod=15.99609375f;
        test=point;test.magFilter=test.minFilter=VK_FILTER_LINEAR;test.mipmapMode=VK_SAMPLER_MIPMAP_MODE_LINEAR;
        test.compareEnable=true;test.compareOp=VK_COMPARE_OP_GREATER;
    }
    void submit(){
        VkCommandBufferSubmitInfo command{};command.commandBuffer=upload;
        VkSubmitInfo2 info{};info.commandBufferInfoCount=1;info.pCommandBufferInfos=&command;
        m.cascade.strip.submit(1,&info,false);
        m.cascade.strip.submit(1,&info,true);
    }
    void init(ScreenPass pass=ScreenPass::cascade,bool send=true){
        // Resources and the global heap predate pipeline creation.
        auto& strip=m.cascade.strip;
        strip.bind(stage,mapping,0);strip.bind(vertex,local,0);
        strip.map(mapping,0,sizeof(data),data);
        for(unsigned i=0;i<2;++i){
            VkBufferCopy2 r{};r.srcOffset=i?48:0;r.dstOffset=offsets[i];r.size=sizes[i];
            VkCopyBufferInfo2 op{};op.regionCount=1;op.pRegions=&r;op.srcBuffer=stage;op.dstBuffer=vertex;
            strip.copy(upload,op);
        }
        if(send)submit();
        for(unsigned i=0;i<3;++i){
            m.cascade.image(view[i].image,ci[i]);m.cascade.view(h<VkImageView>(50+i),view[i]);
        }
        m.sampler(nearest,point);m.sampler(compare,test);
        VkDescriptorPoolSize ps{VK_DESCRIPTOR_TYPE_SAMPLER,32};
        VkDescriptorPoolCreateInfo pool{};pool.pPoolSizes=&ps;pool.poolSizeCount=1;
        m.pool(samplerPool,pool);
        VkDescriptorImageInfo slots[3]{};
        slots[0].sampler=nearest;slots[2].sampler=compare;
        VkWriteDescriptorSet w{};w.dstSet=heap;w.dstArrayElement=6;
        w.descriptorType=VK_DESCRIPTOR_TYPE_SAMPLER;w.descriptorCount=3;w.pImageInfo=slots;
        m.write(1,&w,0,nullptr);
        m.prepare(app,pass,model);
    }
    void start(VkCommandBuffer cmd=graphics){
        m.recording(cmd);m.rendering(cmd,rendering);
        m.vertices(cmd,CascadeStrip::streams(0,2,buffers,offsets,sizes,strides));
        m.bind(cmd,app);m.sets(cmd,layout,0,1,&heap);
        m.write(6,writes,0,nullptr);
    }
    void finish(VkCommandBuffer cmd=graphics){
        const VkDescriptorSet sets[]={images,uniforms};
        m.sets(cmd,layout,1,2,sets);m.viewport(cmd,1,&vp);m.constants(cmd,layout,0,4,push);
    }
    void record(){init();start();finish();}
    void expect(VkPipeline wanted,CascadeMiss reason=CascadeMiss::none,VkCommandBuffer cmd=graphics,bool draw=true){
        auto before=m.cascadeMiss[unsigned(reason)].load();
        auto result=m.select(cmd,draw);
        assert(result.native==wanted && !result.small);
        if(wanted)assert(result.original==app);
        if(reason!=CascadeMiss::none)assert(m.cascadeMiss[unsigned(reason)]==before+1);
    }
};
static void modes(){
    for(const char* setting:{"","0","2","1","3","12","invalid"}){
        if(!*setting)unsetenv("NIER_CASCADE_FAST");else setenv("NIER_CASCADE_FAST",setting,1);
        Fixture f;f.record();
        assert((f.m.cascadeMode==CascadeMode::c4)==(!*setting || !strcmp(setting,"3")));
        auto expected=!strcmp(setting,"0")?base:!strcmp(setting,"2")?safe:fast;
        f.expect(expected);
        assert(f.m.cascadeFastDraws==(expected==fast) && f.m.cascadeSafe9Draws==(expected==safe));
        assert(f.m.cascadeBaseDraws==(expected==base) && !f.m.cascadeFastFallback);
        f.m.release(compare);f.expect(nullptr,CascadeMiss::test);
        assert(f.m.shadowFallback==1 && f.m.shadowDraws==1);
        f.m.forget(app);f.expect(nullptr);
        assert(!modules && !livePipelines);
    }
    setenv("NIER_CASCADE_FAST","1",1);
    {
        Fixture f;f.ms.rasterizationSamples=VK_SAMPLE_COUNT_8_BIT;
        f.init(ScreenPass::projectors);f.start();f.finish();f.expect(projector);
        assert(f.m.projectorDraws==1 && !f.m.cascadeFastDraws && livePipelines==1);
    }
    {
        Fixture f;failFast=true;f.record();failFast=false;f.expect(safe,CascadeMiss::pipeline);
        assert(f.m.failures==1 && f.m.cascadeFastFallback==1 && livePipelines==1);
    }
}
static void guards(){
    using M=CascadeMiss;
    auto bad=[](M reason,auto change){
        Fixture f;change(f);f.record();f.expect(reason==M::test?nullptr:safe,reason);
        assert(f.m.cascadeFastFallback==1 && !f.m.cascadeFastDraws);
    };
    for(unsigned size:{1024,4096})bad(M::atlas,[=](Fixture& f){f.ci[1].extent={size,size,1};});
    bad(M::depth,[](Fixture& f){f.ci[0].extent={1280,720,1};});
    bad(M::target,[](Fixture& f){f.ci[2].extent.width=1280;});
    for(unsigned i=0;i<3;i++){
        const auto m=i==0?M::depth:i==1?M::atlas:M::target;
        bad(m,[i](Fixture& f){f.ci[i].imageType=VK_IMAGE_TYPE_3D;});
        bad(m,[i](Fixture& f){f.ci[i].extent.depth=2;});
        bad(m,[i](Fixture& f){f.ci[i].samples=VK_SAMPLE_COUNT_8_BIT;});
        bad(m,[i](Fixture& f){f.ci[i].format=VK_FORMAT_R8_UNORM;});
        bad(m,[i](Fixture& f){f.ci[i].usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT;});
        bad(m,[i](Fixture& f){f.ci[i].arrayLayers=2;});
        bad(m,[i](Fixture& f){f.ci[i].mipLevels=2;});
        bad(m,[i](Fixture& f){f.view[i].format=VK_FORMAT_R32_UINT;});
        bad(m,[i](Fixture& f){f.view[i].viewType=VK_IMAGE_VIEW_TYPE_2D_ARRAY;});
        bad(m,[i](Fixture& f){f.view[i].components.r=VK_COMPONENT_SWIZZLE_G;});
        bad(m,[i](Fixture& f){f.view[i].subresourceRange.baseMipLevel=1;});
        bad(m,[i](Fixture& f){f.view[i].subresourceRange.levelCount=2;});
        bad(m,[i](Fixture& f){f.view[i].subresourceRange.baseArrayLayer=1;});
        bad(m,[i](Fixture& f){f.view[i].subresourceRange.layerCount=2;});
        bad(m,[i](Fixture& f){f.view[i].subresourceRange.aspectMask=VK_IMAGE_ASPECT_STENCIL_BIT;});
        bad(m,[i](Fixture& f){f.usage[i].usage=VK_IMAGE_USAGE_STORAGE_BIT;});
    }
    bad(M::target,[](Fixture& f){f.rendering.renderArea.offset.x=2;});
    bad(M::target,[](Fixture& f){f.rendering.renderArea.extent.height=720;});
    bad(M::target,[](Fixture& f){f.rendering.layerCount=2;});
    bad(M::target,[](Fixture& f){f.rendering.colorAttachmentCount=2;});
    bad(M::target,[](Fixture& f){f.color.resolveMode=VK_RESOLVE_MODE_AVERAGE_BIT;});
    bad(M::viewport,[](Fixture& f){f.vp.x=1;});
    bad(M::viewport,[](Fixture& f){f.vp.width=1280;});
    bad(M::viewport,[](Fixture& f){f.vp.y=0;f.vp.height=1440;});
    bad(M::viewport,[](Fixture& f){f.vp.y-=1;});
    bad(M::point,[](Fixture& f){f.point.magFilter=f.point.minFilter=VK_FILTER_LINEAR;});
    bad(M::point,[](Fixture& f){f.point.compareEnable=true;});
    bad(M::point,[](Fixture& f){f.push[0]=7;});
    bad(M::test,[](Fixture& f){f.push[1]=7;});
    bad(M::test,[](Fixture& f){f.test.compareOp=VK_COMPARE_OP_GREATER_OR_EQUAL;});
    bad(M::test,[](Fixture& f){f.test.compareEnable=false;});
    bad(M::test,[](Fixture& f){f.test.minFilter=VK_FILTER_NEAREST;});
    for(auto m:{M::point,M::test}){
        auto sampler=[m](Fixture& f)->auto&{return m==M::point?f.point:f.test;};
        bad(m,[&](Fixture& f){sampler(f).addressModeU=VK_SAMPLER_ADDRESS_MODE_REPEAT;});
        bad(m,[&](Fixture& f){sampler(f).addressModeV=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;});
        bad(m,[&](Fixture& f){sampler(f).anisotropyEnable=true;});
        bad(m,[&](Fixture& f){sampler(f).unnormalizedCoordinates=true;});
        bad(m,[&](Fixture& f){sampler(f).minLod=1;});
        bad(m,[&](Fixture& f){sampler(f).mipLodBias=-1;});
        bad(m,[&](Fixture& f){sampler(f).pNext=&f.usage[0];});
    }
    bad(M::pipeline,[](Fixture& f){f.attr[0].format=VK_FORMAT_R32G32B32A32_SFLOAT;});
    bad(M::pipeline,[](Fixture& f){f.attr[1].offset=8;});
    bad(M::pipeline,[](Fixture& f){f.dynamic.dynamicStateCount=1;});
    bad(M::streams,[](Fixture& f){f.strides[1]=16;});
    bad(M::vertices,[](Fixture& f){f.buffers[1]=stage;});
    for(unsigned i=0;i<20;++i)bad(M::vertices,[i](Fixture& f){f.data[i]+=0.125f;});
    {
        Fixture f;
        f.view[1].components={VK_COMPONENT_SWIZZLE_R,VK_COMPONENT_SWIZZLE_G,VK_COMPONENT_SWIZZLE_B,VK_COMPONENT_SWIZZLE_A};
        std::swap(f.writes[0],f.writes[4]);f.record();f.expect(fast);
        f.m.viewport(graphics,2,&f.vp);f.expect(safe,M::viewport);
        f.m.viewport(graphics,1,&f.vp);f.expect(fast);
        f.expect(nullptr,M::draw,graphics,false);
        f.m.constants(graphics,layout,2,2,f.push);f.expect(nullptr,M::test);
        f.finish();f.expect(fast);
        f.m.sets(graphics,h<VkPipelineLayout>(99),0,1,&heap);f.expect(nullptr,M::test);
    }
}
static void lifetime(){
    using M=CascadeMiss;
    {
        Fixture f;f.init();f.start();
        f.m.cascade.freeView(f.infos[1].imageView);f.m.cascade.view(f.infos[1].imageView,f.view[1]);
        f.finish();f.expect(safe,M::atlas);
        f.m.write(1,f.writes+1,0,nullptr);f.expect(fast);
        f.m.cascade.freeImage(f.view[0].image);f.expect(safe,M::depth);
        f.m.cascade.image(f.view[0].image,f.ci[0]);f.m.cascade.view(f.infos[0].imageView,f.view[0]);
        f.expect(safe,M::depth);
        f.m.write(1,f.writes,0,nullptr);f.expect(fast);
        f.m.cascade.freeView(f.color.imageView);f.expect(safe,M::target);
    }
    {
        Fixture f;f.record();f.expect(fast);
        VkCopyDescriptorSet c{};c.dstSet=images;
        f.m.write(6,f.writes,1,&c);f.expect(safe,M::descriptors);
        f.m.write(1,f.writes,0,nullptr);f.m.write(1,f.writes+1,0,nullptr);
        f.finish();f.expect(fast);
        auto wrong=f.writes[0];wrong.pImageInfo=&f.infos[1];
        f.m.write(1,&wrong,0,nullptr);f.expect(safe,M::depth);
        f.m.write(6,f.writes,0,nullptr);f.expect(fast);
        wrong.descriptorCount=2;f.m.write(1,&wrong,0,nullptr);f.expect(safe,M::descriptors);
        f.m.write(6,f.writes,0,nullptr);f.expect(fast);
        f.m.invalidateSets(1,&images);f.expect(safe,M::descriptors);
        f.start();f.finish();f.expect(fast);
        f.m.clearPool(h<VkDescriptorPool>(90),false);f.expect(safe,M::descriptors);
        f.start();f.finish();f.expect(fast);
        c.dstSet=heap;f.m.write(0,nullptr,1,&c);f.expect(nullptr,M::test);
    }
    {
        Fixture f;f.record();f.m.clearPool(samplerPool,true);f.expect(nullptr,M::test);
    }
    {
        Fixture f;f.record();f.m.release(nearest);f.expect(safe,M::point);
        f.m.sampler(nearest,f.point);f.expect(safe,M::point);
        f.m.reset(graphics);f.expect(nullptr);
        f.m.bind(graphics,app);f.m.sets(graphics,layout,0,1,&heap);f.finish();f.expect(safe,M::target);
        f.m.recording(graphics);f.expect(nullptr);
    }
    {
        Fixture f;f.init(ScreenPass::cascade,false);f.start();f.finish();f.expect(safe,M::vertices);
        f.submit();f.expect(fast);
        auto& strip=f.m.cascade.strip;
        strip.discard(vertex,f.offsets[0]+48,32);f.expect(fast);
        strip.discard(vertex,f.offsets[1]-1,2);f.expect(safe,M::vertices);
        strip.destroy(vertex);strip.bind(vertex,local,0);f.expect(safe,M::vertices);
    }
    {
        Fixture f;f.init(ScreenPass::cascade,false);f.m.recording(upload);f.submit();
        f.start();f.finish();f.expect(safe,M::vertices);
    }
    {
        Fixture f;f.init(ScreenPass::cascade,false);f.data[12]=0.5f;f.submit();
        f.start();f.finish();f.expect(safe,M::vertices);
    }
    {
        Fixture f;f.init(ScreenPass::cascade,false);
        f.m.cascade.strip.map(mapping,0,sizeof(f.data)-1,f.data);f.submit();
        f.start();f.finish();f.expect(safe,M::vertices);
    }
    {
        Fixture f;f.init(ScreenPass::cascade,false);f.m.cascade.strip.unmap(mapping);f.submit();
        f.start();f.finish();f.expect(safe,M::vertices);
    }
    {
        Fixture f;f.record();
        f.m.recording(other);f.m.rendering(other,f.rendering);
        f.m.bind(other,app);f.m.sets(other,layout,0,1,&heap);f.finish(other);
        f.expect(safe,M::streams,other);f.expect(fast);
        std::thread second([&]{
            for(unsigned i=0;i<1000;++i){
                f.m.viewport(other,0,nullptr);f.m.write(4,f.writes+2,0,nullptr);
                assert(f.m.select(other).native==safe);
            }
            f.m.reset(other);
        });
        for(unsigned i=0;i<1000;++i)assert(f.m.select(graphics).native==fast);
        second.join();f.expect(fast);
        assert(f.m.cascadeFastDraws==1002 && f.m.cascadeSafe9Draws==1001 && f.m.cascadeFastFallback==1001);
    }
}
// Exercise the real intercepts with a fake dispatch table. The two slices
// share DXVK's 128 MiB global buffer and need no device backing in this test.
static void transfers(){
    using W=CascadeStrip::Wipe;
    constexpr VkDeviceSize capacity=128ull<<20,bindOffset=4096,srcOffset=256;
    Fixture f;
    const auto pos=f.offsets[0],tex=f.offsets[1];
    const auto dst=h<VkBuffer>(2794);
    const auto second=h<VkDeviceMemory>(34);
    void* table=&f;
    void* unrelated=&f;
    auto d=reinterpret_cast<VkDevice>(&table);
    auto cmd=reinterpret_cast<VkCommandBuffer>(&table);
    auto q=reinterpret_cast<VkQueue>(&table);
    auto& v=devices[table]=std::make_unique<Device>();
    Dispatch api{create,destroy,module,release,nullptr,nullptr};
    v->backend=std::make_unique<Renderer>(d,api);
    v->motion=std::make_unique<Motion>(d,api);
    auto& s=v->motion->cascade.strip;
    auto wiped=[&](W w){return s.wiped[unsigned(w)].load();};
    v->BindBufferMemory=[](VkDevice,VkBuffer,VkDeviceMemory,VkDeviceSize){return VK_SUCCESS;};
    v->BindBufferMemory2=[](VkDevice,uint32_t,const VkBindBufferMemoryInfo*){return VK_SUCCESS;};
    v->MapMemory=[](VkDevice,VkDeviceMemory,VkDeviceSize,VkDeviceSize,VkMemoryMapFlags,void**){return VK_SUCCESS;};
    v->UnmapMemory=[](VkDevice,VkDeviceMemory){};
    v->DestroyBuffer=[](VkDevice,VkBuffer,const VkAllocationCallbacks*){};
    v->CreateImage=[](VkDevice,const VkImageCreateInfo*,const VkAllocationCallbacks*,VkImage*){return VK_SUCCESS;};
    v->DestroyImage=[](VkDevice,VkImage,const VkAllocationCallbacks*){};
    v->CmdCopyBuffer2=v->CmdCopyBuffer2KHR=[](VkCommandBuffer,const VkCopyBufferInfo2*){};
    v->CmdCopyBuffer=[](VkCommandBuffer,VkBuffer,VkBuffer,uint32_t,const VkBufferCopy*){};
    v->CmdCopyQueryPoolResults=[](VkCommandBuffer,VkQueryPool,uint32_t,uint32_t,VkBuffer,VkDeviceSize,
                                  VkDeviceSize,VkQueryResultFlags){};
    v->CmdCopyImageToBuffer2=v->CmdCopyImageToBuffer2KHR=[](VkCommandBuffer,const VkCopyImageToBufferInfo2*){};
    v->CmdCopyImageToBuffer=[](VkCommandBuffer,VkImage,VkImageLayout,VkBuffer,uint32_t,const VkBufferImageCopy*){};
    v->CmdFillBuffer=[](VkCommandBuffer,VkBuffer,VkDeviceSize,VkDeviceSize,uint32_t){};
    v->CmdUpdateBuffer=[](VkCommandBuffer,VkBuffer,VkDeviceSize,VkDeviceSize,const void*){};
    v->ResetCommandBuffer=[](VkCommandBuffer,VkCommandBufferResetFlags){return VK_SUCCESS;};
    v->QueueSubmit2=v->QueueSubmit2KHR=[](VkQueue,uint32_t,const VkSubmitInfo2*,VkFence fence){
        return fence?VK_ERROR_OUT_OF_HOST_MEMORY:VK_SUCCESS;
    };
    VkCommandBufferSubmitInfo command{};
    VkSubmitInfo2 info{};info.commandBufferInfoCount=1;info.pCommandBufferInfos=&command;
    auto submit=[&](bool success=true,bool included=true){
        command.commandBuffer=included?cmd:reinterpret_cast<VkCommandBuffer>(&unrelated);
        auto result=QueueSubmit2(q,1,&info,success?nullptr:h<VkFence>(1));
        assert(result==(success?VK_SUCCESS:VK_ERROR_OUT_OF_HOST_MEMORY));
    };
    assert(BindBufferMemory(d,vertex,local,bindOffset)==VK_SUCCESS);
    assert(BindBufferMemory(d,dst,second,0)==VK_SUCCESS);
    VkBindBufferMemoryInfo binding{};
    binding.buffer=stage;binding.memory=mapping;binding.memoryOffset=srcOffset;
    assert(BindBufferMemory2(d,1,&binding)==VK_SUCCESS);
    std::array<char,96> bytes{};
    std::memcpy(bytes.data(),f.data,sizeof(f.data));
    void* ptr=bytes.data();
    assert(MapMemory(d,mapping,2*srcOffset,bytes.size(),0,&ptr)==VK_SUCCESS);
    VkBufferCopy2 r[3]{};
    r[0].srcOffset=srcOffset;r[0].dstOffset=pos;r[0].size=48;
    r[1].srcOffset=srcOffset+80;r[1].dstOffset=capacity-16;r[1].size=16;
    r[2].srcOffset=srcOffset+48;r[2].dstOffset=tex;r[2].size=32;
    VkCopyBufferInfo2 op{};op.srcBuffer=stage;op.dstBuffer=vertex;op.regionCount=3;op.pRegions=r;
    CascadeStrip::Streams original={{{vertex,pos},{vertex,tex}}};
    auto valid=[&]{return s.verified(original);};
    auto reload=[&]{CmdCopyBuffer2(cmd,&op);submit();assert(valid());};
    CmdCopyBuffer2(cmd,&op);
    assert(s.waiting() && !valid());
    submit(true,false);submit(false);
    assert(!valid() && s.waiting() && !s.uploadsOk);
    submit();
    assert(valid() && !s.waiting() && s.uploadsOk==2);
    puts("PASS three-region CmdCopyBuffer2, offset bind/map, unrelated and failed QueueSubmit2");

    auto pool=h<VkQueryPool>(1);
    auto query=[&](VkDeviceSize offset,uint32_t n,VkDeviceSize stride,VkQueryResultFlags flags){
        CmdCopyQueryPoolResults(cmd,pool,0,n,vertex,offset,stride,flags);
    };
    constexpr auto flags=VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT;
    query(pos,0,16,flags);
    query(pos-80,3,32,flags); // exactly adjacent
    query(tex+32,1,8,VK_QUERY_RESULT_64_BIT);
    for(unsigned i=0;i<3600;++i){
        query(capacity-16+8*(i&1),1,8,VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT);
        assert(valid());
    }
    assert(!wiped(W::query));
    query(pos-72,3,32,flags); // only the final availability word overlaps
    assert(!valid() && wiped(W::query)==1);
    reload();
    query(tex-4,1,4,0);assert(valid());
    query(tex,1,4,0);assert(!valid() && wiped(W::query)==2);
    puts("PASS 3600 unrelated query writes, zero count, stride, 32/64-bit and availability boundaries");

    reload();
    auto sourceImage=h<VkImage>(240);
    VkImageCreateInfo ci{};
    ci.format=VK_FORMAT_R8G8B8A8_UNORM;ci.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    assert(CreateImage(d,&ci,nullptr,&sourceImage)==VK_SUCCESS);
    VkBufferImageCopy2 imageRegions[2]{};
    for(auto& image:imageRegions){
        image.imageSubresource.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
        image.imageExtent={2,2,1};image.imageSubresource.layerCount=2;
        image.bufferRowLength=8;image.bufferImageHeight=4;
    }
    imageRegions[0].bufferOffset=capacity-8192;
    imageRegions[1].bufferOffset=pos-168; // ((4+1)*8+2)*4 bytes, exactly adjacent
    VkCopyImageToBufferInfo2 imageOp{};imageOp.srcImage=sourceImage;
    imageOp.dstBuffer=vertex;imageOp.regionCount=2;imageOp.pRegions=imageRegions;
    CmdCopyImageToBuffer2(cmd,&imageOp);assert(valid() && !wiped(W::img2buf));
    imageRegions[1].bufferOffset=pos-164; // second layer of a 4-byte format
    CmdCopyImageToBuffer2KHR(cmd,&imageOp);assert(!valid() && wiped(W::img2buf)==1);
    reload();
    DestroyImage(d,sourceImage,nullptr);
    ci.format=VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    assert(CreateImage(d,&ci,nullptr,&sourceImage)==VK_SUCCESS);
    VkBufferImageCopy image{};
    image.imageSubresource.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
    image.imageExtent={5,4,1};image.imageSubresource.layerCount=1;image.bufferOffset=pos-16;
    CmdCopyImageToBuffer(cmd,sourceImage,VK_IMAGE_LAYOUT_GENERAL,vertex,1,&image);assert(valid());
    image.bufferOffset=tex-8;
    CmdCopyImageToBuffer(cmd,sourceImage,VK_IMAGE_LAYOUT_GENERAL,vertex,1,&image);assert(!valid());
    DestroyImage(d,sourceImage,nullptr);reload();
    image.imageExtent={1,1,1};image.bufferOffset=tex+32;
    CmdCopyImageToBuffer(cmd,sourceImage,VK_IMAGE_LAYOUT_GENERAL,vertex,1,&image);assert(valid());
    image.bufferOffset=tex-24;
    CmdCopyImageToBuffer(cmd,sourceImage,VK_IMAGE_LAYOUT_GENERAL,vertex,1,&image);
    assert(!valid() && wiped(W::img2buf)==3);
    puts("PASS core/KHR and legacy image copies, row/layer pitch, BC1 edges and untracked formats");

    VkBufferCopy old[2]={{srcOffset,pos,48},{srcOffset+48,tex,32}};
    CmdCopyBuffer(cmd,stage,vertex,2,old);assert(!valid());submit();assert(valid());
    constexpr VkDeviceSize start=4ull<<20,delta=16ull<<20;
    VkBufferCopy2 chunk{};chunk.srcOffset=start;chunk.dstOffset=start+delta;chunk.size=8ull<<20;
    VkCopyBufferInfo2 move{};move.srcBuffer=vertex;move.dstBuffer=dst;move.regionCount=1;move.pRegions=&chunk;
    CascadeStrip::Streams moved={{{dst,pos+delta},{dst,tex+delta}}};
    auto relocate=[&]{CmdCopyBuffer2(cmd,&move);assert(!s.verified(moved) && s.waiting());};
    relocate();submit(false);assert(!s.verified(moved) && !s.propagated);
    assert(QueueSubmit2KHR(q,1,&info,nullptr)==VK_SUCCESS);
    assert(s.verified(moved) && valid() && s.propagated==2);
    CmdFillBuffer(cmd,vertex,pos,4,0);
    assert(!valid() && s.verified(moved) && wiped(W::fill)==1);
    reload();
    relocate();CmdFillBuffer(cmd,vertex,pos+48,4,0);submit();
    assert(s.verified(moved) && s.propagated==4);
    relocate();CmdFillBuffer(cmd,vertex,pos+44,4,0);submit();
    assert(!s.verified(moved) && !valid() && s.propagated==5);
    // The unaffected UV still moved. Restore only position by an exact-size copy.
    reload();
    VkBufferCopy exact{pos,pos+delta,48};
    CmdCopyBuffer(cmd,vertex,dst,1,&exact);submit();
    assert(s.verified(moved) && s.propagated==6);
    relocate();CmdUpdateBuffer(cmd,dst,tex+delta,4,bytes.data());submit();
    assert(!s.verified(moved) && s.propagated==7 && wiped(W::update)==1);
    relocate();assert(ResetCommandBuffer(cmd,0)==VK_SUCCESS);submit();
    assert(!s.verified(moved) && !s.waiting() && s.propagated==7);
    CmdCopyBuffer2KHR(cmd,&op);CmdCopyBuffer2(cmd,&move);submit();
    assert(valid() && !s.verified(moved) && s.propagated==7); // no pending-to-pending propagation
    chunk.srcOffset=pos+4;chunk.dstOffset=pos+delta+4;
    CmdCopyBuffer2(cmd,&move);submit();
    assert(!s.verified(moved) && s.propagated==8); // partial position excluded
    chunk.srcOffset=start;chunk.dstOffset=start+delta;
    puts("PASS chunk and exact relocations, legacy copy, deferred publish, both endpoint writes, reset and partial slice");

    assert(MapMemory(d,local,bindOffset+pos-96,96,0,&ptr)==VK_SUCCESS);
    assert(valid() && !wiped(W::map));UnmapMemory(d,local);
    assert(MapMemory(d,local,bindOffset+tex,32,0,&ptr)==VK_SUCCESS);
    assert(!valid() && wiped(W::map)==1);UnmapMemory(d,local);
    reload();relocate();DestroyBuffer(d,vertex,nullptr);submit();
    assert(!s.verified(moved) && !valid() && wiped(W::destroy)==4);
    assert(wiped(W::copy)>0 && !s.waiting());
    v->report();
    devices.erase(table);
    puts("PASS partial map and destroy invalidation, all nine strip diagnostics");
}
static void fsrCascade(){
    setenv("NIER_CASCADE_FAST","3",1);
    for(auto mode:{"","0","1","01","2"}){
        if(*mode)setenv("NIER_FSR_OPTS",mode,1);else unsetenv("NIER_FSR_OPTS");
        for(auto grid:{VkExtent2D{2560,1440},{1712,960},{1504,848},{1280,720},{848,480},{1712,958}}){
            for(unsigned fault=0;fault<4;++fault){
                Fixture f;
                f.formats.depthAttachmentFormat=f.formats.stencilAttachmentFormat=VK_FORMAT_D24_UNORM_S8_UINT;
                VkRenderingAttachmentInfo ds{};
                ds.imageView=h<VkImageView>(123);
                f.rendering.pDepthAttachment=f.rendering.pStencilAttachment=&ds;
                f.ci[0].extent=f.ci[2].extent={grid.width,grid.height,1};
                f.rendering.renderArea.extent=grid;
                f.vp={0,float(grid.height),float(grid.width),-float(grid.height),0,1};
                if(fault==1)f.ci[0].extent.width+=2;
                if(fault==2)f.vp.width-=1;
                if(fault==3)f.data[1]=0.5f;
                f.record();
                if(*mode && strcmp(mode,"1"))f.expect(safe,CascadeMiss::pipeline);
                else if(grid.height==958)f.expect(safe,CascadeMiss::target);
                else if(fault==1)f.expect(safe,CascadeMiss::depth);
                else if(fault==2)f.expect(safe,CascadeMiss::viewport);
                else if(fault==3)f.expect(safe,CascadeMiss::vertices);
                else f.expect(fast);
            }
        }
    }
    unsetenv("NIER_FSR_OPTS");
    puts("PASS FSR C4, five grids, rejected extent, D24S8, depth, viewport and vertex guards");
}
int main(){
    fsrCascade();
    modes();guards();lifetime();transfers();
    setenv("NIER_CASCADE_FAST","3",1);
    guards();
    {Fixture f;failFast=true;f.record();failFast=false;f.expect(safe,CascadeMiss::pipeline);}
    for(auto setting:{"","0","1","01"}){
        if(!*setting)unsetenv("NIER_MOTION_DISCARD");else setenv("NIER_MOTION_DISCARD",setting,1);
        Fixture f;
        assert(f.m.motionDiscard==(!*setting || !strcmp(setting,"1")));
        f.m.prepare(app,ScreenPass::velocity,f.model);
        assert(f.m.velocityBuilt==1);
    }
    assert(!modules && !livePipelines);
    puts("PASS cascade modes, guard failures, exact quad, descriptor lifetimes, interleaved commands and fallback");
    return 0;
}
