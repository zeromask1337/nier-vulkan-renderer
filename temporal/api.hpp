#pragma once
#include <vulkan/vulkan.h>
#include <array>
#include <cstddef>
#include <cmath>
#include <algorithm>
#include <stdexcept>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Single queue FSR 3.1.4 backend. Resource lifetime is owned by a context,
// independent of which API supplied the input frame. No frame interpolation.
namespace nvr::fsr {
struct Size {
    uint32_t x, y;
    constexpr bool operator==(const Size& s) const {return x==s.x && y==s.y;}
};
struct Float2 { float x=0,y=0; };
struct Parameters {
    Float2 jitter{}; // actual input-pixel offset, positive down
    Float2 motionScale{1,1}; // supplied motion is current->previous in UV
    float nearPlane=0.1f, farPlane=10000.f, tanHalfVertical=0.466307658f;
    float seconds=1.f/60.f;
    float exposureRatio=1;
    bool reset=false;
};
inline unsigned phases(Size input,Size output) {
    double r=double(output.x)/input.x;
    return std::max(1u,unsigned(8*r*r));
}
inline Float2 jitter(unsigned index,unsigned count) {
    auto halton=[](uint32_t i,uint32_t base) {
        float v=0, step=1.f;
        for (;i;i/=base) {
            step/=float(base);
            v+=step*float(i%base);
        }
        return v-.5f;
    };
    auto i=index%std::max(1u,count)+1;
    return {halton(i,2),halton(i,3)};
}
struct Constants {
    Size render,previousRender,display,previousDisplay,maxRender,maxDisplay;
    float deviceToView[4];
    Float2 jitter,previousJitter,scale,downscale,cancel;
    float tanHalfHorizontal,phaseCount,deltaTime,deltaExposure,meters,frame;
    float velocity=1,reactive=1,shading=1,addition=1.f/3,minDisocclusion=-1.f/3;
};
static_assert(sizeof(Constants)==148 && offsetof(Constants,frame)==124);
struct Spd { uint32_t levels,groups; Size offset,render; };
static_assert(sizeof(Spd)==24);
inline void check(VkResult r,const char* op) {
    if(r!=VK_SUCCESS) throw std::runtime_error(std::string(op)+" failed ("+std::to_string(int(r))+")");
}
// Load functions from the next dispatch table. This also works inside
// a Vulkan layer without recursive calls through the global loader.
#define NVR_FSR_DEVICE(X) \
 X(CreateImage) X(GetImageMemoryRequirements) X(AllocateMemory) X(BindImageMemory) \
 X(CreateImageView) X(CreateSampler) X(CreateDescriptorPool) X(CreateDescriptorSetLayout) \
 X(CreatePipelineLayout) X(CreateComputePipelines) X(CreateShaderModule) \
 X(CreateBuffer) X(GetBufferMemoryRequirements) X(BindBufferMemory) X(AllocateDescriptorSets) \
 X(UpdateDescriptorSets) X(DestroyBuffer) X(DestroyImage) X(DestroyShaderModule) \
 X(DestroyImageView) X(DestroyPipeline) X(DestroyPipelineLayout) X(DestroyDescriptorSetLayout) \
 X(DestroyDescriptorPool) X(DestroySampler) X(FreeMemory) X(CmdPushConstants) X(CmdDispatch) X(CmdUpdateBuffer) \
 X(CmdPipelineBarrier) X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdClearColorImage) \
 X(CmdWriteTimestamp) X(CmdCopyBufferToImage) X(CmdCopyImage) X(CmdBlitImage)
struct Api {
    VkDevice d;
    VkPhysicalDeviceMemoryProperties mem;
#define NVR_FSR_FN(k) PFN_vk##k k{};
    NVR_FSR_DEVICE(NVR_FSR_FN)
#undef NVR_FSR_FN
    template<typename Loader>
    Api(VkDevice device,VkPhysicalDeviceMemoryProperties memory,Loader next)
        :d(device),mem(memory) {
#define NVR_FSR_FN(k) k=reinterpret_cast<PFN_vk##k>(next(d,"vk" #k)); if(!k)throw std::runtime_error("Missing vk" #k);
        NVR_FSR_DEVICE(NVR_FSR_FN)
#undef NVR_FSR_FN
    }
    VkDeviceMemory allocate(VkMemoryRequirements requirements,VkMemoryPropertyFlags flags) const {
        for(uint32_t i=0;i<mem.memoryTypeCount;++i) {
            if(!(requirements.memoryTypeBits&(1u<<i)) || (mem.memoryTypes[i].propertyFlags&flags)!=flags)continue;
            VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ai.allocationSize=requirements.size;
            ai.memoryTypeIndex=i;
            VkDeviceMemory m{};
            check(AllocateMemory(d,&ai,nullptr,&m),"vkAllocateMemory");
            return m;
        }
        throw std::runtime_error("No compatible Vulkan memory type");
    }
    void barrier(VkCommandBuffer cmd) const {
        VkMemoryBarrier m{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        m.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;
        m.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
        CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                           0,1,&m,0,nullptr,0,nullptr);
    }
};
#undef NVR_FSR_DEVICE

