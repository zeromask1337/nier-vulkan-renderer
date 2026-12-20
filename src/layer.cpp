// Explicit Proton-side Vulkan bridge. The renderer never owns the application's
// queues, swapchain, memory, descriptors, command buffers or synchronization.
#include <vulkan/vk_layer.h>
#include <cstdio>
#include <cstdlib>
#include <cinttypes>
#include <memory>
#include <shared_mutex>
#include <unistd.h>
#include "renderer.hpp"

namespace {
using namespace nvr;
bool selected() {
    auto env=[](const char* key,const char* value) {
        const char* s=getenv(key);
        return s && !strcmp(s,value);
    };
    if(!env("SteamAppId","524220") || !env("NIER_VK_RENDERER","depth")) return false;
    char cmd[4096]{};
    auto* f=fopen("/proc/self/cmdline","rb");
    if(!f) return false;
    auto n=fread(cmd,1,sizeof(cmd)-1,f);
    fclose(f);
    if(!n) return false;
    const char* base=cmd;
    for(auto* c=cmd;*c;c++) if(*c=='/' || *c=='\\') base=c+1;
    return !strcasecmp(base,"NieRAutomata.exe");
}

#define INTERCEPT(X) X(CreateGraphicsPipelines) X(DestroyPipeline) X(CmdBindPipeline) \
    X(BeginCommandBuffer) X(CmdBeginRendering) X(CmdEndRendering) \
    X(CmdBeginRenderingKHR) X(CmdEndRenderingKHR) X(CmdDrawIndexed) X(DestroyDevice) \
    X(QueuePresentKHR)
struct Instance {
    VkInstance instance{};
    PFN_vkGetInstanceProcAddr next{};
    bool enabled{};
};
struct Device {
    PFN_vkGetDeviceProcAddr next{};
#define DECLARE(name) PFN_vk##name name{};
    INTERCEPT(DECLARE)
#undef DECLARE
    std::unique_ptr<Renderer> backend;
    std::atomic_uint64_t frames{};
#ifdef NVR_LAB
    std::string control;
    FILE* timings{};
    ~Device() { if(timings) fclose(timings); }
#endif
    void report() const {
        auto& s=backend->stats;
        fprintf(stderr,"NVR depth frames=%" PRIu64 " programs=%" PRIu64 " failures=%" PRIu64
            " scopes=%" PRIu64 " binds=%" PRIu64 " indexed=%" PRIu64 "/%" PRIu64 "/%" PRIu64 "\n",
            frames.load(),s.built.load(),s.failed.load(),s.passes.load(),s.switches.load(),
            s.draws[0].load(),s.draws[1].load(),s.draws[2].load());
    }
};
template<class T> void* key(T obj) {
    // All dispatchable objects within a Vulkan layer share the dispatch table
    // of their parent instance (physical devices) or device (queues, commands).
    void* table{};
    memcpy(&table,obj,sizeof(table));
    return table;
}
std::shared_mutex registry;
std::unordered_map<void*,Instance> instances;
std::unordered_map<void*,std::unique_ptr<Device>> devices;
std::atomic<PFN_vkGetInstanceProcAddr> bootstrap{};
template<class T> Instance instance(T handle) {
    std::shared_lock lock(registry);
    auto it=instances.find(key(handle));
    return it==instances.end()?Instance{}:it->second;
}
template<class T> Device* lookup(T handle) {
    // Vulkan externally synchronizes destruction with use of child objects.
    std::shared_lock lock(registry);
    auto it=devices.find(key(handle));
    return it==devices.end()?nullptr:it->second.get();
}

VkResult VKAPI_CALL CreateGraphicsPipelines(VkDevice d,VkPipelineCache cache,uint32_t n,
        const VkGraphicsPipelineCreateInfo* info,const VkAllocationCallbacks* alloc,VkPipeline* out) {
    auto* v=lookup(d);
    auto result=v->CreateGraphicsPipelines(d,cache,n,info,alloc,out);
    if(result==VK_SUCCESS && v->backend) for(uint32_t i=0;i<n;++i) {
        auto target=classify(info[i]);
#ifdef NVR_LAB
        auto& p=info[i];
        if(p.pMultisampleState && p.pMultisampleState->rasterizationSamples==8 && p.stageCount==2 &&
           p.pStages && p.pStages[1].pNext) {
            auto* m=static_cast<const VkShaderModuleCreateInfo*>(p.pStages[1].pNext);
            if(m->sType==VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO && m->pCode &&
               digest(m->pCode,m->codeSize).data()==fragmentId) {
                fprintf(stderr,"NVR candidate %u flags=%u pnext",unsigned(target.stream),p.flags);
                for(auto* h=(const VkBaseInStructure*)p.pNext;h;h=h->pNext) fprintf(stderr," %d",int(h->sType));
                for(unsigned j=0;j<2;j++) {
                    auto& s=p.pStages[j];
                    fprintf(stderr," stage=%u flags=%u constants=%u",s.stage,s.flags,
                        s.pSpecializationInfo?s.pSpecializationInfo->mapEntryCount:0);
                    for(auto* h=(const VkBaseInStructure*)s.pNext;h;h=h->pNext) fprintf(stderr," %d",int(h->sType));
                }
                fprintf(stderr,"\n");
            }
        }
#endif
        v->backend->prepare(out[i],target,info[i]);
    }
    return result;
}
void VKAPI_CALL DestroyPipeline(VkDevice d,VkPipeline h,const VkAllocationCallbacks* alloc) {
    auto* v=lookup(d);
    if(v->backend) v->backend->forget(h);
    v->DestroyPipeline(d,h,alloc);
}
VkResult VKAPI_CALL BeginCommandBuffer(VkCommandBuffer cmd,const VkCommandBufferBeginInfo* info) {
    auto* v=lookup(cmd);
    if(v->backend) v->backend->cancel(cmd);
    return v->BeginCommandBuffer(cmd,info);
}
#define RENDERING(suffix) \
void VKAPI_CALL CmdBeginRendering##suffix(VkCommandBuffer cmd,const VkRenderingInfo* info) { \
    auto* v=lookup(cmd); \
    v->CmdBeginRendering##suffix(cmd,info); \
    if(v->backend) v->backend->begin(cmd,*info); \
} \
void VKAPI_CALL CmdEndRendering##suffix(VkCommandBuffer cmd) { \
    auto* v=lookup(cmd); \
    if(v->backend) v->backend->end(cmd); \
    v->CmdEndRendering##suffix(cmd); \
}
RENDERING()
RENDERING(KHR)
#undef RENDERING
void VKAPI_CALL CmdBindPipeline(VkCommandBuffer cmd,VkPipelineBindPoint point,VkPipeline p) {
    auto* v=lookup(cmd);
    if(v->backend) v->backend->bind(cmd,point,p);
    else v->CmdBindPipeline(cmd,point,p);
}
void VKAPI_CALL CmdDrawIndexed(VkCommandBuffer cmd,uint32_t count,uint32_t instances,
                              uint32_t first,int32_t offset,uint32_t base) {
    auto* v=lookup(cmd);
    if(v->backend) v->backend->draw(cmd,{count,instances,first,offset,base});
    else v->CmdDrawIndexed(cmd,count,instances,first,offset,base);
}
VkResult VKAPI_CALL QueuePresentKHR(VkQueue queue,const VkPresentInfoKHR* info) {
    auto* v=lookup(queue);
    if(v->backend) {
        auto frame=++v->frames;
        if(frame==240 || frame%3600==0) v->report();
#ifdef NVR_LAB
        auto& b=*v->backend;
        if(v->timings) {
            auto& s=b.stats;
            timespec t{};clock_gettime(CLOCK_MONOTONIC,&t);
            fprintf(v->timings,"%" PRIu64 ",%lld,%d,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n",
                frame,1000000000LL*t.tv_sec+t.tv_nsec,int(b.enabled.load()),s.built.load(),s.failed.load(),
                s.draws[0].load(),s.draws[1].load(),s.draws[2].load());
            if(frame%16==0) fflush(v->timings);
        }
        if(frame%8==0 && !v->control.empty()) {
            if(auto* f=fopen(v->control.c_str(),"r")) {
                int value=fgetc(f);
                if(value=='0' || value=='1') b.enabled=value=='1';
                fclose(f);
            }
        }
#endif
    }
    return v->QueuePresentKHR(queue,info);
}
void VKAPI_CALL DestroyDevice(VkDevice d,const VkAllocationCallbacks* alloc) {
    std::unique_ptr<Device> v;
    {
        std::unique_lock lock(registry);
        auto it=devices.find(key(d));
        v=std::move(it->second);
        devices.erase(it);
    }
    if(v->backend) v->report();
    v->backend.reset();
    v->DestroyDevice(d,alloc);
}
template<class T> T* chain(const void* ptr,VkStructureType type) {
    auto* c=(T*)ptr;
    while(c && (c->sType!=type || c->function!=VK_LAYER_LINK_INFO)) c=(T*)c->pNext;
    return c;
}
VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo* info,const VkAllocationCallbacks* alloc,VkInstance* out) {
    auto* l=chain<VkLayerInstanceCreateInfo>(info->pNext,VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO);
    if(!l || !l->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
    auto get=l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    bootstrap=get;
    l->u.pLayerInfo=l->u.pLayerInfo->pNext;
    auto create=(PFN_vkCreateInstance)get(nullptr,"vkCreateInstance");
    auto result=create(info,alloc,out);
    if(!result) {
        try {
            std::unique_lock lock(registry);
            instances.emplace(key(*out),Instance{*out,get,selected()});
        } catch(...) {
            ((PFN_vkDestroyInstance)get(*out,"vkDestroyInstance"))(*out,alloc);
            return VK_ERROR_OUT_OF_HOST_MEMORY;
        }
    }
    return result;
}
void VKAPI_CALL DestroyInstance(VkInstance i,const VkAllocationCallbacks* alloc) {
    auto get=instance(i).next;
    {
        std::unique_lock lock(registry);
        instances.erase(key(i));
    }
    ((PFN_vkDestroyInstance)get(i,"vkDestroyInstance"))(i,alloc);
}
bool supported(Instance parent,VkPhysicalDevice gpu) {
    if(!parent.enabled) return false;
    auto get=(PFN_vkGetPhysicalDeviceProperties2)parent.next(parent.instance,"vkGetPhysicalDeviceProperties2");
    if(!get) return false;
    VkPhysicalDeviceFloatControlsProperties fp{};
    fp.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES;
    VkPhysicalDeviceProperties2 info{};
    info.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;info.pNext=&fp;
    get(gpu,&info);
    auto& p=info.properties;
    return p.vendorID==0x10de && p.deviceID==0x17c8 &&
        p.driverVersion==((580u<<22)|(196u<<14)|(11u<<6)) && fp.shaderSignedZeroInfNanPreserveFloat32 &&
        p.apiVersion>=VK_API_VERSION_1_2 && p.limits.maxUniformBufferRange>=65536;
}
VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice gpu,const VkDeviceCreateInfo* info,
        const VkAllocationCallbacks* alloc,VkDevice* out) {
    auto* l=chain<VkLayerDeviceCreateInfo>(info->pNext,VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    if(!l || !l->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
    auto parent=instance(gpu);
    auto gdpa=l->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    auto gi=l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    l->u.pLayerInfo=l->u.pLayerInfo->pNext;
    auto create=(PFN_vkCreateDevice)gi(parent.instance,"vkCreateDevice");
    auto result=create(gpu,info,alloc,out);
    if(result) return result;
    try {
        auto v=std::make_unique<Device>();
        v->next=gdpa;
#define GET(name) v->name=(PFN_vk##name)gdpa(*out,"vk" #name);
        INTERCEPT(GET)
#undef GET
        if(supported(parent,gpu)) {
            Dispatch api{v->CreateGraphicsPipelines,v->DestroyPipeline,
                (PFN_vkCreateShaderModule)gdpa(*out,"vkCreateShaderModule"),
                (PFN_vkDestroyShaderModule)gdpa(*out,"vkDestroyShaderModule"),
                v->CmdBindPipeline,v->CmdDrawIndexed};
            if(api.create && api.destroy && api.module && api.release && api.bind && api.draw) {
                v->backend=std::make_unique<Renderer>(*out,api);
                fprintf(stderr,"NVR depth renderer ready.\n");
#ifdef NVR_LAB
                if(auto* dir=getenv("NVR_LAB_DIR")) {
                    v->control=std::string(dir)+"/enable";
                    auto csv=std::string(dir)+"/render-"+std::to_string(getpid())+".csv";
                    v->timings=fopen(csv.c_str(),"w");
                    if(v->timings) fprintf(v->timings,"frame,ns,enabled,programs,failed,rigid,instanced,skinned\n");
                }
#endif
            }
        } else if(parent.enabled) fprintf(stderr,"NVR unsupported device or driver, using bridge.\n");
        std::unique_lock lock(registry);
        devices.emplace(key(*out),std::move(v));
    } catch(...) {
        ((PFN_vkDestroyDevice)gdpa(*out,"vkDestroyDevice"))(*out,alloc);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    return VK_SUCCESS;
}
#define MATCH(n) if(!strcmp(name,"vk" #n)) return (PFN_vkVoidFunction)n;
PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice d,const char* name) {
    MATCH(GetDeviceProcAddr)
    if(!d) return nullptr;
    auto* v=lookup(d);
    if(!v) return nullptr;
    auto fn=v->next(d,name);
    if(!fn) return nullptr;
    MATCH(DestroyDevice)
    if(v->backend) { INTERCEPT(MATCH) }
    return fn;
}
PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance i,const char* name) {
    MATCH(GetInstanceProcAddr) MATCH(GetDeviceProcAddr) MATCH(CreateInstance)
    if(!i) {
        auto get=bootstrap.load();
        return get?get(i,name):nullptr;
    }
    auto parent=instance(i);
    if(!parent.next) return nullptr;
    auto fn=parent.next(i,name);
    if(!fn) return nullptr;
    MATCH(CreateDevice) MATCH(DestroyInstance) MATCH(DestroyDevice)
    if(parent.enabled) { INTERCEPT(MATCH) }
    return fn;
}
}
extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface* p) {
    if(p->loaderLayerInterfaceVersion<2) return VK_ERROR_INITIALIZATION_FAILED;
    p->loaderLayerInterfaceVersion=2;
    p->pfnGetInstanceProcAddr=GetInstanceProcAddr;
    p->pfnGetDeviceProcAddr=GetDeviceProcAddr;
    p->pfnGetPhysicalDeviceProcAddr=nullptr;
    return VK_SUCCESS;
}
