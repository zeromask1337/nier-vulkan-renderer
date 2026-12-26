// Device-free recorder. A mock pipeline handle identifies its fragment words.
#include "../src/layer.cpp"
#include "post_common.hpp"
using namespace nvr;

static VkResult VKAPI_CALL module(VkDevice,const VkShaderModuleCreateInfo* info,
        const VkAllocationCallbacks*,VkShaderModule* out){
    *out=handle<VkShaderModule>(reinterpret_cast<uintptr_t>(info->pCode));
    return VK_SUCCESS;
}
static VkResult VKAPI_CALL create(VkDevice,VkPipelineCache,unsigned n,const VkGraphicsPipelineCreateInfo* p,
        const VkAllocationCallbacks*,VkPipeline* out){
    assert(n==1 && p->stageCount==2 && !p->pStages[1].pNext);
    *out=reinterpret_cast<VkPipeline>(p->pStages[1].module);
    return VK_SUCCESS;
}
static void VKAPI_CALL release(VkDevice,VkShaderModule,const VkAllocationCallbacks*){}
static void VKAPI_CALL destroy(VkDevice,VkPipeline,const VkAllocationCallbacks*){}

static void replay(const char* setting,bool compact,bool half,bool viewport=true){
    if(setting)setenv("NIER_FOG",setting,1);else unsetenv("NIER_FOG");
    Motion m{nullptr,{create,destroy,module,release,nullptr,nullptr}};
    m.inputs.supported=true;
    configureFog(m,viewport);
    assert(m.compactFog==compact && m.halfFog==half);
    const auto cmd=handle<VkCommandBuffer>(1);
    const auto layout=handle<VkPipelineLayout>(2);
    const VkDescriptorSet sets[]={handle<VkDescriptorSet>(3),handle<VkDescriptorSet>(4)};
    VkPipelineShaderStageCreateInfo stages[2]{};
    VkGraphicsPipelineCreateInfo p{};
    p.layout=layout;p.pStages=stages;p.stageCount=2;
    constexpr ScreenPass passes[]={ScreenPass::volume,ScreenPass::fogH,ScreenPass::fogV,ScreenPass::composite};
    for(unsigned i=0;i<4;i++)m.prepare(handle<VkPipeline>(10+i),passes[i],p);
    VkSamplerCreateInfo point{};
    point.addressModeU=point.addressModeV=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkDescriptorImageInfo slot{};
    slot.sampler=handle<VkSampler>(5);
    m.sampler(slot.sampler,point);
    VkWriteDescriptorSet sampler{};
    sampler.dstSet=sets[0];sampler.descriptorType=VK_DESCRIPTOR_TYPE_SAMPLER;
    sampler.descriptorCount=1;sampler.pImageInfo=&slot;
    m.write(1,&sampler,0,nullptr);

    VkWriteDescriptorSet writes[2]{};
    VkDescriptorImageInfo images[2]{};
    for(unsigned i=0;i<2;++i){
        VkImageCreateInfo ci{};
        ci.imageType=VK_IMAGE_TYPE_2D;ci.extent={2560,1440,1};
        ci.mipLevels=ci.arrayLayers=1;ci.samples=VK_SAMPLE_COUNT_1_BIT;
        ci.usage=VK_IMAGE_USAGE_SAMPLED_BIT;
        ci.format=i?VK_FORMAT_R32_SFLOAT:VK_FORMAT_B10G11R11_UFLOAT_PACK32;
        VkImageViewCreateInfo v{};
        v.image=handle<VkImage>(20+i);v.viewType=VK_IMAGE_VIEW_TYPE_2D;v.format=ci.format;
        v.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        images[i].imageView=handle<VkImageView>(30+i);
        m.inputs.image(v.image,ci);m.inputs.view(images[i].imageView,v);
        auto& w=writes[i];
        w.dstSet=sets[1];w.dstBinding=i;w.descriptorCount=1;
        w.descriptorType=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;w.pImageInfo=&images[i];
    }
    const VkViewport vp{0,1440,2560,-1440,0,1};
    const uint16_t slots[4]{};
    const uint32_t* expected[]={
        compact || half ? shaders::volume_half : shaders::volume,
        compact ? shaders::fog_compact_h : half ? shaders::fog_cell_h : shaders::fog_h,
        compact ? shaders::fog_compact_v : half ? shaders::fog_cell_v : shaders::fog_v,
        compact ? shaders::fog_reconstruct : nullptr,
    };
    m.recording(cmd);m.viewport(cmd,1,&vp);
    for(unsigned i=0;i<4;++i){
        m.bind(cmd,handle<VkPipeline>(10+i));
        if(filterPass(passes[i]))m.write(2,writes,0,nullptr);
        m.sets(cmd,layout,0,2,sets);
        m.constants(cmd,layout,0,i?4:8,slots);
        auto batch=m.select(cmd);
        assert(reinterpret_cast<const uint32_t*>(batch.native)==expected[i]);
        // Only volume and H reduce the viewport. V publishes the native grid.
        assert(batch.small==(compact && i<2));
        if(compact && i<3)assert(batch.grid.width==2560 && batch.grid.height==1440);
    }
    assert(m.compactPasses==(compact?3u:0u) && m.compactDraws==unsigned(compact));
}
int main(){
    setenv("NIER_SCENE","1",1);setenv("NIER_FILTERS","2",1);
    replay(nullptr,true,false);
    replay("compact",true,false);
    replay("full",false,false);
    replay("half",false,true);
    replay(nullptr,false,false,false);
    setenv("NIER_SCENE","0",1);
    replay(nullptr,false,false);
    puts("PASS compact default, reduced volume and H, native V and reconstruction, full, half and guards");
}
