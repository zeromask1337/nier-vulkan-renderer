// Dedicated NieR single-device queue profiler. Request after warmup and stop before reading.
#include <vulkan/vk_layer.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>
#include <sys/stat.h>
#include <unistd.h>

#ifdef NIER_TRIAL
#include "trial.hpp"
#define TRIAL(x) x
#else
#define TRIAL(x)
#endif
namespace {
using u64=uint64_t;
using u32=uint32_t;
u64 now() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return u64(t.tv_sec)*1000000000+t.tv_nsec;
}
template<class T> const T *findNext(const void *p, VkStructureType t) {
    auto h=(const VkBaseInStructure*)p;
    while (h && h->sType!=t) h=h->pNext;
    return (const T*)h;
}
PFN_vkGetInstanceProcAddr next_i;
PFN_vkGetDeviceProcAddr next_d;
VkInstance inst;
VkDevice dev;

#define ALIASES(X) X(QueueSubmit2) X(WaitSemaphores)
#define HOOKS(X,Y) ALIASES(X) ALIASES(Y) X(QueueSubmit) X(QueuePresentKHR) \
    X(CreateCommandPool) X(DestroyCommandPool) X(ResetCommandPool) X(AllocateCommandBuffers) X(FreeCommandBuffers) \
    X(BeginCommandBuffer) X(EndCommandBuffer) X(ResetCommandBuffer) X(WaitForFences) X(AcquireNextImageKHR) \
    X(AcquireNextImage2KHR) X(DeviceWaitIdle) X(QueueWaitIdle) X(DestroyDevice) \
    X(AllocateMemory) X(CreateGraphicsPipelines) X(CreateComputePipelines)
#define INTERNAL(X) X(CreateQueryPool) X(DestroyQueryPool) X(GetQueryPoolResults) X(CmdResetQueryPool) \
    X(CmdWriteTimestamp) X(ResetQueryPool) X(ResetQueryPoolEXT)
#define DECLARE(n) PFN_vk##n real##n;
#define DECLARE_KHR(n) DECLARE(n##KHR)
HOOKS(DECLARE,DECLARE_KHR)
INTERNAL(DECLARE)
PFN_vkGetCalibratedTimestampsKHR calibrate;
std::mutex guard;
std::string dir, tag;
std::atomic<int> mode{-1}; // -1 dormant, 0 CPU, 1 outer, 2 spans, 3 detailed, 4 ends
std::vector<VkQueueFamilyProperties> families;
double period;
bool hostReset;
VkQueryPool pool;

