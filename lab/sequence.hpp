#pragma once
// Private diagnostic only. Place after Target in dxvk::temporal.
// Records packed color + linear depth and sparse checkpoints after upscaling.
// A host reads the coherent buffer only after the device signals its event.
struct Burst {
    static constexpr unsigned frames=40, stride=8;
    static constexpr size_t header=256;
    const Size input,display;
    const size_t displayBytes=size_t(display.x)*display.y*4;
    struct Info { Parameters p; Reproject m; };
    static_assert(sizeof(Parameters)==40 && sizeof(Info)==136);
    Info info[frames]{};
    const Api& api;
    Rc<vk::DeviceFn> vk;
    Buffer data;
    VkEvent done{};
    uint32_t last=0,id=0,n=0;
    size_t pixels=size_t(input.x)*input.y;
    size_t outputs=frames*pixels*8;
    std::string base;
    explicit Burst(const Api& a, DxvkDevice* dev, Size scene, Size output) :
        input(scene),display(output),api(a), vk(dev->vkd()),
        base(env::getEnvVar("NVR_BURST_PREFIX")) {
        if (base.empty()) return;
        data.init(api,outputs+displayBytes*(frames/stride),VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT|VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
        VkEventCreateInfo e{VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
        check(vk->vkCreateEvent(api.d,&e,nullptr,&done),"create capture event");
    }
    Burst(const Burst&)=delete;
    ~Burst() { if (done) vk->vkDestroyEvent(api.d,done,nullptr); }
    void dump() {
        auto name=base+std::to_string(id)+".raw";
        void* mapped=nullptr;
        check(vk->vkMapMemory(api.d,data.memory,0,data.bytes,0,&mapped),"map test frame");
        std::array<uint32_t,header/4> meta{0x5346564eu,1,frames,stride,input.x,input.y,display.x,display.y,sizeof(Info)};
        auto f=std::fopen(name.c_str(),"wbx");
        bool ok=f && std::fwrite(meta.data(),header,1,f)==1 &&
          std::fwrite(info,sizeof(info),1,f)==1 && std::fwrite(mapped,data.bytes,1,f)==1;
        if(f)ok=!std::fclose(f)&&ok;
        vk->vkUnmapMemory(api.d,data.memory);
        Logger::info(str::format("NVR sequence ",id," recorded=",ok," bytes=",data.bytes));
    }
    Parameters begin(const Parameters& p,const Reproject& m) {
        if (!done)return p;
        if (n==frames) {
            if (vk->vkGetEventStatus(api.d,done)!=VK_EVENT_SET)return p;
            dump();
            check(vk->vkResetEvent(api.d,done),"reset capture event");
            last=id;id=0;n=0;
        }
        uint32_t request=n195::bits();
        if (!id && request && request!=last) id=request;
        if (!id)return p;
        info[n]={p,m};
        if (!n)info[0].p.reset=true;
        return info[n].p;
    }
    void record(VkCommandBuffer cmd,Graph& graph,Motion& motion,VkImage output) {
        if (!id || n==frames)return;
        api.barrier(cmd);
        auto read=[&](VkImage image,Size size,VkDeviceSize offset){
            VkBufferImageCopy reg{};
            reg.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
            reg.imageExtent={size.x,size.y,1};
            reg.bufferOffset=offset;
            vk->vkCmdCopyImageToBuffer(cmd,image,VK_IMAGE_LAYOUT_GENERAL,data.handle,1,&reg);
        };
        read(graph.color.handle,input,n*pixels*8);
        read(motion.distance.handle,input,n*pixels*8+pixels*4);
        if ((n+1)%stride==0)read(output,display,outputs+(n/stride)*displayBytes);
        if (++n==frames) {
            VkMemoryBarrier m{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            m.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
            m.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
            api.CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                0,1,&m,0,nullptr,0,nullptr);
            vk->vkCmdSetEvent(cmd,done,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
        }
        api.barrier(cmd);
    }
};
