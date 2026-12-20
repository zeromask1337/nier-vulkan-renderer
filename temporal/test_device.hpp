#pragma once
#include "api.hpp"
#include <cstdio>
#include <cstdlib>
#include <iostream>
namespace nvr::fsr::test {
struct Device {
    VkInstance instance{};
    VkPhysicalDevice gpu{};
    VkPhysicalDeviceProperties props{};
    VkPhysicalDeviceMemoryProperties mem{};
    VkDevice d{};
    VkQueue q{};
    uint32_t family=0;
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkQueryPool times{};
    static constexpr unsigned batch=16;
    static constexpr unsigned stamps=9;
    void create() {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName="NVR FidelityFX test";app.apiVersion=VK_API_VERSION_1_2;
        VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ii.pApplicationInfo=&app;
        check(vkCreateInstance(&ii,nullptr,&instance),"instance");
        uint32_t n=0;
        check(vkEnumeratePhysicalDevices(instance,&n,nullptr),"devices");
        std::vector<VkPhysicalDevice> adapters(n);
        check(vkEnumeratePhysicalDevices(instance,&n,adapters.data()),"devices");
        for(auto g:adapters) {
            VkPhysicalDeviceProperties p;
            vkGetPhysicalDeviceProperties(g,&p);
            if(!gpu || p.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
                gpu=g;props=p;
                if(p.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)break;
            }
        }
        if(!gpu || props.apiVersion<VK_API_VERSION_1_2)throw std::runtime_error("Need Vulkan 1.2");
        vkGetPhysicalDeviceMemoryProperties(gpu,&mem);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,nullptr);
        std::vector<VkQueueFamilyProperties> f(n);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,f.data());
        while(family<n && ((f[family].queueFlags&VK_QUEUE_COMPUTE_BIT)==0 || f[family].timestampValidBits!=64))
            ++family;
        if(family==n)throw std::runtime_error("Need timestamped compute queue");
        float priority=1;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;
        VkPhysicalDeviceFeatures enabled{};
        enabled.shaderStorageImageExtendedFormats=VK_TRUE;
        enabled.shaderStorageImageWriteWithoutFormat=VK_TRUE;
        VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        v12.vulkanMemoryModel=VK_TRUE;
        v12.vulkanMemoryModelDeviceScope=VK_TRUE;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        di.pNext=&v12;
        di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;di.pEnabledFeatures=&enabled;
        check(vkCreateDevice(gpu,&di,nullptr,&d),"device");
        vkGetDeviceQueue(d,family,0,&q);
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex=family;
        check(vkCreateCommandPool(d,&pi,nullptr,&pool),"command pool");
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool=pool;ai.commandBufferCount=1;
        check(vkAllocateCommandBuffers(d,&ai,&cmd),"command buffer");
        VkQueryPoolCreateInfo ti{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        ti.queryType=VK_QUERY_TYPE_TIMESTAMP;ti.queryCount=batch*stamps;
        check(vkCreateQueryPool(d,&ti,nullptr,&times),"queries");
    }
    void begin(){
        check(vkResetCommandPool(d,pool,0),"reset");
        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(cmd,&bi),"begin");
        vkCmdResetQueryPool(cmd,times,0,batch*stamps);
    }
    void finish(){
        check(vkEndCommandBuffer(cmd),"end");
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};si.commandBufferCount=1;si.pCommandBuffers=&cmd;
        check(vkQueueSubmit(q,1,&si,VK_NULL_HANDLE),"queue");check(vkQueueWaitIdle(q),"wait");
    }
    ~Device(){
        if(times)vkDestroyQueryPool(d,times,nullptr);
        if(pool)vkDestroyCommandPool(d,pool,nullptr);
        if(d)vkDestroyDevice(d,nullptr);
        if(instance)vkDestroyInstance(instance,nullptr);
    }
};
struct Mapping {
    Buffer b;
    void* ptr{};
    void init(const Api& a,size_t size){
        b.init(a,size,VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT,
               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT|VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        check(vkMapMemory(a.d,b.memory,0,size,0,&ptr),"map");
    }
    ~Mapping(){if(ptr)vkUnmapMemory(b.a->d,b.memory);}
};
}
