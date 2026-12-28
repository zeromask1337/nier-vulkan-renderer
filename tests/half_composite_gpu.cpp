// Differential test for the production composite pipeline. Only synthetic
// data enters the test. The "full" reference is the fullscreen composite
// of the same half-grid fog, not the game's original particle material.
#include "particle_half_target.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
using namespace nvr::particle_half;
constexpr uint32_t W=2560,H=1440;
constexpr VkExtent2D full{W,H},half{W/2,H/2};
constexpr VkFormat fogFormat=VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat depthFormat=VK_FORMAT_R32_SFLOAT;
constexpr VkFormat hdrFormat=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
constexpr VkFormat dsFormat=VK_FORMAT_D24_UNORM_S8_UINT;
constexpr auto colorLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
constexpr auto dsLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
constexpr auto readLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
constexpr auto copyLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
constexpr auto color=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
constexpr auto sampled=color|VK_IMAGE_USAGE_SAMPLED_BIT;
constexpr auto resolved=color|VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
constexpr auto dsUsage=VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
constexpr auto dsAspect=VK_IMAGE_ASPECT_DEPTH_BIT|VK_IMAGE_ASPECT_STENCIL_BIT;
constexpr auto one=VK_SAMPLE_COUNT_1_BIT,eight=VK_SAMPLE_COUNT_8_BIT;
constexpr VkDeviceSize bytes=VkDeviceSize(W)*H*sizeof(uint32_t);
constexpr VkDynamicState dynamic[]={VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT,VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT};
constexpr Composite modes[]={{},{true,false},{false,true},{true,true}};
constexpr const char* names[]={"full","tiles","quad","both"};
constexpr const char* scenes[]={"empty","fog-seams","silhouette","sparse-corners","band","mixed","edge"};

template<class T> T info(VkStructureType type) {
    T value{};
    value.sType=type;
    return value;
}
void check(VkResult result,const char* action) {
    if(result!=VK_SUCCESS){
        std::fprintf(stderr,"%s returned %d\n",action,int(result));
        throw std::runtime_error(action);
    }
}
void require(bool ok,const char* why) {
    if(!ok)throw std::runtime_error(why);
}

bool supports(VkPhysicalDevice gpu,VkFormat format,VkImageUsageFlags use,
              VkSampleCountFlagBits samples,VkExtent2D size) {
    VkImageFormatProperties image{};
    auto r=vkGetPhysicalDeviceImageFormatProperties(gpu,format,VK_IMAGE_TYPE_2D,
        VK_IMAGE_TILING_OPTIMAL,use,0,&image);
    if(r==VK_ERROR_FORMAT_NOT_SUPPORTED)return false;
    check(r,"query image format");
    if(!(image.sampleCounts&samples) || image.maxExtent.width<size.width || image.maxExtent.height<size.height)
        return false;
    VkFormatProperties p{};
    vkGetPhysicalDeviceFormatProperties(gpu,format,&p);
    if(format==fogFormat && !(p.optimalTilingFeatures&VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT))
        return false;
    return format!=hdrFormat || (p.optimalTilingFeatures&VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT);
}

