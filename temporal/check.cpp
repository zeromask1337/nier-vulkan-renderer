// Standalone synthetic input, GPU time and history reset tests. No game required.
#include "motion.hpp"
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <fstream>
#include <cstring>

using namespace nvr::fsr;
namespace {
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
using H=_Float16;
struct Color {H r,g,b,a;};
struct Flow {H x,y;};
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
// Check the same GPU camera reconstruction and external output path used by
// the game, including both view-space Z signs and a history discontinuity.
void cameraTest(Device& vk) {
    Api api(vk.d,vk.mem,vkGetDeviceProcAddr);
    constexpr Size input{160,96},display{256,144};
    constexpr size_t count=input.x*input.y;
    Image hdr;
    constexpr auto fmt=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    hdr.init(api,display,fmt);
    Graph g(api,input,display,fmt,hdr.view);
    Motion motion(api,g);
    Mapping read;
    read.init(api,count*8+display.x*display.y*4);
    Camera c{};
    c[0]=c[5]=c[10]=c[15]=1;
    c[16]=1.25f;c[21]=2;c[27]=-.100001f;
    const float eye=10;
    auto cmd=vk.cmd;
    auto get=[&](Image& src,unsigned offset) {
        VkBufferImageCopy copy{};
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        copy.imageExtent={src.size.x,src.size.y,1};
        copy.bufferOffset=offset;
        src.transition(cmd,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        vkCmdCopyImageToBuffer(cmd,src.handle,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,read.b.handle,1,&copy);
        src.transition(cmd,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL);
    };
    for(unsigned t=0;t<6;t++) {
        c[30]=t<3?1.f:-1.f;
        c[26]=c[30]*1.00001f;
        c[3]=11;c[7]=-3;c[11]=33;
        auto old=c;
        old[3]+=.4f;old[7]+=.5f;
        Parameters p{};
        p.reset=t%3==0;p.jitter=jitter(t,phases(input,display));
        if(!validCamera(c)||!validCamera(old))throw std::runtime_error("Valid camera rejected");
        auto invalid=c;
        invalid[0]=std::numeric_limits<float>::quiet_NaN();
        if(validCamera(invalid))throw std::runtime_error("NaN accepted");
        invalid=c;invalid[21]=0;
        if(validCamera(invalid))throw std::runtime_error("Singular camera accepted");
        const auto matrix=transform(c,old,input,p);
        vk.begin();g.begin(cmd);
        if(!t) {
            for(auto* s:{&motion.distance,&motion.objects,&hdr})
                s->transition(cmd,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL);
            motion.objects.clear(cmd);
        }
        VkClearColorValue z{{(eye-.1f)/9999.9f,0,0,0}},rgb{{.3f,.6f,.2f,1}};
        motion.distance.clear(cmd,z);
        g.color.clear(cmd,rgb);
        api.barrier(cmd);
        motion.run(cmd,matrix);
        g.run(cmd,p);
        get(g.depth,0);get(g.motion,count*4);get(hdr,count*8);
        vk.finish();
        auto* depth=static_cast<float*>(read.ptr);
        auto* flow=reinterpret_cast<Flow*>(depth+count);
        for(size_t i=0;i<count;++i) {
            auto f=flow[i];
            float dx=p.reset?0.f:.025f,dy=p.reset?0.f:-.05f;
            if(!(std::abs(depth[i]-.9900099f)<.000001f &&
                 std::abs(float(f.x)-dx)<.00005f && std::abs(float(f.y)-dy)<.00005f))
                throw std::runtime_error("Depth, jitter removal or flow mismatch");
        }
        auto* packed=reinterpret_cast<uint32_t*>(flow+count);
        for(size_t i=0;i<display.x*display.y;i++)
            if(!(packed[i]&2047u) || !(packed[i]>>22) || !((packed[i]>>11)&2047u))
                throw std::runtime_error("Unwritten external HDR sample");
    }
    std::puts("PASS GPU camera reprojection, translated view, signed Z, reset, jitter and direct HDR output");
}
void run(Device& vk, Size render, Size display,unsigned batches,const char* path) {
    Api api(vk.d,vk.mem,vkGetDeviceProcAddr);
    Graph g(api,render,display);
    std::printf("GPU %s, input %ux%u, display %ux%u, phases %u, images %.2f MiB\n",
        vk.props.deviceName,render.x,render.y,display.x,display.y,phases(render,display),g.imageBytes()/1048576.);
    size_t count=size_t(render.x)*render.y;
    size_t dst=size_t(display.x)*display.y;
    Mapping host;
    host.init(api,std::max(count*16,dst*8));
    auto* c=(Color*)host.ptr;
    auto* z=(float*)(c+count);
    auto* v=(Flow*)(z+count);
    auto cmd=vk.cmd;
    auto upload=[&](Image& image,size_t offset) {
        VkBufferImageCopy copy{};
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        copy.imageExtent={render.x,render.y,1};
        copy.bufferOffset=offset;
        image.transition(cmd,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdCopyBufferToImage(cmd,host.b.handle,image.handle,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
        image.transition(cmd,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL);
    };
    std::vector<Color> first,prev;
    size_t changed=0,unstable=0;
    for(unsigned t=0;t<=18;++t) {
        size_t k=t==18?0:t;
        Parameters p{};
        p.jitter=jitter(k,phases(render,display));p.reset=!k;
        float edge=.43f+float(k)*2/render.x;
        for(uint32_t y=0;y<render.y;++y)for(uint32_t x=0;x<render.x;++x) {
            size_t i=size_t(y)*render.x+x;
            const float u=(x+.5f-p.jitter.x)/render.x,h=(y+.5f-p.jitter.y)/render.y;
            const bool fg=u<edge+0.02f*(h-.5f);
            const float grid=(unsigned((u+1-edge)*render.x/3)^unsigned(h*render.y/4))&1u ? .2f : .03f;
            c[i]=fg?Color{H(1.25f+grid),H(.05f),H(.1f),H(1)}:
                    Color{H(.02f),H(.5f),H(.1f+.25f*h),H(1)};
            z[i]=fg?.9f:.996f;
            v[i]={H(fg?-2.f/render.x:0.f),H(0)};
        }
        vk.begin();g.begin(cmd);
        upload(g.color,0);upload(g.depth,count*8);upload(g.motion,count*12);
        g.run(cmd,p);
        VkBufferImageCopy r{};
        r.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        r.imageExtent={display.x,display.y,1};
        g.output.transition(cmd,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        vkCmdCopyImageToBuffer(cmd,g.output.handle,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,host.b.handle,1,&r);
        g.output.transition(cmd,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL);
        vk.finish();
        double red=0,green=0;
        size_t nr=0,ng=0;
        for(size_t i=0;i<dst;++i) {
            auto a=c[i];
            if(!std::isfinite(float(a.r))||!std::isfinite(float(a.g))||!std::isfinite(float(a.b)))
                throw std::runtime_error("Non-finite FSR output at "+std::to_string(i));
            float u=(float(i%display.x)+.5f)/display.x;
            if(u>0.1f&&u<.35f){red+=a.r;nr++;}
            if(u>.75f&&u<.95f){green+=a.g;ng++;}
            if(k && u>edge-.025f && u<edge+.025f && std::abs(float(a.r)-float(prev[i].r))>.7f)changed++;
            if(k && u>.8f && std::abs(float(a.g)-float(prev[i].g))>.04f)unstable++;
        }
        red/=nr;green/=ng;
        if(!k)std::printf("Frame %u mean foreground %.5f, background %.5f\n",t,red,green);
        if(red<1.2 || red>1.52 || std::abs(green-.5)>.02)throw std::runtime_error("Incorrect HDR reconstruction");
        if(t==0)first.assign(c,c+dst);
        if(t==18 && std::memcmp(first.data(),c,dst*sizeof(Color)))
            throw std::runtime_error("History survived reset");
        // Compare accumulated history across filter variants. The following
        // reset frame deliberately carries no history and masks differences.
        if(path && t==17) {
            std::ofstream out(path,std::ios::binary);
            out.write((const char*)c,dst*sizeof(Color));
            if(!out)throw std::runtime_error("Output write failed");
        }
        prev.assign(c,c+dst);
    }
    std::printf("Moving edge changes %zu, unstable flat pixels %zu, reset bit-identical\n",changed,unstable);
    if(changed<display.y*4 || unstable>dst/50)throw std::runtime_error("Moving edge or stable field failed");
    std::array<std::vector<double>,Device::stamps> samples;
    for(unsigned b=0;b<=batches;++b) {
        vk.begin();
        for(unsigned j=0;j<Device::batch;++j) {
            Parameters p{};p.jitter=jitter(0,phases(render,display));
            g.begin(cmd);g.run(cmd,p,vk.times,j*Device::stamps);
        }
        vk.finish();
        uint64_t ticks[Device::batch][Device::stamps];
        check(vkGetQueryPoolResults(vk.d,vk.times,0,Device::batch*Device::stamps,
              sizeof(ticks),ticks,sizeof(uint64_t),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT),"query read");
        if(!b)continue;
        for(auto& row:ticks) {
            constexpr unsigned last=Device::stamps-1;
            double scale=double(vk.props.limits.timestampPeriod)/1e6;
            for(unsigned j=0;j<last;++j)samples[j].push_back((row[j+1]-row[j])*scale);
            samples[last].push_back((row[last]-row[0])*scale);
        }
    }
    for(unsigned i=0;i<samples.size();++i) {
        auto& s=samples[i];if(s.empty())continue;
        std::sort(s.begin(),s.end());
        const char* name=i==0?"setup":i==8?"total":stages[i-1].name;
        std::printf("%-26s n=%3zu mean=%7.4f p50=%7.4f p95=%7.4f p99=%7.4f ms\n",name,s.size(),
            std::accumulate(s.begin(),s.end(),0.)/s.size(),s[s.size()/2],s[95*s.size()/100],s[99*s.size()/100]);
    }
}
}
int main(int argc,char** argv)try {
    auto number=[&](int arg,uint32_t def){
        if(argc<=arg)return def;
        char* end=nullptr;unsigned long n=std::strtoul(argv[arg],&end,10);
        if(*end || n>8192)throw std::invalid_argument("Invalid numeric argument");
        return uint32_t(n);
    };
    Device vk;vk.create();
    cameraTest(vk);
    run(vk,{number(1,1712),number(2,960)},{number(3,2560),number(4,1440)},number(5,12),argc>6?argv[6]:nullptr);
    return 0;
}catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL %s\n",e.what());return 1;
}

