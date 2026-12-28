#pragma once
#include "particle_bounds.hpp"
#include <array>
#include <cstdint>
#include <span>
#include <vulkan/vulkan.h>
#ifndef NVR_REPLAY
#include "shaders.hpp"
#endif

namespace nvr::particle_half {

// One target per command buffer. The recorder owns image transitions and
// keeps this object and all referenced depth views alive through submission.
class Target {
    // Resolve the next layer's entry points so private resources never enter
    // the game's image, descriptor or pipeline tracking.
#define NVR_HALF_API(X) \
    X(CreateImage) X(DestroyImage) X(GetImageMemoryRequirements) X(BindImageMemory) \
    X(AllocateMemory) X(FreeMemory) X(CreateImageView) X(DestroyImageView) \
    X(CreateSampler) X(DestroySampler) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) \
    X(CreateDescriptorPool) X(DestroyDescriptorPool) X(ResetDescriptorPool) X(AllocateDescriptorSets) \
    X(UpdateDescriptorSets) X(CreatePipelineLayout) X(DestroyPipelineLayout) \
    X(CreateShaderModule) X(DestroyShaderModule) X(CreateGraphicsPipelines) X(DestroyPipeline)
    struct Api {
#define NVR_HALF_DECLARE(n) PFN_vk##n n{};
        NVR_HALF_API(NVR_HALF_DECLARE)
#undef NVR_HALF_DECLARE
        bool load(VkDevice d,PFN_vkGetDeviceProcAddr next) noexcept {
#define NVR_HALF_LOAD(n) n=reinterpret_cast<PFN_vk##n>(next(d,"vk" #n)); if(!n)return false;
            NVR_HALF_API(NVR_HALF_LOAD)
#undef NVR_HALF_LOAD
            return true;
        }
    } api;
#undef NVR_HALF_API

    VkDevice device{};
    VkDeviceMemory memory{};
    VkSampler linear{},nearest{};
    VkDescriptorSetLayout setLayout{};
    VkDescriptorPool pool{};
    static constexpr auto combined=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    static constexpr uint32_t capacity=16;
    struct Entry {
        VkImageView depth;
        VkImageLayout layout;
        VkDescriptorSet descriptor;
    };
    std::array<Entry,capacity> entries{};
    uint32_t used{};

    template<class Fn,class Info,class Handle>
    bool create(Fn fn,const Info& info,Handle& out) const noexcept {
        Handle handle{};
        if(fn(device,&info,nullptr,&handle)!=VK_SUCCESS || !handle)return false;
        out=handle;
        return true;
    }

    void release() noexcept {
        if(!device)return;
        auto destroy=[&](auto fn,auto& handle){
            if(handle)fn(device,handle,nullptr);
            handle={};
        };
        destroy(api.DestroyPipeline,pipeline);
        destroy(api.DestroyDescriptorPool,pool);
        destroy(api.DestroyPipelineLayout,layout);
        destroy(api.DestroyDescriptorSetLayout,setLayout);
        destroy(api.DestroySampler,nearest);
        destroy(api.DestroySampler,linear);
        destroy(api.DestroyImageView,view);
        destroy(api.DestroyImage,image);
        destroy(api.FreeMemory,memory);
        used=0;
        device={};
    }

