#pragma once
#include "../util/nvr_fsr.h"
#include "temporal/motion.hpp"
#include <chrono>

namespace dxvk {
namespace temporal {
using namespace nvr::fsr;
using View=Rc<DxvkImageView>;
inline const Size input{nvr_fsr::mode.w,nvr_fsr::mode.h};
constexpr Size display{2560,1440};
constexpr VkFormat hdr=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
constexpr VkFormat rgba=VK_FORMAT_R8G8B8A8_UNORM;

struct Target {
    Rc<DxvkImage> texture;
    View rtv,srv,storage;
    Target()=default;
    explicit Target(DxvkDevice* dev) {
        init(dev,hdr,"NVR reconstructed scene",true);
    }
    void init(DxvkDevice* device,VkFormat format,const char* name,bool writable=false) {
        DxvkImageCreateInfo ci;
        ci.format=format;
        ci.sampleCount=VK_SAMPLE_COUNT_1_BIT;
        ci.extent={display.x,display.y,1};
        ci.numLayers=1;
        ci.mipLevels=1;
        ci.usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                 VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        ci.stages=VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                  VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        ci.access=VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT |
                  VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        ci.layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        ci.debugName=name;
        if(writable) {
            ci.usage|=VK_IMAGE_USAGE_STORAGE_BIT;
            ci.stages|=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
            ci.access|=VK_ACCESS_SHADER_WRITE_BIT;
        }
        if(format==rgba)ci.shared=VK_TRUE;
        if(format==rgba)ci.colorSpace=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        texture=device->createImage(ci,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        DxvkImageViewKey key;
        key.viewType=VK_IMAGE_VIEW_TYPE_2D;
        key.aspects=VK_IMAGE_ASPECT_COLOR_BIT;
        key.format=format;
        key.mipCount=key.layerCount=1;
        key.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        rtv=texture->createView(key);
        key.usage=VK_IMAGE_USAGE_SAMPLED_BIT;
        srv=texture->createView(key);
        if(writable) {
            key.usage=VK_IMAGE_USAGE_STORAGE_BIT;
            storage=texture->createView(key);
            if(!storage || !storage->handle())throw std::runtime_error("FSR display storage unavailable");
        }
        if(!rtv || !rtv->handle() || !srv || !srv->handle())throw std::runtime_error("FSR display views unavailable");
    }
};

inline bool accepts(const View& v,VkFormat f,Size size=input) {
    if(!v || v->info().viewType!=VK_IMAGE_VIEW_TYPE_2D || v->info().format!=f)return false;
    const auto& i=v->image()->info();
    return i.type==VK_IMAGE_TYPE_2D && i.extent.width==size.x && i.extent.height==size.y &&
           i.extent.depth==1 && i.mipLevels==1 && i.numLayers==1 && i.sampleCount==1 &&
           (i.usage&VK_IMAGE_USAGE_TRANSFER_SRC_BIT) && i.layout!=VK_IMAGE_LAYOUT_UNDEFINED &&
           !i.transient && !i.shared && i.tiling==VK_IMAGE_TILING_OPTIMAL;
}

struct Gpu final : public RcObject {
    Api api;
    Target result;
    Graph graph;
    Motion reconstruct;
    Target overlay,output;
    bool initial=true;
    explicit Gpu(DxvkDevice* dev):
        api(dev->vkd()->device(),dev->adapter()->memoryProperties(),
            [vk=dev->vkd()](VkDevice,const char* n){return vk->sym(n);}),
        result(dev),graph(api,input,display,hdr,result.storage->handle()),reconstruct(api,graph) {
        overlay.init(dev,hdr,"NVR native HDR interface");
        output.init(dev,rgba,"NVR display");
    }

