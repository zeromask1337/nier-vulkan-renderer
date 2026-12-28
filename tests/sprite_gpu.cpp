// Compare the production geometry extraction and packing code against the
// original indexed draws. No private shaders, textures or captures required.
#include "nier_sprite_batch.h"
#include "api.hpp"
#include "sprite_vert.hpp"
#include "sprite_frag.hpp"
#include <cstdio>

namespace {
using dxvk::nier_sprite::Batch;
using dxvk::nier_sprite::Quad;
using nvr::fsr::Api;
using nvr::fsr::check;
constexpr uint32_t width=112, height=80;
constexpr VkDeviceSize imageBytes=width*height*4;
constexpr VkImageSubresourceRange color{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
constexpr auto target=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
constexpr auto copy=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
constexpr auto single=VK_SAMPLE_COUNT_1_BIT;
constexpr auto eight=VK_SAMPLE_COUNT_8_BIT;
void require(bool ok,const char* why) {
    if(!ok)throw std::runtime_error(why);
}

// Model the immutable D3D11 resources without using a D3D runtime.
struct Immutable {
    dxvk::nier_sprite::GeometrySource spriteSource;
    unsigned Usage=1;
    const Immutable* Desc() const {return this;}
};
struct IA {
    struct Layout {
        struct Input {
            unsigned slot;
            struct Binding {unsigned binding,extent,inputRate;};
            Binding binding() const {return {slot,slot==1?4u:8u,0};}
        };
        const Layout* ptr() const {return this;}
        unsigned GetAttributeCount() const {return 3;}
        unsigned GetBindingCount() const {return 3;}
        Input GetInput(unsigned i) const {return {i-3};}
    } inputLayout;
    unsigned primitiveTopology=5;
    struct {const Immutable* buffer;uint32_t offset,format;} indexBuffer;
    struct Stream {const Immutable* buffer;uint32_t offset,stride;};
    std::array<Stream,3> vertexBuffers;
};
struct Sprite {
    float position[4][2];
    uint8_t tint[4][4];
    float uv[4][2];
    uint32_t ignored[4]; // Only the packed path reads its selector attribute.
    uint16_t indices[5];
    uint16_t pad;
};
constexpr VkDeviceSize vb[]={offsetof(Sprite,position),offsetof(Sprite,tint),offsetof(Sprite,uv)};
constexpr uint32_t strides[]={8,4,8};
constexpr VkDrawIndexedIndirectCommand original{4,1,1,-2,0};
uint32_t selector(unsigned i) {return ((i*11+23)%37)*11113+7;}

Sprite makeSprite(unsigned i) {
    Sprite s{};
    s.indices[0]=0xffff;
    for(unsigned j=0;j<4;++j){
        unsigned k=(3*j+i)%4;
        s.indices[j+1]=uint16_t(k+2);
        float u=j&1,v=j>>1;
        s.position[k][0]=u*1.1f-0.8f+float(i%5)*0.1f;
        s.position[k][1]=v*1.2f-0.9f+float(i%7)*0.08f;
        s.tint[k][0]=uint8_t(i*57+j*53);
        s.tint[k][1]=uint8_t(i*29+j*77);
        s.tint[k][2]=uint8_t(i*17+j*35);
        s.tint[k][3]=uint8_t(66+(i*19)%120);
        s.uv[k][0]=(i&1)?1-u:u;
        s.uv[k][1]=(i&2)?1-v:v;
    }
    return s;
}

Quad extractSprite(const Sprite& s) {
    Immutable source;
    require(source.spriteSource.capture(&s,sizeof(s)),"sprite snapshot");
    IA ia{};
    ia.indexBuffer={&source,offsetof(Sprite,indices),57};
    for(unsigned i=0;i<3;++i)ia.vertexBuffers[i]={&source,uint32_t(vb[i]),strides[i]};
    Quad q;
    require(dxvk::nier_sprite::extract(ia,original,q),"sprite extraction");
    return q;
}

struct Device {
    VkInstance instance{};
    VkPhysicalDevice gpu{};
    VkPhysicalDeviceMemoryProperties mem{};
    VkDevice d{};
    VkQueue queue{};
    VkCommandPool pool{};
    VkCommandBuffer cmd{};
    ~Device(){
        if(pool)vkDestroyCommandPool(d,pool,nullptr);
        if(d)vkDestroyDevice(d,nullptr);
        if(instance)vkDestroyInstance(instance,nullptr);
    }
    bool open() {
        uint32_t n=0,family=0;
        check(vkEnumerateInstanceVersion(&n),"loader");
        if(n<VK_API_VERSION_1_3)return false;
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName="NVR sprite order test";app.apiVersion=VK_API_VERSION_1_3;
        VkInstanceCreateInfo ii{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};ii.pApplicationInfo=&app;
        check(vkCreateInstance(&ii,nullptr,&instance),"instance");
        check(vkEnumeratePhysicalDevices(instance,&n,nullptr),"devices");
        std::vector<VkPhysicalDevice> adapters(n);
        check(vkEnumeratePhysicalDevices(instance,&n,adapters.data()),"devices");
        VkPhysicalDeviceDynamicRenderingFeatures dr{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES};
        for(auto g:adapters) {
            VkPhysicalDeviceProperties p;
            vkGetPhysicalDeviceProperties(g,&p);
            if(p.apiVersion<VK_API_VERSION_1_3 || (gpu && p.deviceType!=VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU))continue;
            VkPhysicalDeviceFeatures2 f{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
            f.pNext=&dr;vkGetPhysicalDeviceFeatures2(g,&f);
            if(!dr.dynamicRendering)continue;
            vkGetPhysicalDeviceQueueFamilyProperties(g,&n,nullptr);
            std::vector<VkQueueFamilyProperties> families(n);
            vkGetPhysicalDeviceQueueFamilyProperties(g,&n,families.data());
            for(unsigned i=0;i<n;++i)if(families[i].queueFlags&VK_QUEUE_GRAPHICS_BIT){
                gpu=g;family=i;break;
            }
        }
        if(!gpu)return false;
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(gpu,&p);
        std::printf("Sprite GPU %s\n",p.deviceName);
        vkGetPhysicalDeviceMemoryProperties(gpu,&mem);
        float priority=1;
        VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
        qi.queueFamilyIndex=family;qi.queueCount=1;qi.pQueuePriorities=&priority;
        VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
        dr.dynamicRendering=VK_TRUE;
        di.pNext=&dr;di.queueCreateInfoCount=1;di.pQueueCreateInfos=&qi;
        check(vkCreateDevice(gpu,&di,nullptr,&d),"device");
        vkGetDeviceQueue(d,family,0,&queue);
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex=family;
        check(vkCreateCommandPool(d,&pi,nullptr,&pool),"pool");
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool=pool;ai.commandBufferCount=1;
        check(vkAllocateCommandBuffers(d,&ai,&cmd),"command buffer");
        return true;
    }
};

struct Mapped {
    nvr::fsr::Buffer b;
    uint8_t* bytes{};
    ~Mapped(){if(bytes)vkUnmapMemory(b.a->d,b.memory);}
    void init(const Api& api,VkDeviceSize size,VkBufferUsageFlags usage) {
        b.init(api,size,usage,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        void* p{};
        check(vkMapMemory(api.d,b.memory,0,size,0,&p),"host mapping");
        bytes=static_cast<uint8_t*>(p);
    }
};

struct Image {
    VkDevice d{};
    VkImage image{};
    VkImageView view{};
    VkDeviceMemory memory{};
    ~Image(){
        if(view)vkDestroyImageView(d,view,nullptr);
        if(image)vkDestroyImage(d,image,nullptr);
        if(memory)vkFreeMemory(d,memory,nullptr);
    }
    void init(const Api& api,VkFormat format,VkSampleCountFlagBits samples) {
        d=api.d;
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType=VK_IMAGE_TYPE_2D;ci.format=format;ci.extent={width,height,1};
        ci.mipLevels=ci.arrayLayers=1;ci.samples=samples;
        ci.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if(samples==single)ci.usage|=VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        check(vkCreateImage(d,&ci,nullptr,&image),"target image");
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(d,image,&req);
        memory=api.allocate(req,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        check(vkBindImageMemory(d,image,memory,0),"target memory");
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.viewType=VK_IMAGE_VIEW_TYPE_2D;vi.image=image;vi.format=format;vi.subresourceRange=color;
        check(vkCreateImageView(d,&vi,nullptr,&view),"target view");
    }
    void transition(VkCommandBuffer cmd,VkImageLayout next) const {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.image=image;b.subresourceRange=color;b.newLayout=next;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        if(next==copy){
            b.oldLayout=target;b.srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            b.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
        }else b.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                             0,0,nullptr,0,nullptr,1,&b);
    }
};

struct Pipeline {
    VkDevice d{};
    VkShaderModule vs{},fs{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    ~Pipeline(){
        if(pipeline)vkDestroyPipeline(d,pipeline,nullptr);
        if(layout)vkDestroyPipelineLayout(d,layout,nullptr);
        if(vs)vkDestroyShaderModule(d,vs,nullptr);
        if(fs)vkDestroyShaderModule(d,fs,nullptr);
    }
    void init(VkDevice device,VkFormat format,VkSampleCountFlagBits samples) {
        d=device;
        VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT,0,8};
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.pushConstantRangeCount=1;li.pPushConstantRanges=&range;
        check(vkCreatePipelineLayout(d,&li,nullptr,&layout),"layout");
        auto stage=[&](VkShaderStageFlagBits type,const auto& code,VkShaderModule& module){
            VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            mi.codeSize=sizeof(code);mi.pCode=code;
            check(vkCreateShaderModule(d,&mi,nullptr,&module),"sprite shader");
            VkPipelineShaderStageCreateInfo s{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
            s.stage=type;s.module=module;s.pName="main";return s;
        };
        VkPipelineShaderStageCreateInfo stages[]={stage(VK_SHADER_STAGE_VERTEX_BIT,sprite_vert,vs),
                                                stage(VK_SHADER_STAGE_FRAGMENT_BIT,sprite_frag,fs)};
        VkVertexInputBindingDescription bindings[]={{0,8,{}},{1,4,{}},{2,8,{}},{8,4,{}}};
        VkVertexInputAttributeDescription attrs[]={{0,0,VK_FORMAT_R32G32_SFLOAT,0},{1,1,VK_FORMAT_R8G8B8A8_UNORM,0},
            {2,2,VK_FORMAT_R32G32_SFLOAT,0},{3,8,VK_FORMAT_R32_UINT,0}};
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vi.vertexBindingDescriptionCount=4;vi.pVertexBindingDescriptions=bindings;
        vi.vertexAttributeDescriptionCount=4;vi.pVertexAttributeDescriptions=attrs;
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;ia.primitiveRestartEnable=VK_TRUE;
        VkViewport vp{0,0,float(width),float(height),0,1};
        VkRect2D rect{{0,0},{width,height}};
        VkPipelineViewportStateCreateInfo view{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        view.viewportCount=view.scissorCount=1;view.pViewports=&vp;view.pScissors=&rect;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.lineWidth=1;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples=samples;
        VkPipelineColorBlendAttachmentState a{};
        a.blendEnable=VK_TRUE;a.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;
        a.dstColorBlendFactor=a.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        a.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;a.colorWriteMask=15;
        VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blend.attachmentCount=1;blend.pAttachments=&a;
        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.colorAttachmentCount=1;ri.pColorAttachmentFormats=&format;
        VkGraphicsPipelineCreateInfo ci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        ci.pNext=&ri;ci.layout=layout;ci.stageCount=2;ci.pStages=stages;
        ci.pVertexInputState=&vi;ci.pInputAssemblyState=&ia;ci.pViewportState=&view;
        ci.pRasterizationState=&rs;ci.pMultisampleState=&ms;ci.pColorBlendState=&blend;
        check(vkCreateGraphicsPipelines(d,VK_NULL_HANDLE,1,&ci,nullptr,&pipeline),"sprite pipeline");
    }
};

constexpr unsigned limit=Batch::limit;
constexpr unsigned total=limit+3;
constexpr VkDeviceSize firstPacket=sizeof(Sprite)*total;
constexpr VkDeviceSize uploadSize=firstPacket+total*(Quad::capacity+16+10);
struct Run {
    Device& vk;
    Image out,ms;
    Mapped upload,read;
    Pipeline p;
    std::array<Quad,total> quads;
    using Pixels=std::vector<uint8_t>;

    void draw(unsigned n,bool packed,bool reverse) {
        auto cmd=vk.cmd;
        const auto b=upload.b.handle;
        VkBuffer buffers[]={b,b,b};
        auto issue=[&](VkDeviceSize* offsets,VkDeviceSize ids,VkDeviceSize ib,uint32_t id,
                       uint32_t count,uint32_t first,int32_t base){
            vkCmdBindVertexBuffers(cmd,0,3,buffers,offsets);
            vkCmdBindVertexBuffers(cmd,8,1,&b,&ids);
            vkCmdBindIndexBuffer(cmd,b,ib,VK_INDEX_TYPE_UINT16);
            const uint32_t push[]={uint32_t(packed),id};
            vkCmdPushConstants(cmd,p.layout,VK_SHADER_STAGE_VERTEX_BIT,0,sizeof(push),push);
            vkCmdDrawIndexed(cmd,count,1,first,base,0);
        };
        if(!packed){
            for(unsigned i=0;i<n;++i){
                unsigned s=reverse?n-1-i:i;
                VkDeviceSize at=sizeof(Sprite)*s;
                VkDeviceSize offsets[]={at+vb[0],at+vb[1],at+vb[2]};
                issue(offsets,at+offsetof(Sprite,ignored),at+offsetof(Sprite,indices),selector(s),
                      original.indexCount,original.firstIndex,original.vertexOffset);
            }
            return;
        }
        VkDeviceSize at=firstPacket;
        for(unsigned start=0;start<n;start+=limit){
            Batch batch{};
            for(unsigned i=start;i<n && i<start+limit;++i)
                require(batch.append(quads[i],selector(i)),"batch append");
            require(at+batch.byteSize()<=uploadSize && !(at%4),"packet range");
            batch.pack(upload.bytes+at);
            VkDeviceSize offsets[3]{};
            for(unsigned i=0;i<3;++i)
                offsets[i]=at+batch.layout.streams[i].offset*batch.count;
            issue(offsets,at+batch.selectorOffset(),at+batch.indexOffset(),0,5*batch.count-1,0,0);
            at+=batch.byteSize();
        }
    }

    Pixels render(unsigned n,bool packed,bool reverse=false) {
        auto cmd=vk.cmd;
        check(vkResetCommandPool(vk.d,vk.pool,0),"reset pool");
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vkBeginCommandBuffer(cmd,&begin),"begin recording");
        out.transition(cmd,target);
        VkRenderingAttachmentInfo colorInfo{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        colorInfo.imageLayout=target;colorInfo.imageView=out.view;
        colorInfo.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;colorInfo.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        if(ms.image){
            ms.transition(cmd,target);
            colorInfo.imageView=ms.view;colorInfo.resolveImageView=out.view;
            colorInfo.resolveImageLayout=target;colorInfo.resolveMode=VK_RESOLVE_MODE_AVERAGE_BIT;
        }
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        rendering.renderArea.extent={width,height};rendering.layerCount=1;
        rendering.colorAttachmentCount=1;rendering.pColorAttachments=&colorInfo;
        vkCmdBeginRendering(cmd,&rendering);
        vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,p.pipeline);
        draw(n,packed,reverse);
        vkCmdEndRendering(cmd);
        out.transition(cmd,copy);
        VkBufferImageCopy region{};
        region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        region.imageExtent={width,height,1};
        vkCmdCopyImageToBuffer(cmd,out.image,copy,read.b.handle,1,&region);
        VkMemoryBarrier h{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        h.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;h.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                             0,1,&h,0,nullptr,0,nullptr);
        check(vkEndCommandBuffer(cmd),"end recording");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount=1;submit.pCommandBuffers=&cmd;
        check(vkQueueSubmit(vk.queue,1,&submit,VK_NULL_HANDLE),"submit");
        check(vkQueueWaitIdle(vk.queue),"finish");
        return Pixels(read.bytes,read.bytes+imageBytes);
    }

    void test(const Api& api,VkFormat format,VkSampleCountFlagBits samples) {
        out.init(api,format,single);
        if(samples!=single)ms.init(api,format,samples);
        p.init(vk.d,format,samples);
        upload.init(api,uploadSize,VK_BUFFER_USAGE_VERTEX_BUFFER_BIT|VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
        read.init(api,imageBytes,VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        for(unsigned i=0;i<total;++i){
            Sprite s=makeSprite(i);
            quads[i]=extractSprite(s);
            std::memcpy(upload.bytes+sizeof(Sprite)*i,&s,sizeof(s));
        }
        for(unsigned n=1;n<=total;++n){
            const auto reference=render(n,false);
            const auto result=render(n,true);
            if(reference!=result){
                auto at=std::mismatch(reference.begin(),reference.end(),result.begin()).first-reference.begin();
                std::fprintf(stderr,"Sprite count %u, %ux MSAA, byte %zu differs (%u vs %u)\n",
                             n,unsigned(samples),size_t(at),unsigned(reference[at]),unsigned(result[at]));
                throw std::runtime_error("packed output mismatch");
            }
            if(n==2 || n==limit || n==total)
                require(reference!=render(n,false,true),"reversing draw order did not alter output");
        }
        std::printf("PASS sprite GPU %ux, counts 1..%u, exact blended pixels, reversed order differs\n",
                    unsigned(samples),total);
    }
};
}

int main() try {
    Device vk;
    if(!vk.open()){
        std::puts("SKIP sprite GPU tests require Vulkan 1.3 dynamic rendering");
        return 0;
    }
    Api api(vk.d,vk.mem,vkGetDeviceProcAddr);
    Run{vk}.test(api,VK_FORMAT_R8G8B8A8_UNORM,single);
    constexpr auto hdr=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    VkImageFormatProperties image{};
    VkFormatProperties props{};
    vkGetPhysicalDeviceFormatProperties(vk.gpu,hdr,&props);
    auto status=vkGetPhysicalDeviceImageFormatProperties(vk.gpu,hdr,VK_IMAGE_TYPE_2D,
        VK_IMAGE_TILING_OPTIMAL,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,0,&image);
    if(status!=VK_ERROR_FORMAT_NOT_SUPPORTED)check(status,"HDR support");
    if((image.sampleCounts&eight) && (props.optimalTilingFeatures&VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT))
        Run{vk}.test(api,hdr,eight);
    else std::puts("SKIP sprite GPU 8x HDR attachment unsupported");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL sprite GPU %s\n",e.what());
    return 1;
}