struct Device {
    VkInstance instance{};
    VkDevice d{};
    VkQueue queue{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    VkPhysicalDeviceMemoryProperties mem{};
    bool tiles{},quad{};
    unsigned timestampBits{};
    float nsPerTick{};

    ~Device() {
        if(pool)vkDestroyCommandPool(d,pool,nullptr);
        if(d)vkDestroyDevice(d,nullptr);
        if(instance)vkDestroyInstance(instance,nullptr);
    }
    bool open() {
        uint32_t version{};
        check(vkEnumerateInstanceVersion(&version),"loader version");
        if(version<VK_API_VERSION_1_3)return false;
        auto app=info<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
        app.pApplicationName="NVR particle composite differential";
        app.apiVersion=VK_API_VERSION_1_3;
        auto init=info<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
        init.pApplicationInfo=&app;
        auto result=vkCreateInstance(&init,nullptr,&instance);
        if(result==VK_ERROR_INCOMPATIBLE_DRIVER)return false;
        check(result,"create instance");
        uint32_t count=0,family=0;
        check(vkEnumeratePhysicalDevices(instance,&count,nullptr),"count adapters");
        std::vector<VkPhysicalDevice> devices(count);
        check(vkEnumeratePhysicalDevices(instance,&count,devices.data()),"list adapters");
        VkPhysicalDevice gpu{};
        int best=-1;
        for(auto g:devices){
            auto fp=info<VkPhysicalDeviceFloatControlsProperties>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES);
            auto groups=info<VkPhysicalDeviceSubgroupProperties>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES);
            auto props=info<VkPhysicalDeviceProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2);
            props.pNext=&groups;
            groups.pNext=&fp;
            vkGetPhysicalDeviceProperties2(g,&props);
            const auto& p=props.properties;
            if(p.apiVersion<VK_API_VERSION_1_3 || !fp.shaderSignedZeroInfNanPreserveFloat32)continue;
            auto dynamicRendering=info<VkPhysicalDeviceDynamicRenderingFeatures>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES);
            auto f=info<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
            f.pNext=&dynamicRendering;
            vkGetPhysicalDeviceFeatures2(g,&f);
            if(!dynamicRendering.dynamicRendering ||
               !supports(g,fogFormat,sampled,one,half) || !supports(g,depthFormat,sampled,one,full) ||
               !supports(g,hdrFormat,color,eight,full) || !supports(g,hdrFormat,resolved,one,full) ||
               !supports(g,dsFormat,dsUsage,eight,full))continue;
            bool t=f.features.geometryShader && tileLimits(p.limits);
            bool q=(groups.supportedStages&VK_SHADER_STAGE_FRAGMENT_BIT) &&
                   (groups.supportedOperations&VK_SUBGROUP_FEATURE_QUAD_BIT);
            int score=2*(int(t)+int(q))+(p.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU);
            if(score<=best)continue;
            uint32_t n=0;
            vkGetPhysicalDeviceQueueFamilyProperties(g,&n,nullptr);
            std::vector<VkQueueFamilyProperties> families(n);
            vkGetPhysicalDeviceQueueFamilyProperties(g,&n,families.data());
            for(uint32_t i=0;i<n;++i)if(families[i].queueFlags&VK_QUEUE_GRAPHICS_BIT){
                best=score;family=i;gpu=g;tiles=t;quad=q;
                timestampBits=families[i].timestampValidBits;
                nsPerTick=p.limits.timestampPeriod;
                break;
            }
        }
        if(!gpu)return false;
        VkPhysicalDeviceProperties p{};
        vkGetPhysicalDeviceProperties(gpu,&p);
        std::printf("Particle composite GPU %s\n",p.deviceName);
        vkGetPhysicalDeviceMemoryProperties(gpu,&mem);
        float priority=1;
        auto qi=info<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
        qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;
        auto rendering=info<VkPhysicalDeviceDynamicRenderingFeatures>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES);
        rendering.dynamicRendering=VK_TRUE;
        VkPhysicalDeviceFeatures features{};
        features.geometryShader=tiles;
        auto di=info<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
        di.pNext=&rendering;di.pEnabledFeatures=&features;
        di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;
        check(vkCreateDevice(gpu,&di,nullptr,&d),"create device");
        vkGetDeviceQueue(d,family,0,&queue);
        auto pi=info<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
        pi.queueFamilyIndex=family;
        check(vkCreateCommandPool(d,&pi,nullptr,&pool),"command pool");
        auto ai=info<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
        ai.commandPool=pool;ai.commandBufferCount=1;
        check(vkAllocateCommandBuffers(d,&ai,&cmd),"command buffer");
        return true;
    }
    VkDeviceMemory allocate(VkMemoryRequirements req,VkMemoryPropertyFlags flags) const {
        auto ai=info<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
        ai.allocationSize=req.size;
        ai.memoryTypeIndex=VK_MAX_MEMORY_TYPES;
        for(uint32_t i=0;i<mem.memoryTypeCount;++i){
            auto f=mem.memoryTypes[i].propertyFlags;
            if(!(req.memoryTypeBits&(1u<<i)) || (f&flags)!=flags ||
               (f&(VK_MEMORY_PROPERTY_PROTECTED_BIT|VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT)))continue;
            ai.memoryTypeIndex=i;
            if(!(flags&VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) || (f&VK_MEMORY_PROPERTY_HOST_CACHED_BIT))break;
        }
        require(ai.memoryTypeIndex!=VK_MAX_MEMORY_TYPES,"compatible memory type missing");
        VkDeviceMemory m{};
        check(vkAllocateMemory(d,&ai,nullptr,&m),"allocate memory");
        return m;
    }
    void begin() const {
        check(vkResetCommandPool(d,pool,0),"reset pool");
        auto bi=info<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
        bi.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(cmd,&bi),"begin recording");
    }
    void finish() const {
        check(vkEndCommandBuffer(cmd),"end recording");
        auto submit=info<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
        submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
        check(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE),"submit");
        check(vkQueueWaitIdle(queue),"readback completion");
    }
};