constexpr unsigned capacity=1048576;
unsigned cursor,baseSlot,burst,frame,finish,drain,depth,lastMode,skipped,anomalies;
struct CB {
    VkCommandPool owner{};
    u32 family=0,level=0,id=0,epoch=0,submits=0;
    bool ok=false,inside=false;
};
struct Point {
    u32 slot,cb,family;
    u64 cpu;
    const char *name;
    u64 a,b,c,d,e,f,g,h;
};
struct CPU {const char *name; u64 in,out; int result; u32 tid,frame,id,q;};
struct Bind {u32 id,q,batch,idx,cb,family,level,pass;};
struct Sync {u32 id,batch,obj; const char *kind; u64 value,stages;};
struct Cal {u64 cpu,gpu,err; int result;};
std::vector<Point> pts;
std::vector<CPU> cpu;
std::vector<Bind> binds;
std::vector<Sync> syncs;
std::vector<Cal> pairs;
std::unordered_map<VkCommandPool,u32> owners;
std::unordered_map<VkCommandBuffer,CB> buffers;
std::map<VkQueue,u32> queues;
std::map<VkSemaphore,u32> sems;
std::map<VkFence,u32> fences;
u32 cbseq,seq;
template<class M,class K> u32 serial(M &m, K k) {
    if (!k) return 0;
    return m.try_emplace(k,m.size()+1).first->second;
}
VkPhysicalDevice physical;
PFN_vkGetPhysicalDeviceMemoryProperties2 memoryInfo=nullptr;
void readBudget() {
    if(!memoryInfo || dir.empty())return;
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
    budget.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
    VkPhysicalDeviceMemoryProperties2 info{};
    info.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
    info.pNext=&budget;
    memoryInfo(physical,&info);
    std::ofstream csv(dir+"/"+tag+".memory.csv");
    csv<<"id,local,size,budget,usage\n";
    for(unsigned int i=0;i<info.memoryProperties.memoryHeapCount;i++){
        auto &h=info.memoryProperties.memoryHeaps[i];
        csv<<i<<','<<(h.flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)<<','<<h.size<<','<<budget.heapBudget[i]<<','<<budget.heapUsage[i]<<'\n';
    }
}
void sampleClock() {
    if(!calibrate) return;
    VkCalibratedTimestampInfoKHR t[]={
        {VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR,nullptr,VK_TIME_DOMAIN_DEVICE_KHR},
        {VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR,nullptr,VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR}};
    u64 v[2]{},devn=0;
    auto r=calibrate(dev,2,t,v,&devn);
    pairs.push_back({v[1],v[0],devn,r});
}
// One never-recycled query per point in a one-shot primary buffer. Caller holds guard.
void mark(VkCommandBuffer c,CB &b,const char *name,u64 a=0,u64 x=0,u64 y=0,u64 d=0,u64 e=0,u64 f=0,u64 g=0,u64 h=0) {
    if(mode<=0) return;
    if(!b.ok || b.inside || cursor>=capacity) {++skipped;return;}
    u32 slot=cursor++;
    if(!hostReset) realCmdResetQueryPool(c,pool,slot,1);
    auto stamp=now();
    realCmdWriteTimestamp(c,name[2]=='+' ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,pool,slot);
    pts.push_back({slot,b.id,b.family,stamp,name,a,x,y,d,e,f,g,h});
    b.epoch=burst;
}
bool tracing() {return mode>=0 || drain;}
void record(const char*name,u64 in,u64 out,VkResult r,u32 id=0,VkQueue q=nullptr) {
    std::lock_guard lock(guard);
    if(tracing()) cpu.push_back({name,in,out,r,u32(gettid()),frame,id,serial(queues,q)});
}
void flush() {
    struct Result {u64 tick,available;};
    std::vector<Result> r(cursor-baseSlot);
    VkResult status=VK_SUCCESS;
    if(!r.empty()) status=realGetQueryPoolResults(dev,pool,baseSlot,r.size(),r.size()*sizeof(Result),
        r.data(),sizeof(Result),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
    unsigned missing=std::count_if(r.begin(),r.end(),[](auto p){return !p.available;});
    if(missing && depth++<2) {drain=2;return;}
    auto file=[&](std::string name){return std::ofstream(dir+"/"+tag+"."+name+".csv");};
    {
        auto o=file("gpu");
        o<<"slot,cb,family,record_ns,op,a,b,c,d,e,f,g,h,tick,available\n";
        for(auto &p:pts) {
            auto z=r.at(p.slot-baseSlot);
            o<<p.slot<<','<<p.cb<<','<<p.family<<','<<p.cpu<<','<<p.name<<','<<p.a<<','<<p.b<<','<<p.c<<','<<p.d<<','<<p.e<<','<<p.f<<','<<p.g<<','<<p.h<<','<<(z.available?z.tick:0)<<','<<z.available<<'\n';
        }
    }
    {
        auto o=file("cpu");
        o<<"op,in_ns,out_ns,result,tid,present,id,queue\n";
        for(auto &x:cpu) o<<x.name<<','<<x.in<<','<<x.out<<','<<x.result<<','<<x.tid<<','<<x.frame<<','<<x.id<<','<<x.q<<'\n';
    }
    {
        auto o=file("commands");
        o<<"submit,queue,batch,order,cb,family,level,occurrence\n";
        for(auto &x:binds) o<<x.id<<','<<x.q<<','<<x.batch<<','<<x.idx<<','<<x.cb<<','<<x.family<<','<<x.level<<','<<x.pass<<'\n';
    }
    {
        auto o=file("sync");
        o<<"id,batch,obj,kind,value,stages\n";
        for(auto &x:syncs) o<<x.id<<','<<x.batch<<','<<x.obj<<','<<x.kind<<','<<x.value<<','<<x.stages<<'\n';
    }
    {
        auto o=file("clock");
        o<<"mono_ns,tick,deviation_ns,result\n";
        for(auto x:pairs) o<<x.cpu<<','<<x.gpu<<','<<x.err<<','<<x.result<<'\n';
    }
    {
        auto o=file("families");
        o<<"family,flags,bits\n";
        for(u32 i=0;i<families.size();i++) o<<i<<','<<families[i].queueFlags<<','<<families[i].timestampValidBits<<'\n';
    }
    auto tmp=dir+"/"+tag+".tmp";
    std::ofstream o(tmp);
    o<<"mode,period_ns,queries,missing,skipped,errors,result,host_reset,finish_present\n";
    o<<lastMode<<','<<std::setprecision(12)<<period<<','<<r.size()<<','<<missing<<','<<skipped<<','<<anomalies<<','<<status<<','<<hostReset<<','<<finish<<'\n';
    o.close();
    readBudget();
    if(o) std::rename(tmp.c_str(),(dir+"/"+tag+".meta.csv").c_str());
}

void control() {
    std::lock_guard lock(guard);
    ++frame;
    if(mode>=0) {
        if((frame%32u)==0)sampleClock();
        if(frame>=finish || ((frame%4u)==0 && !access((dir+"/stop").c_str(),F_OK))) {
            unlink((dir+"/stop").c_str());
            finish=frame;sampleClock();mode=-1;drain=12;
        }
    } else if(drain) {
        if(!--drain) {sampleClock();flush();}
    } else if(pool && !dir.empty() && (frame%8)==0) {
        auto path=dir+"/request";
        if(access(path.c_str(),F_OK)) return;
        std::ifstream in(path);
        unsigned len=0,m=0;
        std::string name;
        bool valid=bool(in>>name>>m>>len);
        unlink(path.c_str());
        if(!valid || name.size()>64 || name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=name.npos ||
           m>1 || len<6 || len>12000) return;
        if(!access((dir+"/"+name+".meta.csv").c_str(),F_OK)) return;
        // Do not recycle slots. Command buffers created during an earlier
        // burst may be submitted long after its measurement has stopped.
        if (m && capacity-cursor<98304u) {
            std::ofstream(dir+"/"+name+".full") << (capacity-cursor) << '\n';
            return;
        }
        tag=name;
        pts.clear();binds.clear();syncs.clear();cpu.clear();pairs.clear();
        pts.reserve(131072);binds.reserve(65536);syncs.reserve(262144);cpu.reserve(262144);
        depth=skipped=anomalies=0;
        baseSlot=cursor;
        ++burst;finish=frame+len;
        lastMode=m;
        sampleClock();
        mode=m;
        std::ofstream(dir+"/"+tag+".start")<<frame<<'\n';
    }
}
VkResult VKAPI_CALL AllocateMemory(VkDevice d,const VkMemoryAllocateInfo* p,const VkAllocationCallbacks* a,VkDeviceMemory* m){
    auto t=now();auto r=realAllocateMemory(d,p,a,m);
    if(mode>=0)record("allocate",t,now(),r,u32(p->allocationSize/1024));
    return r;
}
#define PIPELINE(N) VkResult VKAPI_CALL Create##N##Pipelines(VkDevice d,VkPipelineCache c,u32 n, \
 const Vk##N##PipelineCreateInfo* p,const VkAllocationCallbacks* a,VkPipeline* m) { \
    auto t=now();auto r=realCreate##N##Pipelines(d,c,n,p,a,m); \
    if(mode>=0)record(#N,t,now(),r,n); \
    return r; }
PIPELINE(Graphics)
PIPELINE(Compute)
VkResult VKAPI_CALL CreateCommandPool(VkDevice d,const VkCommandPoolCreateInfo *p,const VkAllocationCallbacks *a,VkCommandPool *v) {
    auto r=realCreateCommandPool(d,p,a,v);
    if(!r){std::lock_guard lock(guard);owners[*v]=p->queueFamilyIndex;}
    return r;
}
void VKAPI_CALL DestroyCommandPool(VkDevice d,VkCommandPool p,const VkAllocationCallbacks *a) {
    {std::lock_guard lock(guard);
        owners.erase(p);
        std::erase_if(buffers,[=](auto &kv){return kv.second.owner==p;});
    }
    realDestroyCommandPool(d,p,a);
}
VkResult VKAPI_CALL ResetCommandPool(VkDevice d,VkCommandPool p,VkCommandPoolResetFlags f) {
    auto r=realResetCommandPool(d,p,f);
    if(!r) {std::lock_guard lock(guard);for(auto &[_,b]:buffers) if(b.owner==p) b.id=0;}
    return r;
}
VkResult VKAPI_CALL AllocateCommandBuffers(VkDevice d,const VkCommandBufferAllocateInfo *p,VkCommandBuffer *c) {
    auto r=realAllocateCommandBuffers(d,p,c);
    if(!r){
        std::lock_guard lock(guard);
        for(u32 i=0;i<p->commandBufferCount;++i) buffers[c[i]]={p->commandPool,owners.at(p->commandPool),u32(p->level)};
    }
    return r;
}
void VKAPI_CALL FreeCommandBuffers(VkDevice d,VkCommandPool p,u32 n,const VkCommandBuffer *c) {
    {std::lock_guard lock(guard);for(u32 i=0;i<n;++i)buffers.erase(c[i]);}
    realFreeCommandBuffers(d,p,n,c);
}
VkResult VKAPI_CALL ResetCommandBuffer(VkCommandBuffer c,VkCommandBufferResetFlags f) {
    auto r=realResetCommandBuffer(c,f);
    if(!r) {std::lock_guard lock(guard);buffers[c].id=0;}
    return r;
}
VkResult VKAPI_CALL BeginCommandBuffer(VkCommandBuffer c,const VkCommandBufferBeginInfo *p) {
    auto r=realBeginCommandBuffer(c,p);
    if(!r) {
        std::lock_guard lock(guard);
        auto &b=buffers[c];
        b={b.owner,b.family,b.level,++cbseq};
        b.ok=b.owner && !b.level && (p->flags&VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT)
            && b.family<families.size() && families[b.family].timestampValidBits==64 && (families[b.family].queueFlags & VK_QUEUE_GRAPHICS_BIT);
        if(mode==1 && b.ok) mark(c,b,"CB+");
    }
    return r;
}
VkResult VKAPI_CALL EndCommandBuffer(VkCommandBuffer c) {
    u32 id=0;
    if(mode>=0) {
        std::lock_guard lock(guard);
        auto &b=buffers[c];id=b.id;
        if(mode==1 && b.ok) mark(c,b,"CB-");
    }
    auto t=now();
    auto r=realEndCommandBuffer(c);
    if(id) record("endCB",t,now(),r,id);
    return r;
}
void command(u32 id,u32 q,u32 batch,u32 i,VkCommandBuffer c) {
    auto &b=buffers[c];
    if(!b.id || (b.epoch==burst && b.submits)) ++anomalies;
    binds.push_back({id,q,batch,i,b.id,b.family,b.level,++b.submits});
}
template<class T,class F> VkResult submit(VkQueue q,u32 n,const T *p,VkFence f,F call) {
    u32 id=0;
    {
        std::lock_guard lock(guard);
        if(tracing()) {
            id=++seq;
            u32 qi=serial(queues,q);
            if(f)syncs.push_back({id,0,serial(fences,f),"fence",0,0});
            for(u32 j=0;j<n;++j) {
                auto &s=p[j];
                if constexpr(std::is_same_v<T,VkSubmitInfo2>) {
                    for(u32 k=0;k<s.commandBufferInfoCount;++k) command(id,qi,j,k,s.pCommandBufferInfos[k].commandBuffer);
                    auto list=[&](u32 count,const VkSemaphoreSubmitInfo *l,const char *label){
                        for(u32 k=0;k<count;++k)
                            syncs.push_back({id,j,serial(sems,l[k].semaphore),label,l[k].value,l[k].stageMask});
                    };
                    list(s.waitSemaphoreInfoCount,s.pWaitSemaphoreInfos,"wait");
                    list(s.signalSemaphoreInfoCount,s.pSignalSemaphoreInfos,"signal");
                } else {
                    for(u32 k=0;k<s.commandBufferCount;++k) command(id,qi,j,k,s.pCommandBuffers[k]);
                    auto t=findNext<VkTimelineSemaphoreSubmitInfo>(s.pNext,VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO);
                    for(u32 k=0;k<s.waitSemaphoreCount;++k)
                        syncs.push_back({id,j,serial(sems,s.pWaitSemaphores[k]),"wait",
                            t && k<t->waitSemaphoreValueCount?t->pWaitSemaphoreValues[k]:0,s.pWaitDstStageMask[k]});
                    for(u32 k=0;k<s.signalSemaphoreCount;++k)
                        syncs.push_back({id,j,serial(sems,s.pSignalSemaphores[k]),"signal",
                            t && k<t->signalSemaphoreValueCount?t->pSignalSemaphoreValues[k]:0,VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT});
                }
            }
        }
    }
    auto t=now();
    auto r=call();
    if(id)record(std::is_same_v<T,VkSubmitInfo2>?"submit2":"submit",t,now(),r,id,q);
    return r;
}
VkResult VKAPI_CALL QueueSubmit(VkQueue q,u32 n,const VkSubmitInfo *p,VkFence f) {
    return submit(q,n,p,f,[&](){return realQueueSubmit(q,n,p,f);});
}
template<class F> u32 syncID(F f) {
    std::lock_guard lock(guard);
    if(!tracing())return 0;
    auto id=++seq;
    f(id);
    return id;
}
#define CPU_CALL(N,C) auto t=now();auto r=(C);if(id)record(N,t,now(),r,id);return r
#define SUBMIT2(S) \
VkResult VKAPI_CALL QueueSubmit2##S(VkQueue q,u32 n,const VkSubmitInfo2 *p,VkFence f) { \
    return submit(q,n,p,f,[&](){return realQueueSubmit2##S(q,n,p,f);}); } \
VkResult VKAPI_CALL WaitSemaphores##S(VkDevice d,const VkSemaphoreWaitInfo *p,u64 timeout) { \
    auto id=syncID([&](u32 x){for(u32 k=0;k<p->semaphoreCount;++k) \
        syncs.push_back({x,0,serial(sems,p->pSemaphores[k]),"hostwait",p->pValues[k],p->flags});}); \
    CPU_CALL("waitSem",realWaitSemaphores##S(d,p,timeout)); }
SUBMIT2()
SUBMIT2(KHR)
VkResult VKAPI_CALL WaitForFences(VkDevice d,u32 n,const VkFence *f,VkBool32 all,u64 timeout) {
    auto id=syncID([&](u32 x){for(u32 i=0;i<n;++i)syncs.push_back({x,0,serial(fences,f[i]),"hostfence",all,0});});
    CPU_CALL("waitFence",realWaitForFences(d,n,f,all,timeout));
}
u32 acquire(VkSemaphore sem,VkFence fence) {
    return syncID([&](u32 id){
        if(sem) syncs.push_back({id,0,serial(sems,sem),"acquire",0,0});
        if(fence) syncs.push_back({id,0,serial(fences,fence),"acqfence",0,0});
    });
}
VkResult VKAPI_CALL AcquireNextImageKHR(VkDevice d,VkSwapchainKHR s,u64 timeout,VkSemaphore sem,VkFence f,u32 *i) {
    auto id=acquire(sem,f);
    CPU_CALL("acquire",realAcquireNextImageKHR(d,s,timeout,sem,f,i));
}
VkResult VKAPI_CALL AcquireNextImage2KHR(VkDevice d,const VkAcquireNextImageInfoKHR *p,u32 *i) {
    auto id=acquire(p->semaphore,p->fence);
    CPU_CALL("acquire",realAcquireNextImage2KHR(d,p,i));
}
VkResult VKAPI_CALL DeviceWaitIdle(VkDevice d) {
    auto t=now();auto r=realDeviceWaitIdle(d);record("deviceIdle",t,now(),r);return r;
}
VkResult VKAPI_CALL QueueWaitIdle(VkQueue q) {
    auto t=now();auto r=realQueueWaitIdle(q);record("queueIdle",t,now(),r,0,q);return r;
}
VkResult VKAPI_CALL QueuePresentKHR(VkQueue q,const VkPresentInfoKHR *p) {
    auto id=syncID([&](u32 x){for(u32 k=0;k<p->waitSemaphoreCount;++k)
        syncs.push_back({x,0,serial(sems,p->pWaitSemaphores[k]),"present",0,0});});
    auto t=now();
    auto r=realQueuePresentKHR(q,p);
    if(id)record("present",t,now(),r,id,q);
    control();
    return r;
}
void VKAPI_CALL DestroyDevice(VkDevice d,const VkAllocationCallbacks *a) {
    if(d==dev && pool) {realDestroyQueryPool(d,pool,nullptr);pool=nullptr;}
    realDestroyDevice(d,a);
    dev=nullptr;
}
template<class T> T *linkInfo(const void *p, VkStructureType type) {
    auto *node = (T*)p;
    while (node && (node->sType != type || node->function != VK_LAYER_LINK_INFO))
        node = (T*)node->pNext;
    return node;
}
VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo *p, const VkAllocationCallbacks *a, VkInstance *out) {
    auto *l = linkInfo<VkLayerInstanceCreateInfo>(p->pNext,VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO);
    if (!l || !l->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
    next_i = l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    auto create = (PFN_vkCreateInstance)next_i(nullptr, "vkCreateInstance");
    auto r = create(p, a, out);
    if (!r) inst = *out;
    return r;
}
VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice gpu, const VkDeviceCreateInfo *p, const VkAllocationCallbacks *a, VkDevice *out) {
    auto *l = linkInfo<VkLayerDeviceCreateInfo>(p->pNext,VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    if (!l || !l->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
    auto gi = l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    next_d = l->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    auto create = (PFN_vkCreateDevice)gi(inst,"vkCreateDevice");
    VkDeviceCreateInfo ci=*p;
    const char *extension=nullptr;
    auto enumerate=(PFN_vkEnumerateDeviceExtensionProperties)gi(inst,"vkEnumerateDeviceExtensionProperties");
    physical=gpu;
    auto properties=(PFN_vkGetPhysicalDeviceProperties)gi(inst,"vkGetPhysicalDeviceProperties");
    auto info=(PFN_vkGetPhysicalDeviceQueueFamilyProperties)gi(inst,"vkGetPhysicalDeviceQueueFamilyProperties");
    VkPhysicalDeviceProperties props{};
    properties(gpu,&props);
    period=props.limits.timestampPeriod;
    u32 n=0;
    info(gpu,&n,nullptr);
    families.resize(n);
    info(gpu,&n,families.data());
    enumerate(gpu,nullptr,&n,nullptr);
    std::vector<VkExtensionProperties> exts(n);
    if(!enumerate(gpu,nullptr,&n,exts.data())) {
        for(auto &e:exts) {
            if(!strcmp(e.extensionName,VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)){
                memoryInfo=(PFN_vkGetPhysicalDeviceMemoryProperties2)gi(inst,"vkGetPhysicalDeviceMemoryProperties2");
                if(!memoryInfo) memoryInfo=(PFN_vkGetPhysicalDeviceMemoryProperties2)gi(inst,"vkGetPhysicalDeviceMemoryProperties2KHR");
            }
            if(!strcmp(e.extensionName,VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME))
                extension=VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
            else if(!extension && !strcmp(e.extensionName,VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME))
                extension=VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME;
        }
    }
    std::vector<const char*> names;
    for(u32 k=0;k<p->enabledExtensionCount;++k) {
        auto s=p->ppEnabledExtensionNames[k];
        names.push_back(s);
        if(!strcmp(s,VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME) ||
           !strcmp(s,VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME)) extension=nullptr;
    }
    if(extension) {
        names.push_back(extension);ci.enabledExtensionCount=names.size();ci.ppEnabledExtensionNames=names.data();
    }
    auto r=create(gpu,&ci,a,out);
    if(!r) {
        dev=*out;
        TRIAL(trial::init(dev,next_d);)
#define GET(n) real##n=(PFN_vk##n)next_d(*out,"vk" #n);
#define GET_KHR(n) GET(n##KHR)
        HOOKS(GET,GET_KHR)
        INTERNAL(GET)
        calibrate=(PFN_vkGetCalibratedTimestampsKHR)next_d(dev,"vkGetCalibratedTimestampsKHR");
        if(!calibrate)calibrate=(PFN_vkGetCalibratedTimestampsKHR)next_d(dev,"vkGetCalibratedTimestampsEXT");
        auto core=findNext<VkPhysicalDeviceVulkan12Features>(p->pNext,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES);
        auto ext=findNext<VkPhysicalDeviceHostQueryResetFeatures>(p->pNext,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES);
        if(!realResetQueryPool)realResetQueryPool=realResetQueryPoolEXT;
        hostReset=realResetQueryPool && ((core && core->hostQueryReset)||(ext && ext->hostQueryReset));
        const char *env=std::getenv("NIER_GAP_DIR");
        if(env && *env=='/') dir=env;
        VkQueryPoolCreateInfo qc{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,nullptr,0,VK_QUERY_TYPE_TIMESTAMP,capacity,0};
        if(!dir.empty() && realCreateQueryPool(dev,&qc,nullptr,&pool)==VK_SUCCESS) {
            if(hostReset)realResetQueryPool(dev,pool,0,capacity);
            std::fprintf(stderr,"NieR clock ready. Period %g ns, calibration %d, host reset %d.\n",period,!!calibrate,hostReset);
        } else std::fprintf(stderr,"NieR clock disabled.\n");
    }
    return r;
}
#define MATCH_KHR(n) MATCH(n##KHR)
#define MATCH(name) if (!strcmp(s,"vk" #name)) return (PFN_vkVoidFunction)name;
PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice d, const char *s) {
    MATCH(GetDeviceProcAddr)
    auto real = next_d(d,s);
    if (!real) return nullptr;
    HOOKS(MATCH,MATCH_KHR)
    return real;
}
PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance i, const char *s) {
    MATCH(GetInstanceProcAddr) MATCH(GetDeviceProcAddr) MATCH(CreateInstance) MATCH(CreateDevice)
    if (!next_i || !i) return nullptr;
    auto real = next_i(i,s);
    if (!real) return nullptr;
    HOOKS(MATCH,MATCH_KHR)
    return real;
}
}
extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v) {
    if (v->loaderLayerInterfaceVersion < 2) return VK_ERROR_INITIALIZATION_FAILED;
    v->loaderLayerInterfaceVersion = 2;
    v->pfnGetInstanceProcAddr = GetInstanceProcAddr;
    v->pfnGetDeviceProcAddr = GetDeviceProcAddr;
    v->pfnGetPhysicalDeviceProcAddr = nullptr;
    return VK_SUCCESS;
}