    bool attachment(const VkPhysicalDeviceMemoryProperties& props) noexcept {
        VkImageCreateInfo i{};
        i.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        i.imageType=VK_IMAGE_TYPE_2D;
        i.format=VK_FORMAT_R16G16B16A16_SFLOAT;
        i.extent={1280,720,1};
        i.mipLevels=i.arrayLayers=1;
        i.samples=VK_SAMPLE_COUNT_1_BIT;
        i.tiling=VK_IMAGE_TILING_OPTIMAL;
        i.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        i.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
        if(!create(api.CreateImage,i,image))return false;

        VkMemoryRequirements req{};
        api.GetImageMemoryRequirements(device,image,&req);
        // Prefer ordinary VRAM over the CPU-visible aperture on discrete GPUs.
        uint32_t type=VK_MAX_MEMORY_TYPES;
        for(uint32_t n=0;n<props.memoryTypeCount;++n){
            const auto flags=props.memoryTypes[n].propertyFlags;
            if(!(req.memoryTypeBits&(1u<<n)) || !(flags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ||
               (flags&(VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT | VK_MEMORY_PROPERTY_PROTECTED_BIT)))continue;
            type=n;
            if(!(flags&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT))break;
        }
        if(!req.size || type==VK_MAX_MEMORY_TYPES)return false;
        VkMemoryDedicatedAllocateInfo dedicated{};
        dedicated.sType=VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
        dedicated.image=image;
        VkMemoryAllocateInfo a{};
        a.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        a.pNext=&dedicated;
        a.allocationSize=req.size;
        a.memoryTypeIndex=type;
        if(!create(api.AllocateMemory,a,memory) || api.BindImageMemory(device,image,memory,0)!=VK_SUCCESS)
            return false;
        VkImageViewCreateInfo v{};
        v.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        v.image=image;
        v.viewType=VK_IMAGE_VIEW_TYPE_2D;
        v.format=i.format;
        v.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        return create(api.CreateImageView,v,view);
    }

    bool descriptors() noexcept {
        VkSamplerCreateInfo s{};
        s.sType=VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        s.magFilter=s.minFilter=VK_FILTER_LINEAR;
        s.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
        s.addressModeU=s.addressModeV=s.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if(!create(api.CreateSampler,s,linear))return false;
        s.magFilter=s.minFilter=VK_FILTER_NEAREST;
        if(!create(api.CreateSampler,s,nearest))return false;
        const VkDescriptorSetLayoutBinding bindings[]={
            {0,combined,1,VK_SHADER_STAGE_FRAGMENT_BIT |
                (path.tiles?VkShaderStageFlags(VK_SHADER_STAGE_VERTEX_BIT):0u),nullptr},
            {1,combined,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr}
        };
        VkDescriptorSetLayoutCreateInfo l{};
        l.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        l.bindingCount=2;
        l.pBindings=bindings;
        if(!create(api.CreateDescriptorSetLayout,l,setLayout))return false;
        VkPipelineLayoutCreateInfo p{};
        p.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        p.setLayoutCount=1;
        p.pSetLayouts=&setLayout;
        if(!create(api.CreatePipelineLayout,p,layout))return false;
        const VkDescriptorPoolSize size{combined,2*capacity};
        VkDescriptorPoolCreateInfo poolInfo{};
        poolInfo.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        poolInfo.maxSets=capacity;
        poolInfo.poolSizeCount=1;
        poolInfo.pPoolSizes=&size;
        return create(api.CreateDescriptorPool,poolInfo,pool);
    }

    bool composite(std::span<const VkDynamicState> dynamics) noexcept {
#ifdef NVR_REPLAY
        (void)dynamics;
        return false;
#else
        VkPipelineShaderStageCreateInfo stages[3]{};
        auto stage=[&](unsigned index,VkShaderStageFlagBits type,std::span<const uint32_t> code){
            VkShaderModuleCreateInfo s{};
            s.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
            s.codeSize=code.size_bytes();
            s.pCode=code.data();
            stages[index].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[index].stage=type;
            stages[index].pName="main";
            return create(api.CreateShaderModule,s,stages[index].module);
        };
        using Words=std::span<const uint32_t>;
        const auto vs=path.tiles?Words(shaders::half_particle_tiles_vs):Words(shaders::half_particle_vs);
        const auto fs=path.quad?Words(shaders::half_particle_fast_fs):Words(shaders::half_particle_fs);
        if(!stage(0,VK_SHADER_STAGE_VERTEX_BIT,vs))return false;
        if(!stage(1,VK_SHADER_STAGE_FRAGMENT_BIT,fs)){
            api.DestroyShaderModule(device,stages[0].module,nullptr);
            return false;
        }
        if(path.tiles && !stage(2,VK_SHADER_STAGE_GEOMETRY_BIT,Words(shaders::half_particle_tiles_gs))){
            api.DestroyShaderModule(device,stages[1].module,nullptr);
            api.DestroyShaderModule(device,stages[0].module,nullptr);
            return false;
        }

        VkPipelineVertexInputStateCreateInfo vertices{};
        vertices.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        VkPipelineInputAssemblyStateCreateInfo assembly{};
        assembly.sType=VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        assembly.topology=path.tiles?VK_PRIMITIVE_TOPOLOGY_POINT_LIST:VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewport{};
        viewport.sType=VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        VkPipelineRasterizationStateCreateInfo raster{};
        raster.sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        raster.polygonMode=VK_POLYGON_MODE_FILL;
        raster.cullMode=VK_CULL_MODE_NONE;
        raster.lineWidth=1.0f;
        VkPipelineMultisampleStateCreateInfo samples{};
        samples.sType=VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        samples.rasterizationSamples=VK_SAMPLE_COUNT_8_BIT;
        VkPipelineDepthStencilStateCreateInfo depth{};
        depth.sType=VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depth.depthCompareOp=VK_COMPARE_OP_ALWAYS;
        depth.front.compareOp=depth.back.compareOp=VK_COMPARE_OP_ALWAYS;
        depth.maxDepthBounds=1.0f;
        VkPipelineColorBlendAttachmentState color{};
        color.blendEnable=VK_TRUE;
        color.srcColorBlendFactor=color.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
        color.dstColorBlendFactor=color.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        color.colorBlendOp=color.alphaBlendOp=VK_BLEND_OP_ADD;
        color.colorWriteMask=VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
        VkPipelineColorBlendStateCreateInfo blend{};
        blend.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blend.attachmentCount=1;
        blend.pAttachments=&color;
        // Match DXVK's dynamic states exactly. Baking one of its dynamic
        // values here would invalidate that value for the next game draw.
        VkPipelineDynamicStateCreateInfo dynamic{};
        dynamic.sType=VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic.dynamicStateCount=uint32_t(dynamics.size());
        dynamic.pDynamicStates=dynamics.data();
        const VkFormat format=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
        VkPipelineRenderingCreateInfo rendering{};
        rendering.sType=VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        rendering.colorAttachmentCount=1;
        rendering.pColorAttachmentFormats=&format;
        rendering.depthAttachmentFormat=rendering.stencilAttachmentFormat=VK_FORMAT_D24_UNORM_S8_UINT;
        VkGraphicsPipelineCreateInfo p{};
        p.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        p.pNext=&rendering;
        p.stageCount=path.tiles?3:2;
        p.pStages=stages;
        p.pVertexInputState=&vertices;
        p.pInputAssemblyState=&assembly;
        p.pViewportState=&viewport;
        p.pRasterizationState=&raster;
        p.pMultisampleState=&samples;
        p.pDepthStencilState=&depth;
        p.pColorBlendState=&blend;
        p.pDynamicState=&dynamic;
        p.layout=layout;
        p.basePipelineIndex=-1;
        const auto result=api.CreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&p,nullptr,&pipeline);
        for(unsigned i=0;i<p.stageCount;++i)api.DestroyShaderModule(device,stages[i].module,nullptr);
        return result==VK_SUCCESS && pipeline;
#endif
    }

public:
    Composite path;
    VkImage image{};
    VkImageView view{};
    VkPipeline pipeline{};
    VkPipelineLayout layout{};