struct Image {
    VkDevice d{};
    VkImage image{};
    VkImageView view{};
    VkDeviceMemory mem{};
    ~Image() {
        if(view)vkDestroyImageView(d,view,nullptr);
        if(image)vkDestroyImage(d,image,nullptr);
        if(mem)vkFreeMemory(d,mem,nullptr);
    }
    void create(const Device& vk,VkFormat format,VkImageUsageFlags usage,VkSampleCountFlagBits samples) {
        d=vk.d;
        auto i=info<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
        i.imageType=VK_IMAGE_TYPE_2D;i.format=format;i.extent={W,H,1};
        i.mipLevels=i.arrayLayers=1;i.samples=samples;i.usage=usage;
        check(vkCreateImage(d,&i,nullptr,&image),"create image");
        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(d,image,&req);
        mem=vk.allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkBindImageMemory(d,image,mem,0),"bind image");
        auto v=info<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
        v.image=image;v.viewType=VK_IMAGE_VIEW_TYPE_2D;v.format=format;
        v.subresourceRange={format==dsFormat?VkImageAspectFlags(dsAspect):VkImageAspectFlags(VK_IMAGE_ASPECT_COLOR_BIT),0,1,0,1};
        check(vkCreateImageView(d,&v,nullptr,&view),"create view");
    }
};

struct Readback {
    VkDevice d{};
    VkBuffer buffer{};
    VkDeviceMemory mem{};
    void* data{};
    ~Readback() {
        if(data)vkUnmapMemory(d,mem);
        if(buffer)vkDestroyBuffer(d,buffer,nullptr);
        if(mem)vkFreeMemory(d,mem,nullptr);
    }
    void create(const Device& vk) {
        d=vk.d;
        auto b=info<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
        b.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;b.size=bytes;
        check(vkCreateBuffer(d,&b,nullptr,&buffer),"readback buffer");
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(d,buffer,&req);
        mem=vk.allocate(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vkBindBufferMemory(d,buffer,mem,0),"bind readback");
        check(vkMapMemory(d,mem,0,bytes,0,&data),"map readback");
    }
};

void transition(VkCommandBuffer cmd,VkImage image,VkImageLayout old,VkImageLayout next) {
    auto b=info<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    b.oldLayout=old;b.newLayout=next;b.image=image;
    b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    b.subresourceRange={next==dsLayout?VkImageAspectFlags(dsAspect):VkImageAspectFlags(VK_IMAGE_ASPECT_COLOR_BIT),0,1,0,1};
    b.srcAccessMask=old==colorLayout?VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT:0;
    if(next==colorLayout)b.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
    if(next==dsLayout)b.dstAccessMask=VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    if(next==readLayout)b.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    if(next==copyLayout)b.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                         0,0,nullptr,0,nullptr,1,&b);
}

VkRenderingAttachmentInfo colorTarget(VkImageView view,VkClearColorValue clear) {
    auto a=info<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
    a.imageView=view;a.imageLayout=colorLayout;
    a.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;a.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    a.clearValue.color=clear;
    return a;
}
void beginRender(VkCommandBuffer cmd,VkExtent2D extent,const VkRenderingAttachmentInfo& attachment,
                 const VkRenderingAttachmentInfo* ds=nullptr) {
    auto r=info<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO);
    r.renderArea.extent=extent;r.layerCount=1;
    r.colorAttachmentCount=1;r.pColorAttachments=&attachment;
    r.pDepthAttachment=ds;r.pStencilAttachment=ds;
    vkCmdBeginRendering(cmd,&r);
}
void paint(VkCommandBuffer cmd,int x,int y,unsigned w,unsigned h,VkClearColorValue c) {
    VkClearAttachment a{};
    a.aspectMask=VK_IMAGE_ASPECT_COLOR_BIT;
    a.clearValue.color=c;
    VkClearRect r{{{x,y},{w,h}},0,1};
    vkCmdClearAttachments(cmd,1,&a,1,&r);
}
constexpr VkOffset2D spots[]={
    {0,0},{1279,0},{0,719},{1279,719}, // clamp-to-edge
    {7,7},{8,24},{31,56},{48,63},     // each diagonal halo direction
    {160,90},{645,356},{1015,717},{919,320}
};