    void transition(VkCommandBuffer c,DxvkImage* img,VkImageLayout oldLayout,VkImageLayout newLayout){
        if(oldLayout==newLayout)return;
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.srcAccessMask=oldLayout==VK_IMAGE_LAYOUT_UNDEFINED?0:VK_ACCESS_MEMORY_WRITE_BIT;
        b.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
        b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        b.oldLayout=oldLayout;b.newLayout=newLayout;
        b.image=img->handle();b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        api.CmdPipelineBarrier(c,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                               0,0,nullptr,0,nullptr,1,&b);
    }
    void copy(VkCommandBuffer c,VkImage dst,VkImage src,Size extent) {
        VkImageCopy region{};
        region.dstSubresource=region.srcSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        region.extent={extent.x,extent.y,1};
        api.CmdCopyImage(c,src,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,dst,
                         VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
    }
    void import(VkCommandBuffer cmd,Image& target,const View& source){
        auto src=source->image();
        auto layout=src->queryLayout(src->getAvailableSubresources());
        transition(cmd,src,layout,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        target.transition(cmd,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        copy(cmd,target.handle,src->handle(),target.size);
        target.transition(cmd,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL);
        transition(cmd,src,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,layout);
    }
    void run(const Rc<DxvkCommandList>& list,const View& src,const View& depth,
             const Parameters& params,const Reproject& matrix) {
        VkCommandBuffer cmd=list->temporalBuffer();
        if(initial) {
            reconstruct.objects.transition(cmd,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL);
            reconstruct.objects.clear(cmd);
        }
        graph.begin(cmd);
        auto& dst=result.texture;
        const auto range=dst->getAvailableSubresources();
        const auto layout=initial?dst->info().layout:dst->queryLayout(range);
        transition(cmd,dst.ptr(),initial?VK_IMAGE_LAYOUT_UNDEFINED:layout,VK_IMAGE_LAYOUT_GENERAL);
        import(cmd,graph.color,src);
        import(cmd,reconstruct.distance,depth);
        api.barrier(cmd);
        reconstruct.run(cmd,matrix);
        graph.run(cmd,params);
        transition(cmd,dst.ptr(),VK_IMAGE_LAYOUT_GENERAL,layout);
        if(initial)dst->trackLayout(range,layout);
        initial=false;
        list->track(src->image(),DxvkAccess::Read);
        list->track(depth->image(),DxvkAccess::Read);
        list->track(result.texture,DxvkAccess::Write);
    }
};
}
struct NierTemporal {
    Rc<temporal::Gpu> gpu;
    temporal::View source,final,ready,linear;
    nvr::fsr::Camera camera{},previous{};
    nvr::fsr::Parameters params{};
    uint64_t captured=0,reconstructed=0,presented=0,last=0;
    bool valid=false,disabled=false,ran=false,done=false;
    unsigned viewport=0;
    std::chrono::steady_clock::time_point time{};
    void adjust(VkViewport& v,VkRect2D& sc) const {
        if(viewport==1) {
            v.x+=params.jitter.x;
            v.y+=params.jitter.y;
        }else if(viewport==2) {
            const float x=2560.f/temporal::input.x,y=1440.f/temporal::input.y;
            v.x*=x;v.width*=x;v.y*=y;v.height*=y;
            sc.offset.x=int32_t(std::floor(double(sc.offset.x)*x));
            sc.offset.y=int32_t(std::floor(double(sc.offset.y)*y));
            sc.extent.width=uint32_t(std::min(std::ceil(double(sc.extent.width)*x),2560.));
            sc.extent.height=uint32_t(std::min(std::ceil(double(sc.extent.height)*y),1440.));
        }
    }
};
void DxvkContext::temporalCamera(const std::array<float,32>& camera) {
    using namespace temporal;
    if(!m_nierShadow)return;
    if(!m_temporal) {
        if(!nvr_fsr::mode)return;
        m_temporal=std::make_shared<NierTemporal>();
        auto& features=m_device->features().core.features;
        if(!m_device->features().vk12.vulkanMemoryModelDeviceScope || !features.shaderStorageImageExtendedFormats || !features.shaderStorageImageWriteWithoutFormat)
            m_temporal->disabled=true;
    }
    auto& t=*m_temporal;
    if(t.disabled || !validCamera(camera))return;
    if(!t.gpu) {
        try {
            t.gpu=new Gpu(m_device.ptr());
            DxvkImageUsageInfo retained;
            retained.stableGpuAddress=VK_TRUE;
            if(!ensureImageCompatibility(t.gpu->result.texture,retained))
                throw std::runtime_error("FSR display storage cannot be pinned");
            initImage(t.gpu->overlay.texture,VK_IMAGE_LAYOUT_UNDEFINED);
            initImage(t.gpu->output.texture,VK_IMAGE_LAYOUT_UNDEFINED);
            Logger::info(str::format("NVR FSR 3.1.4 ",input.x,"x",input.y," to 2560x1440 graph bytes=",t.gpu->graph.imageBytes()));
        }catch(const std::exception& e) {
            t.disabled=true;
            Logger::err(str::format("NVR FSR init ",e.what()));
            return;
        }
    }
    ++t.captured;
    t.camera=camera;
    t.valid=true;
    auto now=std::chrono::steady_clock::now();
    auto& p=t.params;
    p.seconds=std::chrono::duration<float>(now-t.time).count();
    t.time=now;
    p.reset=!t.last || m_nierFrame!=t.last+1 || p.seconds>.2f ||
            std::abs(camera[21]-t.previous[21])>.12f;
    float dot=0;
    for(unsigned i=8;i<11;++i)dot+=camera[i]*t.previous[i];
    if(dot<.85f)p.reset=true;
    p.tanHalfVertical=1.f/camera[21];
    if(p.reset)t.previous=camera;
    p.jitter=jitter(t.reconstructed,phases(input,display));
}

void DxvkContext::temporalDraw(bool indexed) {
    using namespace temporal;
    auto& t=*m_temporal;
    if(!t.valid || !t.gpu)return;
    auto& rt=m_state.om.renderTargets;
    auto& dst=rt.color[0].view;
    auto& gp=m_state.gp;
    const auto& vp=m_state.vp.viewports[0];
    const auto& sh=gp.shaders;
    unsigned viewport=0;
    // The occluder prefix deliberately unbinds the fragment stage. It
    // must use exactly the same subpixel offset as its later LEQUAL draw.
    // Otherwise an unjittered depth can reject the actual scene surface.
    if(!sh.fs && sh.vs && dst && !t.ran && indexed && rt.depth.view &&
       m_state.vp.viewportCount==1 && vp.width==float(input.x) &&
       vp.height==-float(input.y) && dst->info().format==VK_FORMAT_R32_SFLOAT &&
       sh.vs->debugName()=="vs.eac4ef0e3d9c5ac08bd55608bdfaf880" &&
       accepts(dst,VK_FORMAT_R32_SFLOAT))
        viewport=1;
    if(dst && sh.fs && sh.vs && m_state.vp.viewportCount==1) {
        bool full=vp.width==float(input.x) && vp.height==-float(input.y);
        const auto format=dst->info().format;
        const auto& ps=sh.fs->debugName();
        if(!t.ran && full && rt.depth.view && indexed &&
           (format==VK_FORMAT_R32_SFLOAT || format==hdr)) {
            if(format==VK_FORMAT_R32_SFLOAT && accepts(dst,VK_FORMAT_R32_SFLOAT))t.linear=dst;
            if(sh.vs->debugName()!="vs.9c40d9a945f78f7c3d92a16b8eaae732"
               && sh.vs->debugName()!="vs.e6472b6ebe3a624c45191c5367488663")viewport=1;
        }
        auto& src=m_resources[0].imageView;
        if(!t.ran && !indexed && full && !rt.depth.view && format==hdr &&
           ps=="fs.650a50528ad6762cc9fc81039825c030" &&
           sh.vs->debugName()=="vs.e6472b6ebe3a624c45191c5367488663") {
            if(!accepts(src,hdr) || !accepts(dst,hdr) || !t.linear) {
                if(t.captured<8 || !(t.captured%600))
                    Logger::info(str::format("NVR FSR declined ",accepts(src,hdr)," ",accepts(dst,hdr),
                      " linear=",bool(t.linear)," src=",src?src->image()->info().usage:0," dst=",dst->image()->info().usage));
            }else{
                auto list=beginExternalRendering();
                auto matrix=transform(t.camera,t.previous,input,t.params);
                static const float gain = env::getEnvVar("NIER_FSR_REACTIVE")=="1" ? .8f : 0.f;
                if (gain && !t.reconstructed)
                    Logger::info("NVR FSR: motion-gated reactive mask active");
                matrix.ray[3]=gain;
                list->track(t.gpu);
                t.gpu->run(list,src,t.linear,t.params,matrix);
                t.source=dst;t.ran=true;t.last=m_nierFrame;
                t.previous=t.camera;
                src=t.gpu->result.srv;
                m_descriptorState.dirtyViews(VK_SHADER_STAGE_FRAGMENT_BIT);
                ++t.reconstructed;
            }
        }
        if(t.ran) {
            auto& g=*t.gpu;
            if(dst->image()==t.source->image() && !rt.depth.view) {
                dst=g.overlay.rtv;
                m_flags.set(DxvkContextFlag::GpDirtyRenderTargets);
            }
            if(dst==g.overlay.rtv)viewport=2;
            if(src && src->image()==t.source->image()) {
                src=g.overlay.srv;
                m_descriptorState.dirtyViews(VK_SHADER_STAGE_FRAGMENT_BIT);
            }
            if(full && !rt.depth.view && format==rgba && src==g.overlay.srv &&
                ps=="fs.c61142723cd9497a7a7d789e6a73943a" &&
                sh.vs->debugName()=="vs.e6472b6ebe3a624c45191c5367488663") {
                t.final=dst;dst=g.output.rtv;
                m_flags.set(DxvkContextFlag::GpDirtyRenderTargets);
                t.done=true;
                viewport=2;
            }
        }
    }
    if(t.viewport!=viewport){
        t.viewport=viewport;
        m_flags.set(DxvkContextFlag::GpDirtyViewport);
    }
}
void DxvkContext::temporalEnd(){
    auto& t=*m_temporal;
    t.ready=t.done?t.final:temporal::View{};
    if(t.valid && (t.captured==1 || !(t.captured%3600)))
      Logger::info(str::format("NVR FSR frames=",t.captured," dispatch=",t.reconstructed," presents=",t.presented,
        " next=",bool(t.ready)," reset=",t.params.reset));
    t.source=nullptr;t.final=nullptr;t.linear=nullptr;
    t.valid=t.ran=t.done=false;
    if(t.viewport){t.viewport=0;m_flags.set(DxvkContextFlag::GpDirtyViewport);}
}
Rc<DxvkImageView> DxvkContext::temporalOutput(const Rc<DxvkImageView>& backBuffer) {
    if(!m_temporal || !m_temporal->ready || !backBuffer)return backBuffer;
    auto& t=*m_temporal;
    bool ok=t.ready->image()==backBuffer->image();
    t.ready=nullptr;
    if(!ok)return backBuffer;
    ++t.presented;
    return t.gpu->output.srv;
}
} // namespace dxvk
