// Device-free adapter for the actual batchClear, flushClears and pending-list code.
#include "nier_graph.h"
#include "nier_sync.h"
#include <cassert>
#include <cstdlib>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <vector>

using namespace dxvk;
#define unlikely(x) (x)
template<class T> using Rc = std::shared_ptr<T>;
enum class DxvkSharedHandleMode { None, External };
struct DxvkImage {
    VkExtent3D extent{};
    VkFormat format{};
    VkImageAspectFlags aspectMask = 0;
    uint32_t sampleCount = 0;
    uint64_t epoch = 0;
    struct { bool gone = false; bool load(std::memory_order) const { return gone; } } nierOwnerGone{};
    void nierInvalidate() { ++epoch; }
    bool bound = false;
    VkImageType type = VK_IMAGE_TYPE_2D;
    VkImageTiling tiling = VK_IMAGE_TILING_OPTIMAL;
    VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    uint32_t mipLevels = 1, numLayers = 1;
    VkImageCreateFlags flags = 0;
    VkImageUsageFlags usage = 0;
    bool shared = false, transient = false, unified = false, movable = true;
    struct { DxvkSharedHandleMode mode = DxvkSharedHandleMode::None; } sharing{};
    bool hasUnifiedLayout() const { return unified; }
    bool canRelocate() const { return movable; }
    const auto& info() const { return *this; }
    auto formatInfo() { return this; }
    auto handle() { return reinterpret_cast<VkImage>(this); }
    auto nierVersion() const { return epoch; }
};
struct DxvkImageView {
    DxvkImage resource;
    VkFormat format{};
    VkImageViewType viewType = VK_IMAGE_VIEW_TYPE_2D;
    auto image() { return &resource; }
    const auto& info() const { return *this; }
    VkImageSubresourceRange imageSubresources() const { return {resource.aspectMask,0,1,0,1}; }
};
static bool operator==(VkImageSubresourceRange a,VkImageSubresourceRange b) {
    return a.aspectMask==b.aspectMask && a.levelCount==b.levelCount && a.layerCount==b.layerCount &&
        a.baseMipLevel==b.baseMipLevel && a.baseArrayLayer==b.baseArrayLayer;
}
struct DxvkDeferredClear {
    Rc<DxvkImageView> imageView;
    VkImageAspectFlags discardAspects, clearAspects;
    VkClearValue clearValue{};
};
struct DxvkClearInfo {
    Rc<DxvkImageView> view;
    VkAttachmentLoadOp loadOp{},loadOpS{};
    VkClearValue clearValue{};
    VkImageAspectFlags clearAspects{},discardAspects{};
};
struct DxvkClearBatch : std::vector<DxvkClearInfo> {
    void add(std::optional<DxvkClearInfo> op) { if (op) push_back(*op); }
};
struct DxvkColorAttachmentOps {
    VkAttachmentLoadOp loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    VkClearColorValue clearValue{};
};
struct DxvkDepthAttachmentOps {
    VkAttachmentLoadOp loadOpD = VK_ATTACHMENT_LOAD_OP_LOAD, loadOpS = VK_ATTACHMENT_LOAD_OP_LOAD;
    VkClearDepthStencilValue clearValue{};
};
struct Framebuffer {
    struct Attachment { Rc<DxvkImageView> view; };
    std::vector<Attachment> targets;
    bool writable = true;
    unsigned width=0,height=0;
    bool isWritable(int,VkImageAspectFlags) const { return writable; }
    unsigned getColorAttachmentIndex(int i) const { return i; }
    auto getAttachment(int i) const { return targets.at(i); }
    int findAttachment(const Rc<DxvkImageView>& view) const {
        for (size_t i=0;i<targets.size();++i) if(targets[i].view==view) return int(i);
        return -1;
    }
    bool isFullSize(const Rc<DxvkImageView>& v) const {
        return v->resource.extent.width==width && v->resource.extent.height==height;
    }
};
struct DxvkContext {
    bool opt4() const {
        auto mode = std::getenv("NIER_MSAA");
        return mode && nier_msaa::requested(mode);
    }
    struct Device {
        bool khrLoadStoreOpNone = true;
        struct { bool separateDepthStencilAttachmentAccess = true; } khrMaintenance7;
        Device& features() { return *this; }
        Device& properties() { return *this; }
    } device, *m_device = &device;
    struct {
        struct {
            Framebuffer framebufferInfo;
            struct { DxvkColorAttachmentOps colorOps[8]; DxvkDepthAttachmentOps depthOps; } renderPassOps;
        } om;
    } m_state;
    struct PendingClear { DxvkDeferredClear op; VkImage handle; uint64_t epoch; bool carry = false; };
    std::vector<PendingClear> m_pendingClears;
    std::vector<DxvkDeferredClear> m_deferredClears;
    unsigned m_clearFolds=0,m_clearMat=0, executed=0;
    unsigned m_foldClears=1, m_clearDropped=0;
    bool m_drainClears=false, m_frameDrain=false;
    DxvkImage* m_atlasClear=nullptr;
    float lastValue = -1.f;
    bool nvrBound(DxvkImage* image) { return image->bound; }
    uint32_t nvrTarget(const DxvkImage&) const;
    bool findOverlappingDeferredResolve(DxvkImage&,VkImageSubresourceRange) { return false; }
    bool overlapsRenderTarget(DxvkImage& im,VkImageSubresourceRange) {
        for (auto& t:m_state.om.framebufferInfo.targets) if(t.view->image()==&im) return true;
        return false;
    }
    void performClears(const DxvkClearBatch& b) { executed+=b.size(); if (!b.empty()) lastValue=b[0].clearValue.color.float32[0]; }
    void flushBarriers() {}
    void spillRenderPass(bool suspend) { if(!suspend) flushClears(false); }
    void flushClears(bool);
    void nvrFinishClears(bool frame=false);
    bool nvrReplaceClear(const Rc<DxvkImageView>&,VkImageAspectFlags,VkImageAspectFlags,VkClearValue);
    void nvrTouchClear(DxvkImage*);
    struct ImageRef {
        DxvkImage* ptr_;
        auto ptr() const { return ptr_; }
        bool operator==(const ImageRef&) const = default;
    };
    struct Wind { ImageRef image; } *m_wind=nullptr;
    unsigned windRejects=0;
    void windReject(unsigned role,unsigned reason) {
        assert(role==3 && reason==131072);
        ++windRejects;
    }
    void copyAccess(ImageRef srcImage,ImageRef dstImage);
    void readAccess(ImageRef srcImage);
    void nvrConsumeClears(bool,DxvkClearBatch&);
    std::optional<DxvkClearInfo> batchClear(const Rc<DxvkImageView>&,int32_t,
        VkImageAspectFlags,VkImageAspectFlags,VkClearValue);
    Rc<DxvkImageView> queue(VkFormat fmt,unsigned samples,unsigned w,unsigned h,unsigned aspects=0) {
        auto view=std::make_shared<DxvkImageView>();
        unsigned mask=fmt==VK_FORMAT_D24_UNORM_S8_UINT?6:fmt==VK_FORMAT_D32_SFLOAT?2:1;
        view->resource={{w,h,1},fmt,mask,samples};
        view->resource.usage=VK_IMAGE_USAGE_SAMPLED_BIT | (mask==1 ?
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
        view->format=fmt;
        VkClearValue v{};
        if (mask==1) v.color.float32[0]=0.375f;
        else v.depthStencil={0.75f,93};
        m_deferredClears.push_back({view,0,aspects?aspects:mask,v});
        return view;
    }
};
#include "clear_methods.inc"

static void negatives() {
    for (unsigned mode=0; mode<9; ++mode) {
        DxvkContext ctx;
        auto& fb=ctx.m_state.om.framebufferInfo;
        auto v=ctx.queue(VK_FORMAT_D24_UNORM_S8_UINT,ctx.opt4()?4:8,2560,1440,mode==8?4:2);
        ctx.flushClears(true);
        assert(ctx.m_pendingClears.size()==1);
        fb.width=mode==0?2000:2560;
        fb.height=1440;
        fb.writable=mode!=1;
        v->resource.bound=mode==2;
        if(mode==3) ++v->resource.epoch;
        if(mode==4) ctx.nvrTouchClear(v->image());
        if(mode==5) ctx.nvrFinishClears();
        if(mode==6) ctx.m_pendingClears[0].handle=VK_NULL_HANDLE;
        fb.targets.push_back({v});
        ctx.flushClears(true);
        assert(ctx.m_pendingClears.empty());
        const auto& d=ctx.m_state.om.renderPassOps.depthOps;
        assert((d.loadOpD==VK_ATTACHMENT_LOAD_OP_CLEAR)==(mode==7));
        assert((d.loadOpS==VK_ATTACHMENT_LOAD_OP_CLEAR)==(mode==8));
        if(mode==7) assert(d.clearValue.depth==0.75f);
        if(mode==8) assert(d.clearValue.stencil==93);
        assert(ctx.executed==(mode<7) && ctx.m_clearFolds==(mode>=7));
        ctx.m_state.om.renderPassOps={};
        ctx.flushClears(true);
        assert(d.loadOpD==VK_ATTACHMENT_LOAD_OP_LOAD && d.loadOpS==VK_ATTACHMENT_LOAD_OP_LOAD);
    }
    for (unsigned mode=0;mode<8;++mode) {
        DxvkContext ctx;
        auto& i=ctx.queue(VK_FORMAT_B10G11R11_UFLOAT_PACK32,1,2560,1440)->resource;
        if(mode==0) i.shared=true;
        if(mode==1) i.unified=true;
        if(mode==2) i.movable=false;
        if(mode==3) i.sharing.mode=DxvkSharedHandleMode::External;
        if(mode==4) i.flags=VK_IMAGE_CREATE_ALIAS_BIT;
        if(mode==5) i.usage|=VK_IMAGE_USAGE_STORAGE_BIT;
        if(mode==6) i.bound=true;
        ctx.flushClears(true);
        assert(ctx.executed==(mode<7) && ctx.m_pendingClears.size()==(mode==7));
        ctx.nvrFinishClears();
        assert(ctx.executed==1 && ctx.m_clearMat==(mode==7));
    }
    DxvkContext off;
    off.m_foldClears=false;
    off.queue(VK_FORMAT_D32_SFLOAT,1,2048,2048);
    off.flushClears(true);
    assert(off.executed==1 && !off.m_clearFolds && off.m_pendingClears.empty());
}

static void lazy() {
    for (unsigned fault=0; fault<17; ++fault) {
        DxvkContext ctx;
        ctx.m_foldClears=2;
        auto v=ctx.queue(VK_FORMAT_R32_SFLOAT,1,2048,2048);
        ctx.flushClears(true);
        if (fault!=0) ctx.m_atlasClear=v->image();
        ctx.nvrFinishClears(true);
        ctx.m_atlasClear=nullptr;
        if (!fault) {
            assert(ctx.executed==1 && ctx.m_pendingClears.empty());
            continue;
        }
        // The extra Present flush and blit must not drain the carried entry.
        ctx.nvrFinishClears(true);
        ctx.nvrFinishClears(true);
        assert(ctx.m_pendingClears.size()==1 && !ctx.executed);
        auto image=v->image();
        if (fault==1) {
            for (int i=0;i<100;++i) {
                VkClearValue next{};
                next.color.float32[0]=float(i);
                assert(ctx.nvrReplaceClear(v,1,0,next));
                assert(!ctx.m_pendingClears[0].carry);
                ctx.m_atlasClear=image;
                ctx.nvrFinishClears(true);
                ctx.m_atlasClear=nullptr;
            }
            assert(ctx.m_clearDropped==100 && !ctx.executed && image->epoch==100);
            ctx.nvrTouchClear(image);
            assert(ctx.lastValue==99.f);
        } else if (fault==2) {
            image->nierOwnerGone.gone=true;
            std::weak_ptr<DxvkImageView> owner=v;
            v.reset();
            assert(!owner.expired());
            ctx.nvrFinishClears(true);
            assert(owner.expired());
        } else if (fault==3) {
            image->bound=true;
            ctx.flushClears(true);
        } else if (fault==4) {
            ctx.nvrFinishClears();
        } else if (fault==5) {
            auto& fb=ctx.m_state.om.framebufferInfo;
            fb.targets.push_back({v});
            fb.width=fb.height=2048;
            ctx.flushClears(true);
            assert(ctx.m_clearFolds==1 && ctx.m_pendingClears.empty());
            assert(ctx.m_state.om.renderPassOps.colorOps[0].clearValue.float32[0]==.375f);
            continue;
        } else if (fault>=14) {
            DxvkImage other;
            DxvkContext::Wind wind{{image}};
            ctx.m_wind=&wind;
            ctx.copyAccess({&other},{&other});
            assert(!ctx.executed);
            if (fault==14) ctx.readAccess({image});
            if (fault==15) ctx.copyAccess({image},{&other});
            if (fault==16) ctx.copyAccess({&other},{image});
            assert(ctx.windRejects==unsigned(fault==16));
            ctx.m_wind=nullptr;
            assert(ctx.lastValue==.375f);
        } else {
            auto next=v;
            if (fault==6) next=std::make_shared<DxvkImageView>(*v);
            if (fault==7) ++image->epoch;
            if (fault==8) ctx.m_pendingClears.front().handle=VK_NULL_HANDLE;
            if (fault==9) image->shared=true;
            if (fault==10) image->bound=true;
            if (fault==11) v->format=VK_FORMAT_R32_UINT;
            assert(!ctx.nvrReplaceClear(next,fault==12?2:1,fault==13?1:0,{}));
            ctx.nvrTouchClear(image);
        }
        assert(ctx.m_clearMat==1 && ctx.executed==1 && ctx.m_pendingClears.empty());
        ctx.nvrTouchClear(nullptr);
        assert(ctx.executed==1);
    }
    std::cout<<"PASS 100 cross-frame replacements, readback, copy source and destination, lifetime, shutdown, draw, descriptor and stale guards\n";
}

int main() {
    lazy();
    negatives();
    DxvkContext ctx;
    const char* mode=std::getenv("NIER_FOLD_CLEARS");
    ctx.m_foldClears=nier_graph::mode(mode?mode:"");
    assert(ctx.m_foldClears==(mode?unsigned(*mode-'0'):2u));
    const bool carry=ctx.m_foldClears==2;
    Rc<DxvkImageView> atlas;
    std::map<unsigned,Rc<DxvkImageView>> views;
    std::map<std::string,unsigned> hits;
    unsigned frames=0,splits=0,across=0,id,fmt,samples,width,height,count;
    std::string op,role;
    while(std::cin>>op) {
        auto& fb=ctx.m_state.om.framebufferInfo;
        if(op=="frame") {
            std::cin>>id;
            ctx.nvrFinishClears(true);
            ctx.m_atlasClear=nullptr;
            ctx.nvrFinishClears(true);
            assert(ctx.m_pendingClears.size()==size_t(carry && frames));
            views.clear();
            fb={};
            ++frames;
        } else if(op=="clear") {
            std::cin>>role>>id>>fmt>>samples>>width>>height;
            if (ctx.opt4() && samples == 8) samples = 4;
            if (carry && role=="R01" && atlas) {
                assert(ctx.nvrReplaceClear(atlas,1,0,{}));
                views[id]=atlas;
            } else {
                views[id]=ctx.queue(VkFormat(fmt),samples,width,height);
                if (role=="R01") atlas=views[id];
                if (!ctx.m_foldClears) ctx.flushClears(false);
            }
        } else if(op=="touch") {
            std::cin>>id;
            ctx.nvrTouchClear(views.at(id)->image());
        } else if(op=="split") {
            ctx.spillRenderPass(true);
            fb={};
            ++splits;
            for (auto& item:ctx.m_pendingClears)
                across+=item.op.imageView->resource.extent.width==2560;
        } else {
            assert(op=="pass");
            std::cin>>role>>width>>height>>count;
            if (role=="R09" && carry) ctx.m_atlasClear=atlas->image();
            fb={};
            fb.width=width;
            fb.height=height;
            for(unsigned i=0;i<count;++i) {
                std::cin>>id>>fmt;
                auto v=views.at(id);
                assert(v->format==VkFormat(fmt));
                fb.targets.push_back({v});
            }
            ctx.m_state.om.renderPassOps={};
            unsigned start=ctx.m_clearFolds;
            ctx.flushClears(true);
            if(!ctx.m_foldClears) continue;
            if(start!=ctx.m_clearFolds) hits[role]+=ctx.m_clearFolds-start;
            for(unsigned i=0;i<count;++i) {
                const auto& ops=ctx.m_state.om.renderPassOps;
                unsigned mask=fb.targets[i].view->resource.aspectMask;
                if(mask==1) {
                    assert(ops.colorOps[i].loadOp==VK_ATTACHMENT_LOAD_OP_CLEAR);
                    assert(ops.colorOps[i].clearValue.float32[0]==0.375f);
                } else {
                    assert(ops.depthOps.loadOpD==VK_ATTACHMENT_LOAD_OP_CLEAR);
                    assert(ops.depthOps.clearValue.depth==0.75f);
                    if(mask==6) assert(ops.depthOps.loadOpS==VK_ATTACHMENT_LOAD_OP_CLEAR && ops.depthOps.clearValue.stencil==93);
                }
            }
        }
        assert(std::cin);
    }
    ctx.nvrFinishClears();
    assert(frames==100);
    if(!ctx.m_foldClears){
        assert(ctx.executed==5*frames && !ctx.m_clearMat && !ctx.m_clearFolds && !ctx.m_clearDropped);
        std::cout<<"PASS mode=0 frames="<<frames<<" separate clears="<<ctx.executed<<"\n";
        return 0;
    }
    for(auto& [name,n]:hits) std::cout<<name<<" "<<n<<" folds\n";
    assert(frames && across && ctx.m_clearFolds==4*frames && ctx.m_clearMat==(carry?1:frames));
    assert(ctx.m_clearDropped==(carry?frames-1:0));
    std::cout<<"mode="<<ctx.m_foldClears<<" clearDropped="<<ctx.m_clearDropped<<" ";
    assert(hits["R09"]==frames && hits["R17"]==2*frames && hits["R26"]==frames);
    assert(ctx.executed==ctx.m_clearMat);
    std::cout<<"PASS frames="<<frames<<" clearFolds="<<ctx.m_clearFolds<<" clearMat="<<ctx.m_clearMat
             <<" CB changes="<<splits<<" main/skin clear crossings="<<across<<"\n";
}