// Paint through color attachments so the private fog image needs exactly
// the same usage flags and descriptors as the real half-resolution pass.
void fillFog(VkCommandBuffer cmd,Target& t,unsigned scene) {
    transition(cmd,t.image,VK_IMAGE_LAYOUT_UNDEFINED,colorLayout);
    auto a=colorTarget(t.view,{});
    if(scene==1 || scene==2)a.clearValue.color={{.75f,.5f,.125f,.5f}};
    beginRender(cmd,half,a);
    if(scene==1 || scene==2){
        for(int x=0;x<1280;x+=16)paint(cmd,x+7,0,2,720,{{.25f,1.5f,.5f,.75f}});
        for(int y=0;y<720;y+=16)paint(cmd,0,y+7,1280,2,{{3.f,.25f,.125f,.875f}});
    }else if(scene==3){
        for(auto p:spots)paint(cmd,p.x,p.y,1,1,{{2.f,.5f,.25f,1.f/8192}});
    }else if(scene==4){
        // Half of the surface, deliberately straddling a tile boundary.
        paint(cmd,0,180,1280,360,{{.75f,.5f,.125f,.5f}});
    }else if(scene==5){
        // Alternate solid, nearly empty and empty regions.
        for(int y=0;y<720;y+=80)for(int x=0;x<1280;x+=80){
            if((x/80+y/80)%2)continue;
            if(y%160==0)paint(cmd,x,y,80,80,{{.75f,.5f,.125f,.5f}});
            else for(int i:{20,60})for(int j:{20,60})
                paint(cmd,x+i,y+j,1,1,{{2.f,.5f,.25f,.75f}});
        }
    }else if(scene==6){
        // Miss every probe but cross many tile edges and diagonals.
        paint(cmd,0,0,1280,60,{{.75f,.5f,.125f,.5f}});
        for(int i=0;i<32;++i)paint(cmd,931+i,18+3*i,4,4,{{.0f,.75f,.5f,.75f}});
    }
    vkCmdEndRendering(cmd);
    transition(cmd,t.image,colorLayout,readLayout);
}
void fillDepth(VkCommandBuffer cmd,const Image& depth,unsigned scene) {
    transition(cmd,depth.image,VK_IMAGE_LAYOUT_UNDEFINED,colorLayout);
    beginRender(cmd,full,colorTarget(depth.view,{{.75f,0,0,0}}));
    if(scene==2){
        // A one-pixel foreground absent from every odd/odd depth tap.
        paint(cmd,1000,0,1,H,{{.03125f,0,0,0}});
        paint(cmd,0,400,W,1,{{.015625f,0,0,0}});
        // Vertical, horizontal and oblique edges with different owners.
        for(int i=0;i<64;++i){
            paint(cmd,20+6*i,600+5*i,3,200,{{.25f,0,0,0}});
            paint(cmd,1103+16*i,100+i,11,101,{{.125f,0,0,0}});
            paint(cmd,1664,512+12*i,512,5,{{.5f,0,0,0}});
        }
    }
    vkCmdEndRendering(cmd);
    transition(cmd,depth.image,colorLayout,readLayout);
}

