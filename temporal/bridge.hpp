#pragma once
#include "../util/nvr_fsr.h"
#include "temporal/input_views.hpp"
#include "temporal/interface.hpp"
#include <chrono>

namespace dxvk {
namespace temporal {
using namespace nvr::fsr;
using View=Rc<DxvkImageView>;
constexpr VkFormat hdr=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
constexpr VkFormat rgba=VK_FORMAT_R8G8B8A8_UNORM;

struct Target {
    Rc<DxvkImage> texture;
    View rtv,srv,storage;
    Target()=default;
    explicit Target(DxvkDevice* dev,Size display) {
        init(dev,display,hdr,"NVR reconstructed scene",true);
    }
    void init(DxvkDevice* device,Size display,VkFormat format,const char* name,bool writable=false) {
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

inline bool accepts(const View& v,VkFormat f,Size size) {
    if(!v || v->info().viewType!=VK_IMAGE_VIEW_TYPE_2D || v->info().format!=f)return false;
    const auto& i=v->image()->info();
    return i.type==VK_IMAGE_TYPE_2D && i.extent.width==size.x && i.extent.height==size.y &&
           i.extent.depth==1 && i.mipLevels==1 && i.numLayers==1 && i.sampleCount==1 &&
           (i.usage&VK_IMAGE_USAGE_TRANSFER_SRC_BIT) && i.layout!=VK_IMAGE_LAYOUT_UNDEFINED &&
           !i.transient && !i.shared && i.tiling==VK_IMAGE_TILING_OPTIMAL;
}

struct Sampled final : public RcObject {
    View src,depth;
    InputViews views;
    Sampled(const Api& a,const Graph& g,const Motion& m,const View& rgb,const View& z)
        :src(rgb),depth(z),views(a,g,m,rgb->handle(),z->handle()) {}
};

struct UiTargets final : public RcObject {
    Target overlay,scratch[2],output;
    UiTargets(DxvkDevice* dev,Size display) {
        overlay.init(dev,display,hdr,"NVR UI overlay");
        for(auto& target:scratch)target.init(dev,display,rgba,"NVR UI scratch");
        output.init(dev,display,rgba,"NVR UI output");
    }
};

struct Gpu final : public RcObject {
    Api api;
    Target result;
    Graph graph;
    Motion reconstruct;
    bool initial=true;
    explicit Gpu(DxvkDevice* dev,Size input,Size display):
        api(dev->vkd()->device(),dev->adapter()->memoryProperties(),
            [vk=dev->vkd()](VkDevice,const char* n){return vk->sym(n);}),
        result(dev,display),graph(api,input,display,hdr,result.storage->handle()),reconstruct(api,graph) {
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
    Rc<Sampled> bindings;
    bool warned=false,reported=false;
    static bool enabled(){return nvr_fsr::sampleInputs;}
    bool useInputs(const View& src,const View& depth){
        if(!enabled())return false;
        if(!((src->image()->info().usage & depth->image()->info().usage)&VK_IMAGE_USAGE_SAMPLED_BIT))
            return false;
        try {
            auto key=depth->info();
            key.usage=VK_IMAGE_USAGE_SAMPLED_BIT;
            auto sample=depth->image()->createView(key);
            if(!sample || !sample->handle() || !src->handle())return false;
            if(!bindings || bindings->src!=src || bindings->depth!=sample ||
               bindings->views.color!=src->handle() || bindings->views.distance!=sample->handle())
                bindings=new Sampled(api,graph,reconstruct,src,sample);
            if(!reported) {
                Logger::info("NVR FSR sampled game HDR and R32 directly");
                reported=true;
            }
            return true;
        }catch(const std::exception& e) {
            if(!warned)Logger::warn(str::format("NVR FSR using copied inputs: ",e.what()));
            warned=true;
            return false;
        }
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
        const auto colorLayout=src->image()->queryLayout(src->image()->getAvailableSubresources());
        const auto depthLayout=depth->image()->queryLayout(depth->image()->getAvailableSubresources());
        constexpr auto read=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        if(colorLayout!=VK_IMAGE_LAYOUT_UNDEFINED && depthLayout!=VK_IMAGE_LAYOUT_UNDEFINED && useInputs(src,depth)) {
            list->track(bindings);
            transition(cmd,src->image(),colorLayout,read);
            transition(cmd,depth->image(),depthLayout,read);
            reconstruct.run(cmd,matrix,bindings->views.motion);
            graph.run(cmd,params,VK_NULL_HANDLE,0,&bindings->views.graph);
            transition(cmd,src->image(),read,colorLayout);
            transition(cmd,depth->image(),read,depthLayout);
        } else {
            import(cmd,graph.color,src);
            import(cmd,reconstruct.distance,depth);
            api.barrier(cmd);
            reconstruct.run(cmd,matrix);
            graph.run(cmd,params);
        }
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
    nvr::fsr::Size input{},display{};
    Rc<temporal::Gpu> gpu;
    Rc<temporal::UiTargets> targets;
    temporal::View source,scratch[2],final,ready,linear;
    bool ui=false,uiFailed=false;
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
        }else if(viewport==3 && nvr::ui::alignmentBorder(sc.offset.x,sc.offset.y,
                sc.extent.width,sc.extent.height,input.x,input.y,display.x,display.y)) {
            nvr::ui::cropViewportAxis(v.x,v.width,sc.offset.x,sc.extent.width,display.x);
            nvr::ui::cropViewportAxis(v.y,v.height,sc.offset.y,sc.extent.height,display.y);
            sc={{0,0},{display.x,display.y}};
        }else if(viewport==2 || viewport==3) {
            const float x=float(display.x)/input.x,y=float(display.y)/input.y;
            v.x*=x;v.width*=x;v.y*=y;v.height*=y;
            nvr::ui::scaleSpan(sc.offset.x,sc.extent.width,input.x,display.x);
            nvr::ui::scaleSpan(sc.offset.y,sc.extent.height,input.y,display.y);
        }
    }
};
static void ensureTemporal(std::shared_ptr<NierTemporal>& state,DxvkDevice* dev,
                           nvr::fsr::Size input,nvr::fsr::Size display) {
    if(state && state->input==input && state->display==display)return;
    state=std::make_shared<NierTemporal>();
    state->input=input;
    state->display=display;
    const auto& features=dev->features().core.features;
    state->disabled=!dev->features().vk12.vulkanMemoryModelDeviceScope ||
        !features.shaderStorageImageExtendedFormats || !features.shaderStorageImageWriteWithoutFormat;
}

void DxvkContext::temporalCamera(const std::array<float,32>& camera,uint32_t width,uint32_t height) {
    using namespace temporal;
    auto out=nvr_fsr::outputFor(width,height);
    if(!m_nierShadow || !out)return;
    const Size input{width,height}, display{out.w,out.h};
    ensureTemporal(m_temporal,m_device.ptr(),input,display);
    auto& t=*m_temporal;
    if(nvr::ui::titleView(camera) || !validCamera(camera)) {
        t.valid=false;
        t.last=0;
        return;
    }
    if(t.disabled)return;
    if(!t.gpu) {
        try {
            t.gpu=new Gpu(m_device.ptr(),input,display);
            DxvkImageUsageInfo retained;
            retained.stableGpuAddress=VK_TRUE;
            if(!ensureImageCompatibility(t.gpu->result.texture,retained))
                throw std::runtime_error("FSR display storage cannot be pinned");
            Logger::info(str::format("NVR FSR 3.1.4 ",input.x,"x",input.y," to ",display.x,"x",display.y," graph bytes=",t.gpu->graph.imageBytes()));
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
    if(!m_nierShadow)return;
    auto& rt=m_state.om.renderTargets;
    auto& dst=rt.color[0].view;
    // Ignore unrelated offscreen sizes. Only a configured scene grid can
    // replace the current state, even on frames without a camera upload.
    if(dst && dst->info().format==hdr && !rt.depth.view) {
        const auto& info=dst->image()->info();
        const Size size{info.extent.width,info.extent.height};
        if(auto out=nvr_fsr::outputFor(size.x,size.y))
            ensureTemporal(m_temporal,m_device.ptr(),size,{out.w,out.h});
    }
    if(!m_temporal)return;
    auto& t=*m_temporal;
    const auto input=t.input;
    auto& gp=m_state.gp;
    const auto& vp=m_state.vp.viewports[0];
    const auto& sh=gp.shaders;
    unsigned viewport=0;
    // The occluder prefix deliberately unbinds the fragment stage. It
    // must use exactly the same subpixel offset as its later LEQUAL draw.
    // Otherwise an unjittered depth can reject the actual scene surface.
    if(t.valid && !t.ui && !sh.fs && sh.vs && dst && !t.ran && indexed && rt.depth.view &&
       m_state.vp.viewportCount==1 && vp.width==float(input.x) &&
       vp.height==-float(input.y) && dst->info().format==VK_FORMAT_R32_SFLOAT &&
       sh.vs->debugName()=="vs.eac4ef0e3d9c5ac08bd55608bdfaf880" &&
       accepts(dst,VK_FORMAT_R32_SFLOAT,input))
        viewport=1;
    auto& src=m_resources[0].imageView;
    if(t.ui) {
        auto redirect=[&](View& view,const View& original,const Target& target){
            if(view && original && view->image()==original->image()) {
                view=target.srv;
                m_descriptorState.dirtyViews(VK_SHADER_STAGE_FRAGMENT_BIT);
            }
        };
        for(unsigned slot=0;slot<4;++slot) {
            auto& view=m_resources[slot].imageView;
            redirect(view,t.source,t.targets->overlay);
            for(unsigned i=0;i<2;++i)redirect(view,t.scratch[i],t.targets->scratch[i]);
        }
    }
    if(t.ui && dst && !rt.depth.view && dst->image()==t.source->image()) {
        dst=t.targets->overlay.rtv;
        m_flags.set(DxvkContextFlag::GpDirtyRenderTargets);
    }
    if(dst && sh.fs && sh.vs && m_state.vp.viewportCount==1) {
        bool full=vp.width==float(input.x) && vp.height==-float(input.y);
        const auto format=dst->info().format;
        const auto& vs=sh.vs->debugName();
        const auto& ps=sh.fs->debugName();
        const bool copyVs=vs=="vs.e6472b6ebe3a624c45191c5367488663";
        const bool smaaVs=vs=="vs.9c40d9a945f78f7c3d92a16b8eaae732";
        if(t.valid && !t.ui && !t.ran && full && rt.depth.view && indexed &&
           (format==VK_FORMAT_R32_SFLOAT || format==hdr)) {
            if(format==VK_FORMAT_R32_SFLOAT && accepts(dst,VK_FORMAT_R32_SFLOAT,input))t.linear=dst;
            if(!smaaVs && !copyVs)viewport=1;
        }
        const bool scene=copyVs && !indexed && ps=="fs.650a50528ad6762cc9fc81039825c030";
        const bool menu=copyVs && ps=="fs.cb2c896b04283017c4d51d4ea703f4cc";
        // Pause/Map finishes SMAA here. Only redirect its output, keeping
        // both inputs at scene resolution and FSR exclusive to the scene pass.
        const bool smaa=smaaVs && !indexed && ps=="fs.7d281e9aa397a63d11c7c73cb025fbe0";
        if(!t.ui && !t.uiFailed && full && !rt.depth.view && format==hdr &&
           (scene || menu || smaa) && accepts(dst,hdr,input)) {
            if(!t.targets) {
                try {
                    Rc<UiTargets> targets=new UiTargets(m_device.ptr(),t.display);
                    initImage(targets->overlay.texture,VK_IMAGE_LAYOUT_UNDEFINED);
                    for(auto& target:targets->scratch)initImage(target.texture,VK_IMAGE_LAYOUT_UNDEFINED);
                    initImage(targets->output.texture,VK_IMAGE_LAYOUT_UNDEFINED);
                    t.targets=targets;
                }catch(const std::exception& e) {
                    t.uiFailed=true;
                    Logger::err(str::format("NVR UI init ",e.what()));
                }
            }
            if(t.targets && scene && t.valid && t.gpu && accepts(src,hdr,input) && t.linear) {
                auto list=beginExternalRendering();
                auto matrix=transform(t.camera,t.previous,input,t.params);
                static const float gain = env::getEnvVar("NIER_FSR_REACTIVE")=="1" ? .8f : 0.f;
                if (gain && !t.reconstructed)
                    Logger::info("NVR FSR: motion-gated reactive mask active");
                matrix.ray[3]=gain;
                list->track(t.gpu);
                t.gpu->run(list,src,t.linear,t.params,matrix);
                t.ran=true;t.last=m_nierFrame;
                t.previous=t.camera;
                src=t.gpu->result.srv;
                m_descriptorState.dirtyViews(VK_SHADER_STAGE_FRAGMENT_BIT);
                ++t.reconstructed;
            }
            if(t.targets) {
                t.source=dst;
                t.ui=true;
                dst=t.targets->overlay.rtv;
                m_flags.set(DxvkContextFlag::GpDirtyRenderTargets);
            }
        }
        if(t.ui) {
            auto& ui=*t.targets;
            const bool present=ps=="fs.c61142723cd9497a7a7d789e6a73943a";
            if(!rt.depth.view && format==rgba && !present && accepts(dst,rgba,input) &&
                     (src==ui.overlay.srv || src==ui.scratch[0].srv || src==ui.scratch[1].srv)) {
                // c8c2d4b6 samples the previous RGBA pass. Never bind its
                // sampled image as the render target, even on logical reuse.
                unsigned slot=src==ui.scratch[0].srv ? 1 : 0;
                if(src==ui.overlay.srv && t.scratch[0] && t.scratch[0]->image()!=dst->image())
                    slot=1;
                auto& other=t.scratch[1-slot];
                if(other && other->image()==dst->image())other=nullptr;
                t.scratch[slot]=dst;
                dst=ui.scratch[slot].rtv;
                m_flags.set(DxvkContextFlag::GpDirtyRenderTargets);
            }else if(!t.done && full && !rt.depth.view && format==rgba &&
                     src==ui.overlay.srv && present && copyVs) {
                t.final=dst;
                dst=ui.output.rtv;
                m_flags.set(DxvkContextFlag::GpDirtyRenderTargets);
                t.done=true;
            }else if(!rt.depth.view && format==rgba) {
                for(auto& view:t.scratch)
                    if(view && view->image()==dst->image())view=nullptr;
            }
        }
    }
    if(t.ui) {
        const auto& ui=*t.targets;
        if(dst==ui.overlay.rtv || dst==ui.scratch[0].rtv || dst==ui.scratch[1].rtv)viewport=2;
        if(dst==ui.output.rtv)viewport=3;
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
    if(!t.ran)t.last=0;
    for(auto& view:t.scratch)view=nullptr;
    t.source=nullptr;t.final=nullptr;t.linear=nullptr;
    t.ui=t.valid=t.ran=t.done=false;
    if(t.viewport){t.viewport=0;m_flags.set(DxvkContextFlag::GpDirtyViewport);}
}
Rc<DxvkImageView> DxvkContext::temporalOutput(const Rc<DxvkImageView>& backBuffer) {
    if(!nvr_fsr::saveChoice())Logger::warn("NVR FSR preference write failed");
    if(!m_temporal || !backBuffer)return backBuffer;
    const auto& info=backBuffer->image()->info();
    auto out=nvr_fsr::outputFor(info.extent.width,info.extent.height);
    if(info.extent.width!=m_temporal->input.x || info.extent.height!=m_temporal->input.y ||
       !out.matches(m_temporal->display.x,m_temporal->display.y)) {
        Logger::info("NVR FSR retired old resolution");
        m_temporal.reset();
        return backBuffer;
    }
    if(!m_temporal->ready)return backBuffer;
    auto& t=*m_temporal;
    bool ok=t.ready->image()==backBuffer->image();
    t.ready=nullptr;
    if(!ok)return backBuffer;
    if(!t.presented)
        Logger::info(str::format("NVR FSR presenting ",t.input.x,"x",t.input.y," -> ",t.display.x,"x",t.display.y));
    ++t.presented;
    return t.targets->output.srv;
}
} // namespace dxvk