struct Buffer {
    const Api* a=nullptr;
    VkBuffer handle{};
    VkDeviceMemory memory{};
    VkDeviceSize bytes{};
    Buffer()=default;
    Buffer(const Buffer&)=delete;
    Buffer& operator=(const Buffer&)=delete;
    void init(const Api& api,VkDeviceSize size,VkBufferUsageFlags usage,
              VkMemoryPropertyFlags flags=VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) {
        if(a || size==0) throw std::invalid_argument("Invalid buffer size or duplicate allocation");
        a=&api;
        bytes=size;
        VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        b.size=size;
        b.usage=usage;
        check(a->CreateBuffer(a->d,&b,nullptr,&handle),"vkCreateBuffer");
        VkMemoryRequirements req;
        a->GetBufferMemoryRequirements(a->d,handle,&req);
        memory=a->allocate(req,flags);
        check(a->BindBufferMemory(a->d,handle,memory,0),"vkBindBufferMemory");
    }
    ~Buffer(){
        if(handle)a->DestroyBuffer(a->d,handle,nullptr);
        if(memory)a->FreeMemory(a->d,memory,nullptr);
    }
};
struct Image {
    const Api* a=nullptr;
    VkImage handle{};
    VkDeviceMemory memory{};
    VkImageView view{};
    VkImageView mip[6]{};
    VkFormat format{};
    Size size{};
    uint32_t levels=0;
    Image()=default;
    Image(const Image&)=delete;
    Image& operator=(const Image&)=delete;
    VkImageSubresourceRange range() const {
        return {VK_IMAGE_ASPECT_COLOR_BIT,0,levels,0,1};
    }
    VkImageView make(uint32_t base,uint32_t count) const {
        VkImageView v{};
        VkImageViewCreateInfo i{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        i.image=handle;
        i.viewType=VK_IMAGE_VIEW_TYPE_2D;
        i.format=format;
        i.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,base,count,0,1};
        check(a->CreateImageView(a->d,&i,nullptr,&v),"vkCreateImageView");
        return v;
    }
    void init(const Api& api,Size extent,VkFormat fmt,uint32_t count=1,bool storage=true) {
        if(a || !extent.x || !extent.y || count>6 || !count)throw std::invalid_argument("Invalid image parameters");
        a=&api;size=extent;format=fmt;levels=count;
        VkImageCreateInfo i{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        i.imageType=VK_IMAGE_TYPE_2D;
        i.format=fmt;
        i.extent={size.x,size.y,1};
        i.mipLevels=count;
        i.arrayLayers=1;
        i.samples=VK_SAMPLE_COUNT_1_BIT;
        i.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        if(storage)i.usage|=VK_IMAGE_USAGE_STORAGE_BIT;
        check(a->CreateImage(a->d,&i,nullptr,&handle),"vkCreateImage");
        VkMemoryRequirements req;
        a->GetImageMemoryRequirements(a->d,handle,&req);
        memory=a->allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(a->BindImageMemory(a->d,handle,memory,0),"vkBindImageMemory");
        view=make(0,count);
        if(count>1)for(uint32_t j=0;j<count;++j)mip[j]=make(j,1);
    }
    void transition(VkCommandBuffer c,VkImageLayout from,VkImageLayout to) const {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcAccessMask=from==VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_MEMORY_WRITE_BIT;
        b.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
        b.oldLayout=from;b.newLayout=to;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.image=handle;b.subresourceRange=range();
        a->CmdPipelineBarrier(c,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,
                              0,nullptr,0,nullptr,1,&b);
    }
    void clear(VkCommandBuffer c,VkClearColorValue value={}) const {
        auto r=range();
        a->CmdClearColorImage(c,handle,VK_IMAGE_LAYOUT_GENERAL,&value,1,&r);
    }
    ~Image(){
        for(auto v:mip)if(v)a->DestroyImageView(a->d,v,nullptr);
        if(view)a->DestroyImageView(a->d,view,nullptr);
        if(handle)a->DestroyImage(a->d,handle,nullptr);
        if(memory)a->FreeMemory(a->d,memory,nullptr);
    }
};
} // namespace nvr::fsr
