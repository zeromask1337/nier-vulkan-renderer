// Diagnostic observer for this game's x64 DXVK legacy descriptor model.
// Follow CPU-written constant buffers only; never map a new range or copy from a GPU.
namespace route {
using Size=VkDeviceSize;
struct Memory {Size bytes=0,base=0,size=0; const uint8_t* addr=nullptr;};
struct Binding {VkDeviceMemory mem;Size base;};
std::mutex mu;
std::unordered_map<VkDeviceMemory,Memory> maps;
std::unordered_map<VkBuffer,Binding> bound;
VkPhysicalDeviceMemoryProperties props{};
FILE* file=nullptr;
uint32_t prevFrame=~0u, attempts=0, stride=6;
Size shape=256;
uint32_t slot=1;
std::atomic<uint32_t> next{0};

void init(VkPhysicalDevice gpu, PFN_vkGetInstanceProcAddr gi){
    auto path=getenv("NIER_OBSERVER_ROUTE");
    auto info=(PFN_vkGetPhysicalDeviceMemoryProperties)gi(inst,"vkGetPhysicalDeviceMemoryProperties");
    if(path && *path=='/' && info) {
        info(gpu,&props);
        file=fopen(path,"a");
        if(file) setvbuf(file,nullptr,_IOLBF,0);
    }
}
void read(uint32_t f,uint32_t n,const VkWriteDescriptorSet* w) {
    std::lock_guard lock(mu);
    if(f<next.load(std::memory_order_relaxed))return;
    if(f!=prevFrame){prevFrame=f;attempts=0;}
    for(uint32_t i=0;i<n;++i) {
        if(w[i].descriptorType!=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER || w[i].descriptorCount!=1)continue;
        auto& b=*w[i].pBufferInfo;
        if(!b.buffer || b.range<128 || (shape && (b.range!=shape || w[i].dstBinding!=slot)))continue;
        auto it=bound.find(b.buffer);
        if(it==bound.end())continue;
        auto m=maps.find(it->second.mem);
        if(m==maps.end())continue;
        auto& r=m->second;
        if(!r.addr || r.size<128 || it->second.base>r.bytes || b.offset>r.bytes-it->second.base)continue;
        Size off=it->second.base+b.offset;
        if(off<r.base || off-r.base>r.size-128)continue;
        if(++attempts>256){next=f+stride;return;}
        float c[32];std::memcpy(c,r.addr+(off-r.base),sizeof c);
        if(!(c[16]>.01f && c[21]>.01f && std::abs(std::abs(c[30])-1.f)<.0001f &&
             std::abs(c[27]+.100001f)<.0001f && std::abs(c[26]*c[30]-1.00001f)<.0001f &&
             std::abs(c[31])<1e-5f && std::abs(c[18])+std::abs(c[22])<.001f)) continue;
        bool valid=true;
        for(float t:c)valid&=std::isfinite(t)&&std::abs(t)<1.e6f;
        double x[3]{};
        for(int j=0;j<3;j++){
            for(int k=0;k<3;k++)x[j]-=double(c[4*k+j])*c[4*k+3];
            for(int k=0;k<=j;k++){
                double dot=0;
                for(int l=0;l<3;l++)dot+=double(c[4*j+l])*c[4*k+l];
                valid&=std::abs(dot-double(j==k))<.002;
            }
        }
        if(!valid)continue;
        if(!prevFrame) {
            shape=b.range;slot=w[i].dstBinding;
            fprintf(stderr,"NVR bench camera at %u, %llu bytes.\n",slot,(unsigned long long)shape);
        }
        fprintf(file,"%u,%.4f,%.4f,%.4f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n",
                f,x[0],x[1],x[2],c[0],c[1],c[2],c[8]*c[30],c[9]*c[30],c[10]*c[30]);
        next=f+stride;
        return;
    }
}
}
VkResult VKAPI_CALL AllocateMemory(VkDevice d,const VkMemoryAllocateInfo* p,const VkAllocationCallbacks* a,VkDeviceMemory* m){
    auto r=realAllocateMemory(d,p,a,m);
    if(!r && route::file && p->memoryTypeIndex<route::props.memoryTypeCount &&
       (route::props.memoryTypes[p->memoryTypeIndex].propertyFlags&VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)){
        std::lock_guard lock(route::mu);route::maps[*m]={p->allocationSize};
    }
    return r;
}
void VKAPI_CALL FreeMemory(VkDevice d,VkDeviceMemory m,const VkAllocationCallbacks* a) {
    {std::lock_guard lock(route::mu);route::maps.erase(m);}
    realFreeMemory(d,m,a);
}
VkResult VKAPI_CALL MapMemory(VkDevice d,VkDeviceMemory m,VkDeviceSize o,VkDeviceSize s,VkMemoryMapFlags f,void** pp){
    auto ret=realMapMemory(d,m,o,s,f,pp);
    if(!ret && route::file){
        std::lock_guard lock(route::mu);
        auto it=route::maps.find(m);
        if(it!=route::maps.end()){
            auto& r=it->second;r.addr=static_cast<const uint8_t*>(*pp);r.base=o;r.size=s==VK_WHOLE_SIZE?r.bytes-o:s;
        }
    }
    return ret;
}
void VKAPI_CALL UnmapMemory(VkDevice d,VkDeviceMemory m){
    {std::lock_guard lock(route::mu);auto it=route::maps.find(m);if(it!=route::maps.end())it->second.addr=nullptr;}
    realUnmapMemory(d,m);
}
VkResult VKAPI_CALL BindBufferMemory(VkDevice d,VkBuffer b,VkDeviceMemory m,VkDeviceSize o){
    auto ret=realBindBufferMemory(d,b,m,o);
    if(!ret && route::file){
        std::lock_guard lock(route::mu);if(route::maps.count(m))route::bound[b]={m,o};
    }
    return ret;
}
void VKAPI_CALL DestroyBuffer(VkDevice d,VkBuffer b,const VkAllocationCallbacks* a) {
    {std::lock_guard lock(route::mu);route::bound.erase(b);}
    realDestroyBuffer(d,b,a);
}
void VKAPI_CALL UpdateDescriptorSets(VkDevice d,uint32_t n,const VkWriteDescriptorSet* w,uint32_t m,const VkCopyDescriptorSet* c){
    auto f=frame.load(std::memory_order_relaxed);
    if(route::file && f>=route::next.load(std::memory_order_relaxed))route::read(f,n,w);
    realUpdateDescriptorSets(d,n,w,m,c);
}
