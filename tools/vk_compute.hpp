#pragma once
// Shared Vulkan setup for offline compute and texture-filter tests.
#include <vulkan/vulkan.h>
#include <bit>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fixture {
using Bytes=std::vector<uint8_t>;
using std::string;
static void check(bool valid,const string& msg) { if (!valid) throw std::runtime_error(msg); }
static void test(VkResult result) { check(result==VK_SUCCESS,"Vulkan error "+std::to_string(int(result))); }
static Bytes read(const string& path) {
    std::ifstream file(path,std::ios::binary|std::ios::ate);
    auto n=file.tellg();
    check(n>0 && n<=256*1024*1024 && (n%4)==0,"missing or malformed "+path);
    Bytes bytes(n,0); file.seekg(0);
    check(bool(file.read((char*)bytes.data(),n)),"short read "+path);
    return bytes;
}
struct Buffer { VkBuffer id; VkDeviceMemory memory; size_t length; };
struct GpuFixture {
    GpuFixture()=default;
    GpuFixture(const GpuFixture&)=delete;
    GpuFixture& operator=(const GpuFixture&)=delete;
    VkInstance instance{};
    VkPhysicalDevice gpu{};
    VkDevice device{};
    VkQueue queue{};
    VkPhysicalDeviceMemoryProperties mem{};
    VkCommandBuffer cmd{};
    VkPipelineLayout layout{};
    VkDescriptorSet set{};
    VkQueryPool queries{};
    uint64_t mask{};
    double ns{};
    std::vector<std::function<void()>> release;
    ~GpuFixture(){
        if(device)vkDeviceWaitIdle(device);
        while(release.size()){ release.back()();release.pop_back(); }
        if(device)vkDestroyDevice(device,nullptr);
        if(instance)vkDestroyInstance(instance,nullptr);
    }
    void initialize(bool graphics=false) {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName="NVR shader test";
        app.apiVersion=graphics?VK_API_VERSION_1_3:VK_API_VERSION_1_2;
        VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ic.pApplicationInfo=&app;
        test(vkCreateInstance(&ic,nullptr,&instance));
        uint32_t count=0; test(vkEnumeratePhysicalDevices(instance,&count,nullptr));
        std::vector<VkPhysicalDevice> devices(count); test(vkEnumeratePhysicalDevices(instance,&count,devices.data()));
        check(count,"Vulkan device unavailable");
        gpu=devices.front();
        for(auto g:devices){
            VkPhysicalDeviceProperties props{};vkGetPhysicalDeviceProperties(g,&props);
            if(props.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU){gpu=g;break;}
        }
        VkPhysicalDeviceSubgroupProperties subgroup{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES};
        VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,&subgroup};
        vkGetPhysicalDeviceProperties2(gpu,&props);
        ns=props.properties.limits.timestampPeriod;
        std::cerr<<props.properties.deviceName<<" subgroup="<<subgroup.subgroupSize<<" ns/tick="<<ns<<'\n';
        vkGetPhysicalDeviceMemoryProperties(gpu,&mem);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu,&count,nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu,&count,families.data());
        uint32_t family=0;
        VkQueueFlags required=graphics?VK_QUEUE_GRAPHICS_BIT:VK_QUEUE_COMPUTE_BIT;
        while(family<count && ((families[family].queueFlags&required)!=required||!families[family].timestampValidBits)) ++family;
        check(family<count,"no suitable timestamp queue");
        mask=UINT64_MAX>>(64-families[family].timestampValidBits);
        float priority=1;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;
        VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dc.queueCreateInfoCount=1;dc.pQueueCreateInfos=&qi;
        VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        VkPhysicalDeviceVulkan11Features v11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
        VkPhysicalDeviceVulkan13Features v13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
        if(graphics){v12.pNext=&v11;v11.pNext=&v13;}
        VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,&v12};
        vkGetPhysicalDeviceFeatures2(gpu,&features);
        if(graphics) check(v13.dynamicRendering && v11.storagePushConstant16 && v12.runtimeDescriptorArray &&
            features.features.shaderInt16,"graphics fixture needs Vulkan 1.3 and sampler arrays");
        dc.pNext=&features;
        test(vkCreateDevice(gpu,&dc,nullptr,&device));
        vkGetDeviceQueue(device,family,0,&queue);
        VkCommandPool pool;
        VkCommandPoolCreateInfo pc{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pc.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;pc.queueFamilyIndex=family;
        test(vkCreateCommandPool(device,&pc,nullptr,&pool));
        release.push_back([this,pool]{vkDestroyCommandPool(device,pool,nullptr);});
        VkCommandBufferAllocateInfo ac{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ac.commandPool=pool;ac.commandBufferCount=1;
        test(vkAllocateCommandBuffers(device,&ac,&cmd));
        VkQueryPoolCreateInfo qc{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qc.queryType=VK_QUERY_TYPE_TIMESTAMP;qc.queryCount=2;
        test(vkCreateQueryPool(device,&qc,nullptr,&queries));
        release.push_back([this]{vkDestroyQueryPool(device,queries,nullptr);});
    }
    VkDeviceMemory allocate(VkMemoryRequirements requirements,VkMemoryPropertyFlags flags){
        VkMemoryAllocateInfo alloc{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        alloc.allocationSize=requirements.size;
        if(flags&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)
            for(uint32_t k=0;k<mem.memoryTypeCount;++k){
                auto cached=flags|VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
                if((requirements.memoryTypeBits&(1u<<k)) && (mem.memoryTypes[k].propertyFlags&cached)==cached) flags=cached;
            }
        auto& i=alloc.memoryTypeIndex;
        while(i<mem.memoryTypeCount && (!(requirements.memoryTypeBits&(1u<<i)) || (mem.memoryTypes[i].propertyFlags&flags)!=flags)) ++i;
        check(i<mem.memoryTypeCount,"no compatible memory type");
        VkDeviceMemory handle;test(vkAllocateMemory(device,&alloc,nullptr,&handle));
        release.push_back([this,handle]{vkFreeMemory(device,handle,nullptr);});
        return handle;
    }
    void* map(Buffer buf){
        void *ptr=nullptr;
        test(vkMapMemory(device,buf.memory,0,buf.length,0,&ptr));
        return ptr;
    }
    Buffer buffer(size_t size,VkBufferUsageFlags usage,bool host=false) {
        VkBufferCreateInfo bc{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bc.size=size;bc.usage=usage;
        VkBuffer b;test(vkCreateBuffer(device,&bc,nullptr,&b));
        VkMemoryRequirements req{};vkGetBufferMemoryRequirements(device,b,&req);
        VkDeviceMemory m=allocate(req,host?(VK_MEMORY_PROPERTY_HOST_COHERENT_BIT|VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT):VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        release.push_back([this,b]{vkDestroyBuffer(device,b,nullptr);});
        test(vkBindBufferMemory(device,b,m,0));
        return {b,m,size};
    }
    Buffer stage(const Bytes& data){
        auto src=buffer(data.size(),VK_BUFFER_USAGE_TRANSFER_SRC_BIT,true);
        std::memcpy(map(src),data.data(),data.size());
        vkUnmapMemory(device,src.memory);
        return src;
    }
    Buffer upload(const Bytes& data,VkBufferUsageFlags usage){
        auto src=stage(data);
        auto dst=buffer(data.size(),usage|VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        VkBufferCopy region{0,0,data.size()};
        vkCmdCopyBuffer(cmd,src.id,dst.id,1,&region);
        return dst;
    }
    VkImageView depth(const Bytes& data,uint32_t w,uint32_t h,bool depthAspect=false,
                      VkFormat colorFormat=VK_FORMAT_R32_SFLOAT,
                      VkPipelineStageFlags stageFlags=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT){
        VkImageAspectFlags aspect=depthAspect?VK_IMAGE_ASPECT_DEPTH_BIT:VK_IMAGE_ASPECT_COLOR_BIT;
        check(data.size()==(colorFormat==VK_FORMAT_R16_SFLOAT?2ull:4ull)*w*h,"depth input size");
        auto src=stage(data);
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType=VK_IMAGE_TYPE_2D;ci.extent={w,h,1};ci.format=depthAspect?VK_FORMAT_D32_SFLOAT:colorFormat;
        ci.mipLevels=ci.arrayLayers=1;ci.samples=VK_SAMPLE_COUNT_1_BIT;
        ci.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
        VkImage image;test(vkCreateImage(device,&ci,nullptr,&image));
        VkMemoryRequirements req{};vkGetImageMemoryRequirements(device,image,&req);
        VkDeviceMemory m=allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        release.push_back([this,image]{vkDestroyImage(device,image,nullptr);});
        test(vkBindImageMemory(device,image,m,0));
        VkImageViewCreateInfo vc{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vc.viewType=VK_IMAGE_VIEW_TYPE_2D;vc.image=image;vc.format=ci.format;
        vc.subresourceRange={aspect,0,1,0,1};
        VkImageView view;test(vkCreateImageView(device,&vc,nullptr,&view));
        release.push_back([this,view]{vkDestroyImageView(device,view,nullptr);});
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.image=image;barrier.subresourceRange=vc.subresourceRange;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,nullptr,0,nullptr,1,&barrier);
        VkBufferImageCopy copy{};
        copy.imageSubresource={aspect,0,0,1};copy.imageExtent=ci.extent;
        vkCmdCopyBufferToImage(cmd,src.id,image,barrier.newLayout,1,&copy);
        barrier.oldLayout=barrier.newLayout;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,stageFlags,0,0,nullptr,0,nullptr,1,&barrier);
        return view;
    }
    VkPipeline load(const string& path) {
        auto spv=read(path);
        VkShaderModuleCreateInfo mc{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mc.codeSize=spv.size();mc.pCode=reinterpret_cast<const uint32_t*>(spv.data());
        VkShaderModule m;test(vkCreateShaderModule(device,&mc,nullptr,&m));
        VkComputePipelineCreateInfo pc{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        pc.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        pc.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;pc.stage.module=m;
        pc.stage.pName="main";pc.layout=layout;
        VkPipeline p;
        auto r=vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&pc,nullptr,&p);
        vkDestroyShaderModule(device,m,nullptr);test(r);
        release.push_back([this,p]{vkDestroyPipeline(device,p,nullptr);});
        return p;
    }
    void begin(){
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        test(vkBeginCommandBuffer(cmd,&begin));
    }
    void end(){
        test(vkEndCommandBuffer(cmd));
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
        test(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE));test(vkQueueWaitIdle(queue));
    }
    void barrier(VkAccessFlags src,VkAccessFlags dst,VkPipelineStageFlags from,VkPipelineStageFlags to) {
        VkMemoryBarrier memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        memory.srcAccessMask=src;memory.dstAccessMask=dst;
        vkCmdPipelineBarrier(cmd,from,to,0,1,&memory,0,nullptr,0,nullptr);
    }
};
} // namespace fixture