    Target()=default;
    Target(const Target&)=delete;
    Target& operator=(const Target&)=delete;
    ~Target(){release();}

    // The caller admits only supported dynamic states and supplies their
    // values at composite time. Both counts are dynamic for the full-screen draw.
    bool init(VkDevice d,PFN_vkGetDeviceProcAddr next,const VkPhysicalDeviceMemoryProperties& props,
              std::span<const VkDynamicState> dynamics,Composite selected) noexcept {
        if(device || !d || !next || !props.memoryTypeCount || props.memoryTypeCount>VK_MAX_MEMORY_TYPES)
            return false;
        bool viewport=false,scissor=false;
        for(auto state:dynamics){
            if(state==VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT)viewport=true;
            if(state==VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT)scissor=true;
        }
        if(!viewport || !scissor || !api.load(d,next))return false;
        device=d;path=selected;
        if(attachment(props) && descriptors()){
            if(composite(dynamics))return true;
            // The original triangle can still use the superset descriptor layout.
            if(path.tiles || path.quad){
                if(pipeline)api.DestroyPipeline(device,pipeline,nullptr);
                pipeline={};path={};
                if(composite(dynamics))return true;
            }
        }
        release();
        return false;
    }

    // After the command buffer becomes safe to re-record. A failed reset
    // disables this target instead of reusing descriptors from an old recording.
    void reset() noexcept {
        if(!used)return;
        used=0;
        if(api.ResetDescriptorPool(device,pool,0)!=VK_SUCCESS)release();
    }

    VkDescriptorSet set(VkImageView depth,VkImageLayout depthLayout) noexcept {
        if(!pool || !depth || depth==view || (depthLayout!=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
           depthLayout!=VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL && depthLayout!=VK_IMAGE_LAYOUT_GENERAL))return {};
        for(uint32_t i=0;i<used;++i)
            if(entries[i].depth==depth && entries[i].layout==depthLayout)return entries[i].descriptor;
        // A set referenced by an earlier draw must remain immutable.
        if(used==capacity)return {};
        VkDescriptorSetAllocateInfo alloc{};
        alloc.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        alloc.descriptorPool=pool;
        alloc.descriptorSetCount=1;
        alloc.pSetLayouts=&setLayout;
        VkDescriptorSet result{};
        if(api.AllocateDescriptorSets(device,&alloc,&result)!=VK_SUCCESS || !result)return {};
        const VkDescriptorImageInfo images[]={
            {linear,view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {nearest,depth,depthLayout}
        };
        VkWriteDescriptorSet writes[2]{};
        for(uint32_t i=0;i<2;++i){
            writes[i].sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet=result;
            writes[i].dstBinding=i;
            writes[i].descriptorCount=1;
            writes[i].descriptorType=combined;
            writes[i].pImageInfo=&images[i];
        }
        api.UpdateDescriptorSets(device,2,writes,0,nullptr);
        entries[used++]={depth,depthLayout,result};
        return result;
    }
};

} // namespace nvr::particle_half