struct Fixture {
    Image depth,hdr,ds,output;
    Readback read;
    Target targets[4];
    VkDescriptorSet sets[4]{};
    std::vector<unsigned> active;
    void create(const Device& vk) {
        depth.create(vk,depthFormat,sampled,one);
        hdr.create(vk,hdrFormat,color,eight);
        ds.create(vk,dsFormat,dsUsage,eight);
        output.create(vk,hdrFormat,resolved,one);
        read.create(vk);
        for(unsigned i=0;i<4;++i){
            const auto need=modes[i];
            if((need.tiles && !vk.tiles) || (need.quad && !vk.quad)){
                std::printf("SKIP particle GPU mode %s (tile geometry %d, fragment quad %d)\n",
                    names[i],int(vk.tiles),int(vk.quad));
                continue;
            }
            auto& target=targets[i];
            require(target.init(vk.d,vkGetDeviceProcAddr,vk.mem,dynamic,need),"production Target init failed");
            require(target.path.tiles==need.tiles && target.path.quad==need.quad,
                    "production Target silently fell back to the original composite");
            sets[i]=target.set(depth.view,readLayout);
            require(sets[i]!=VK_NULL_HANDLE,"production descriptor set failed");
            active.push_back(i);
        }
    }
    void beginPass(VkCommandBuffer cmd,bool resolve) const {
        transition(cmd,hdr.image,VK_IMAGE_LAYOUT_UNDEFINED,colorLayout);
        transition(cmd,ds.image,VK_IMAGE_LAYOUT_UNDEFINED,dsLayout);
        auto a=colorTarget(hdr.view,{{.125f,.25f,.5f,1.f}});
        if(resolve){
            transition(cmd,output.image,VK_IMAGE_LAYOUT_UNDEFINED,colorLayout);
            a.resolveMode=VK_RESOLVE_MODE_AVERAGE_BIT;
            a.resolveImageView=output.view;a.resolveImageLayout=colorLayout;
        }
        auto z=info<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO);
        z.imageView=ds.view;z.imageLayout=dsLayout;
        z.loadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;z.storeOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
        beginRender(cmd,full,a,&z);
        VkViewport vp{0,float(H),float(W),-float(H),0,1};
        VkRect2D rect{{0,0},full};
        vkCmdSetViewportWithCount(cmd,1,&vp);
        vkCmdSetScissorWithCount(cmd,1,&rect);
    }
    void draw(VkCommandBuffer cmd,unsigned mode,unsigned repeat=1) const {
        const auto& t=targets[mode];
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,t.pipeline);
        vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,t.layout,0,1,&sets[mode],0,nullptr);
        for(unsigned i=0;i<repeat;++i)vkCmdDraw(cmd,t.path.vertices(),1,0,0);
    }
    const uint32_t* render(const Device& vk,unsigned scene,unsigned mode) {
        vk.begin();
        auto cmd=vk.cmd;
        fillDepth(cmd,depth,scene);
        fillFog(cmd,targets[mode],scene);
        beginPass(cmd,true);
        draw(cmd,mode);
        vkCmdEndRendering(cmd);
        transition(cmd,output.image,colorLayout,copyLayout);
        VkBufferImageCopy copy{};
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        copy.imageExtent={W,H,1};
        vkCmdCopyImageToBuffer(cmd,output.image,copyLayout,read.buffer,1,&copy);
        auto host=info<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
        host.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;host.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                             0,1,&host,0,nullptr,0,nullptr);
        vk.finish();
        return static_cast<const uint32_t*>(read.data);
    }
};

void reference(const std::vector<uint32_t>& image,unsigned scene,uint32_t bg) {
    auto changed=std::count_if(image.begin(),image.end(),[bg](uint32_t v){return v!=bg;});
    if(scene==0)require(bg!=0 && changed==0,"empty reference failed to preserve HDR clear");
    if(scene==1)require(changed==W*H,"dense fog reference failed to cover the screen");
    if(scene==4)require(changed==W*722,"band reference has a missing border");
    if(scene==5)require(changed>W*H/4 && changed<W*H/2,"invalid mixed fog coverage");
    if(scene==6)require(changed>W*121 && changed<W*122,"edge strip lost its tail");
    if(scene==2){
        require(image[40*W+1000]==bg && image[40*W+999]!=bg && image[40*W+1001]!=bg &&
                image[400*W+100]==bg && image[399*W+100]!=bg && image[401*W+100]!=bg,
                "reference leaked fog across a thin foreground edge");
    }
    if(scene==3){
        std::vector<uint8_t> expected(W*H);
        for(auto p:spots){
            for(int y=p.y*2-1;y<=p.y*2+2;++y)for(int x=p.x*2-1;x<=p.x*2+2;++x)
                if(unsigned(y)<H && unsigned(x)<W)expected[y*W+x]=1;
        }
        for(unsigned i=0;i<W*H;++i)
            require((image[i]!=bg)==bool(expected[i]),"sparse fog reference footprint mismatch");
    }
    std::printf("Particle reference %s changed %zu pixels\n",scenes[scene],size_t(changed));
}

void correctness(const Device& vk,Fixture& fixture) {
    std::vector<uint32_t> baseline(W*H);
    uint32_t bg=0;
    for(unsigned scene=0;scene<std::size(scenes);++scene){
        const auto* data=fixture.render(vk,scene,0);
        std::memcpy(baseline.data(),data,bytes);
        if(!scene)bg=baseline[0];
        reference(baseline,scene,bg);
        for(auto mode:fixture.active){
            if(!mode)continue;
            data=fixture.render(vk,scene,mode);
            if(std::memcmp(baseline.data(),data,bytes)){
                unsigned first=0,different=0;
                for(unsigned i=0;i<W*H;++i)if(baseline[i]!=data[i]){
                    if(!different)first=i;
                    ++different;
                }
                std::fprintf(stderr,"%s %s differs at %u pixels, first (%u,%u) full=%08x actual=%08x\n",
                    scenes[scene],names[mode],different,first%W,first/W,baseline[first],data[first]);
                throw std::runtime_error("composite bytes differ");
            }
            std::printf("PASS particle GPU %s %s %zu bytes identical to full\n",
                        scenes[scene],names[mode],size_t(bytes));
        }
    }
}

