// Standalone recorder test. These are fake Vulkan handles and callbacks, no game data.
#include "renderer.hpp"
#include <cassert>
#include <cstdio>
#include <vector>
#include <tuple>
using namespace nvr;
template<class T> T h(uintptr_t n) { return reinterpret_cast<T>(n); }
static auto dev=h<VkDevice>(1);
static auto a=h<VkCommandBuffer>(2);
static auto b=h<VkCommandBuffer>(3);
static auto host=h<VkPipeline>(10);
static auto app=h<VkPipeline>(11);
static auto local=h<VkPipeline>(12);
static auto layout=h<VkPipelineLayout>(15);
static int modules=0,created=0,destroyed=0,fail=0;
static std::vector<VkPipeline> bindings;
static Indexed submitted{};
static VkResult VKAPI_CALL module(VkDevice,const VkShaderModuleCreateInfo* info,
                                  const VkAllocationCallbacks*,VkShaderModule* out) {
    assert(info->codeSize>100 && info->pCode[0]==0x07230203);
    if(fail==1 || (fail==2 && modules==1)) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    *out=h<VkShaderModule>(100+(++modules)); return VK_SUCCESS;
}
static void VKAPI_CALL release(VkDevice,VkShaderModule,const VkAllocationCallbacks*) { --modules; }
static VkResult VKAPI_CALL create(VkDevice,VkPipelineCache cache,uint32_t n,const VkGraphicsPipelineCreateInfo* p,
                                 const VkAllocationCallbacks*,VkPipeline* out) {
    assert(!cache && n==1 && p->stageCount==2 && p->layout==layout && modules==2);
    assert(p->pStages[0].stage==VK_SHADER_STAGE_VERTEX_BIT && p->pStages[1].stage==VK_SHADER_STAGE_FRAGMENT_BIT);
    assert(p->pMultisampleState->rasterizationSamples==8 && !p->pMultisampleState->sampleShadingEnable);
    if(fail==3) return VK_ERROR_OUT_OF_DEVICE_MEMORY;
    ++created; *out=local;return VK_SUCCESS;
}
static void VKAPI_CALL destroy(VkDevice,VkPipeline pipeline,const VkAllocationCallbacks*) {
    assert(pipeline==local); ++destroyed;
}
static void VKAPI_CALL bind(VkCommandBuffer,VkPipelineBindPoint,VkPipeline pipeline) { bindings.push_back(pipeline); }
static void VKAPI_CALL draw(VkCommandBuffer,uint32_t n,uint32_t inst,uint32_t i,int32_t offset,uint32_t base) {
    submitted={n,inst,i,offset,base};
}
int main() {
    assert(std::string_view(digest("abc",3).data())==
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    for(unsigned i=0;i<3;i++) {
        assert(stream(vertexIds[i],fragmentId)==Stream(i));
        assert(stream(vertexIds[i],"unexpected cutout")==Stream::other);
        assert(stream("unknown deformation",fragmentId)==Stream::other);
    }
    VkGraphicsPipelineCreateInfo ci{};
    assert(classify(ci).stream==Stream::other);
    VkPipelineMultisampleStateCreateInfo sampling{};
    sampling.rasterizationSamples=VK_SAMPLE_COUNT_8_BIT;
    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineRenderingCreateInfo format{};
    ci.layout=layout; ci.pInputAssemblyState=&ia; ci.pMultisampleState=&sampling;
    VkRenderingAttachmentInfo color{}, depth{};
    color.imageView=h<VkImageView>(50); depth.imageView=h<VkImageView>(51);
    VkRenderingInfo pass{};
    pass.renderArea.extent={2560,1440}; pass.layerCount=1;
    pass.colorAttachmentCount=1;pass.pColorAttachments=&color;pass.pDepthAttachment=&depth;
    assert(eligible(pass));
    pass.renderArea.extent.width=1920;assert(!eligible(pass));pass.renderArea.extent.width=2560;
    pass.pDepthAttachment=nullptr;assert(!eligible(pass));pass.pDepthAttachment=&depth;
    pass.flags=VK_RENDERING_SUSPENDING_BIT;assert(!eligible(pass));pass.flags=0;
    pass.viewMask=1;assert(!eligible(pass));pass.viewMask=0;
    pass.colorAttachmentCount=2;assert(!eligible(pass));pass.colorAttachmentCount=1;
    constexpr auto graphics=VK_PIPELINE_BIND_POINT_GRAPHICS;
    {
        Renderer renderer(dev,{create,destroy,module,release,bind,draw});
        for(fail=1;fail<=3;++fail) {
            renderer.prepare(host,{Stream::rigid,&format},ci);
            assert(!modules && created==0 && destroyed==0);
            renderer.begin(a,pass); renderer.bind(a,graphics,host); renderer.end(a);
            assert(bindings.back()==host);
        }
        fail=0;
        renderer.prepare(host,{Stream::rigid,&format},ci);
        assert(renderer.stats.built==1 && renderer.stats.failed==3 && !modules);
        renderer.bind(a,graphics,host); assert(bindings.back()==host);
        renderer.begin(a,pass); renderer.bind(a,graphics,host); assert(bindings.back()==local);
        renderer.bind(b,graphics,host); assert(bindings.back()==host);
        renderer.bind(a,VK_PIPELINE_BIND_POINT_COMPUTE,app);assert(bindings.back()==app);
        renderer.draw(a,{93,7,18,-6,9});
        assert(submitted.count==93 && submitted.instances==7 && submitted.firstIndex==18);
        assert(submitted.vertexOffset==-6 && submitted.firstInstance==9 && renderer.stats.indices[0]==651);
        renderer.end(a);assert(bindings.back()==host);
        renderer.begin(a,pass);renderer.bind(a,graphics,host);renderer.bind(a,graphics,app);
        renderer.draw(a,{6,1,1,1,1});renderer.end(a);assert(bindings.back()==app);
        renderer.enabled=false;
        renderer.begin(a,pass);renderer.bind(a,graphics,host);renderer.end(a);
        assert(bindings.back()==host && renderer.stats.draws[0]==1);
        renderer.enabled=true;
        renderer.begin(a,pass);renderer.bind(a,graphics,host);renderer.cancel(a);
        renderer.bind(a,graphics,host);assert(bindings.back()==host);
        renderer.forget(host);renderer.forget(host);assert(destroyed==1);
        renderer.prepare(host,{Stream::skinned,&format},ci);
        renderer.begin(b,pass);renderer.bind(b,graphics,host);renderer.draw(b,{3,1,0,0,0});renderer.end(b);
        assert(renderer.stats.draws[2]==1 && !modules);
    }
    assert(created==2 && destroyed==2);
    puts("PASS material selection, scope isolation, indexed arguments, fallback and resource lifetime");
}