struct Queries {
    VkDevice d{};
    VkQueryPool pool{};
    ~Queries(){if(pool)vkDestroyQueryPool(d,pool,nullptr);}
};

// Time independently ordered batches. Adjacent bottom-of-pipe timestamps
// alone can charge a tiled draw's vertex work to the preceding triangle.
// Each interval includes a fresh rendering scope and its clear, amortized
// over the same number of draws. No resolve or host wait in the interval.
void timings(const Device& vk,Fixture& fixture) {
    if(!vk.timestampBits || vk.timestampBits>64 || !(vk.nsPerTick>0)){
        std::puts("SKIP synthetic composite timing, no graphics timestamp support");
        return;
    }
    constexpr unsigned warmup=4,rounds=15,batch=8;
    unsigned n=unsigned(fixture.active.size()),count=2*(warmup+rounds)*n;
    Queries q{vk.d,{}};
    auto qi=info<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
    qi.queryType=VK_QUERY_TYPE_TIMESTAMP;qi.queryCount=count;
    check(vkCreateQueryPool(vk.d,&qi,nullptr,&q.pool),"timestamps");
    const uint64_t mask=~uint64_t(0)>>(64-vk.timestampBits);
    for(unsigned scene:{1u,4u,3u,5u,6u}){
        std::vector<uint64_t> ticks(count);
        std::vector<unsigned> order;
        order.reserve(count/2);
        vk.begin();
        auto cmd=vk.cmd;
        vkCmdResetQueryPool(cmd,q.pool,0,count);
        fillDepth(cmd,fixture.depth,scene);
        for(auto mode:fixture.active)fillFog(cmd,fixture.targets[mode],scene);
        for(unsigned round=0;round<warmup+rounds;++round){
            for(unsigned j=0;j<n;++j){
                unsigned mode=fixture.active[(round+j)%n];
                unsigned first=2*unsigned(order.size());
                vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                     0,0,nullptr,0,nullptr,0,nullptr);
                vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,q.pool,first);
                fixture.beginPass(cmd,false);
                fixture.draw(cmd,mode,batch);
                vkCmdEndRendering(cmd);
                vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,q.pool,first+1);
                order.push_back(mode);
            }
        }
        vk.finish();
        check(vkGetQueryPoolResults(vk.d,q.pool,0,count,count*sizeof(uint64_t),ticks.data(),
            sizeof(uint64_t),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT),"query timing results");
        std::vector<double> us[4];
        for(unsigned i=warmup*n;i<order.size();++i){
            auto elapsed=(ticks[2*i+1]-ticks[2*i])&mask;
            us[order[i]].push_back(double(elapsed)*vk.nsPerTick/(1000*batch));
        }
        for(auto mode:fixture.active){
            auto& t=us[mode];
            std::sort(t.begin(),t.end());
            auto median=t[rounds/2];
            if(!(median>0)){
                std::printf("SKIP synthetic timing %s %s, insufficient timestamp resolution\n",scenes[scene],names[mode]);
                continue;
            }
            std::printf("Synthetic composite %s %s median %.3f us/draw (%u rotated batches of %u, %u warmup)\n",
                        scenes[scene],names[mode],median,rounds,batch,warmup);
        }
    }
}
} // namespace

int main() try {
    Device vk;
    if(!vk.open()){
        std::puts("SKIP particle GPU test, requires Vulkan 1.3 graphics, dynamic rendering, FP32 preserve, "
                  "RGBA16F filtering, R32F attachment sampling, 8x B10G11R11 and D24S8");
        return 0;
    }
    if(!vk.tiles && !vk.quad){
        std::puts("SKIP particle GPU test, neither tile geometry nor fragment quad operations supported");
        return 0;
    }
    Fixture fixture;
    fixture.create(vk);
    correctness(vk,fixture);
    timings(vk,fixture);
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL particle GPU test: %s\n",e.what());
    return 1;
}
