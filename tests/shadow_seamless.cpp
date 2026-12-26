// Device-free recorder for the production atlas consumer, draw and resolve paths.
#include "nvr30.h"
#include "nier_msaa.h"
namespace nier_msaa = dxvk::nier_msaa;
#include "../util/rc/util_rc.h"
#include "../util/rc/util_rc_ptr.h"
#include <cassert>
#include <cstdio>
#include <memory>
#include <sstream>
#include <vector>
namespace nvr30 = dxvk::nvr30;
using dxvk::Rc;
using dxvk::RcObject;
namespace env {
  std::string option;
  std::string getExeName() { return "NieRAutomata.exe"; }
  std::string getEnvVar(std::string key) {
    if (key=="SteamAppId") return "524220";
    if (key=="NIER_SHADOW_SEAMLESS") return option;
    if (key=="NIER_SEED_ONCE" || key=="NIER_WIND_QUERY") return "1";
    assert(key=="NIER_SHADOW_SLICE" || key=="NIER_JOIN_RELEASE");
    return "2";
  }
}
namespace str {
  template<typename... T> std::string format(T... args) {
    std::ostringstream s;
    (s << ... << args);
    return s.str();
  }
}
struct Logger {
  static inline std::vector<std::string> lines;
  static void info(std::string s) { lines.push_back(s); }
};
struct DxvkBuffer : RcObject {
  nvr30::Planes bytes{};
  void* mapPtr(int) { return bytes.data(); }
};
struct DxvkBufferSlice { Rc<DxvkBuffer> buffer; };
struct DxvkImageView;
struct DxvkImage : RcObject {
  unsigned epoch=1, sampleCount, numLayers=1, mipLevels=1;
  bool shared=false;
  VkFormat format=VK_FORMAT_R8G8B8A8_UNORM;
  VkExtent3D extent={2560,1440,1};
  unsigned usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  VkImageLayout layout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  unsigned depth=0xabcdef, stencil=0;
  explicit DxvkImage(unsigned samples):sampleCount(samples) {}
  auto handle() { return reinterpret_cast<VkImage>(this); }
  auto nierVersion() { return epoch; }
  auto& info() { return *this; }
  auto pickLayout(VkImageLayout l) { return l; }
  DxvkImageView* createView(DxvkImage&);
};
struct DxvkImageView : RcObject {
  Rc<DxvkImage> im;
  explicit DxvkImageView(unsigned samples):im(new DxvkImage(samples)) {}
  auto image() { return im.ptr(); }
  auto& info() { return *image(); }
  bool isMultisampled() { return info().sampleCount>1; }
};
DxvkImageView* DxvkImage::createView(DxvkImage&) { std::abort(); }
struct DxvkRenderTargets {
  struct Attachment { Rc<DxvkImageView> view; } color[8],depth;
};
struct DxvkDepthBounds {
  float min=0,max=1;
  bool operator==(const DxvkDepthBounds&) const = default;
};
struct Depth {
  bool stencil=true, test=false;
  bool depthTest() const { return test; }
  bool stencilTest() const { return stencil; }
  void setStencilTest(bool b) { stencil=b; }
  VkStencilOpState stencilOpFront() const {
    return {VK_STENCIL_OP_KEEP,VK_STENCIL_OP_INCREMENT_AND_WRAP,VK_STENCIL_OP_KEEP,
            VK_COMPARE_OP_NOT_EQUAL,255,255,1};
  }
  bool operator==(const Depth&) const = default;
};
auto convertStencilOp(VkStencilOpState op,bool) { return op; }
struct Shader { std::string name; auto debugName() const { return name; } };
struct Pipeline {
  bool enableAlphaToCoverage() const { return false; }
  unsigned mask=255;
  unsigned sampleMask() const { return mask; }
  bool blendEnable() const { return false; }
  int colorWriteMask() const { return 15; }
  bool enableLogicOp() const { return false; }
  bool feedbackLoop() const { return false; }
};
enum class DxvkContextFlag { GpDirtyViewport };
enum class DxvkCmdBuffer { ExecBuffer };
template<typename T,unsigned> using small_vector=std::vector<T>;
struct DxvkResourceAccess {
  DxvkImage& image;
  VkImageSubresourceRange range;
  VkImageLayout layout;
  VkPipelineStageFlags2 stage;
  VkAccessFlags2 access;
  bool discard;
};
struct Context {
  bool optIn=false;
#include "filter_state.inc"
#include "shadow.inc"
  static constexpr unsigned MaxNumRenderTargets=8;
  Shader vs{"vs.05b2d0e65872353e9501b61d5c65c1fe"},fs{"fs.096e7389bcb3fd0ef4ef37da4cc1e426"};
  struct {
    struct { DxvkRenderTargets renderTargets; } om;
    struct {
      struct { Shader *vs,*fs,*gs,*tcs,*tes; } shaders;
      struct { Pipeline ms,omBlend[8],om; } state;
    } gp;
    struct {
      Depth depthStencilState;
      unsigned stencilReference=1,cullMode=VK_CULL_MODE_BACK_BIT,frontFace=VK_FRONT_FACE_CLOCKWISE;
      DxvkDepthBounds depthBounds;
    } dyn;
    struct {
      unsigned viewportCount=1;
      VkViewport viewports[1]={{0,1440,2560,-1440,0,1}};
      VkRect2D scissorRects[1]={{{0,0},{2560,1440}}};
    } vp;
  } m_state{};
  struct { unsigned dirty=0; void set(DxvkContextFlag) { ++dirty; } } m_flags;
  Context* m_cmd=this;
  Rc<DxvkImageView> src=new DxvkImageView(8),dst=new DxvkImageView(1),ds=new DxvkImageView(8);
  DxvkBufferSlice m_uniformBuffers[11];
  nvr30::Planes expected{};
  unsigned m_nierFrame=0,m_sliceLimit=32,m_sliceMode=0;
  bool m_reduceVolume=false,m_seedOnce=false,m_windQuery=false,m_nvrJoin=false,m_nvrExtend=false;
  bool canUseDescriptorHeap() { return false; }
  bool canUseDescriptorBuffer() { return false; }
  unsigned r10=0,r11=0,x1=0,sync=0,spills=0,fallback=0,binds=0,tracks=0;
  VkRect2D regions[16]{};
  Context() {
    auto device=this;
#include "options.inc"
#include "join_options.inc"
#include "seamless.inc"
    assert(m_seedOnce && m_windQuery && m_sliceMode==2 && m_nvrJoin && m_nvrExtend);
    m_lightMode=2;
    m_nierShadow=true;
    ds->info().format=VK_FORMAT_D24_UNORM_S8_UINT;
    ds->info().layout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    m_state.gp.shaders={&vs,&fs};
    m_state.om.renderTargets.color[0].view=src;
    m_state.om.renderTargets.depth.view=m_nierBlank=ds;
    m_filter[3]={src,dst,1,1};
    m_slice.view=new DxvkImageView(1);
    m_slice.handle=m_slice.view->image()->handle();
    m_slice.known=m_slice.accepted=true;
  }
  void endFrame() {
#include "count_frame.inc"
  }
  ~Context() {
#include "destroy.inc"
  }
  void atlasReject(unsigned) { std::abort(); }
  void track(Rc<ShadowCache::Slot> s) { assert(s==m_slice.staged); ++tracks; }
  void bindUniformBuffer(unsigned stage,unsigned slot,DxvkBufferSlice b) {
    assert(stage==VK_SHADER_STAGE_FRAGMENT_BIT && slot==10);
    m_uniformBuffers[slot]=std::move(b);
    ++binds;
  }
  bool drawNierVolume(const VkDrawIndirectCommand*) { std::abort(); }
  void bindRenderTargets(DxvkRenderTargets rt,unsigned feedback) {
    assert(!feedback);
    m_state.om.renderTargets=std::move(rt);
  }
  void setDepthStencilState(Depth d) { m_state.dyn.depthStencilState=d; }
  void clearRenderTarget(Rc<DxvkImageView> v,unsigned aspect,VkClearValue val,unsigned discard) {
    assert(v==ds && aspect==VK_IMAGE_ASPECT_STENCIL_BIT && !discard);
    v->info().stencil=val.depthStencil.stencil;
  }
  template<bool Indexed> void drawGeneric(unsigned n,const VkDrawIndirectCommand* d) {
    auto& rt=m_state.om.renderTargets;
    assert(!Indexed && n==1 && d->vertexCount==4 && d->instanceCount==1);
    if (rt.depth.view) {
      assert(rt.depth.view==ds && rt.color[0].view==src);
      ++fallback;
      return;
    }
    assert(!m_state.dyn.depthStencilState.stencilTest());
    assert(m_uniformBuffers[10].buffer->bytes==expected);
    auto& sc=m_state.vp.scissorRects[0];
    if (rt.color[0].view==dst) {
      assert(!sc.offset.x && !sc.offset.y && sc.extent.width==2560 && sc.extent.height==1440);
      ++r10;
    } else {
      assert(rt.color[0].view==src && sc.extent.width==160);
      regions[r11++%16]=sc;
    }
  }
  void spillRenderPass(bool finish) {
    assert(finish);
    auto& image=m_state.om.renderTargets.color[0].view->info();
    image.layout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ++image.epoch;
    ++spills;
  }
  void syncResources(DxvkCmdBuffer,unsigned n,DxvkResourceAccess* a) {
    assert(n==2 && &a[0].image==dst->image() && &a[1].image==src->image());
    assert(a[0].access==VK_ACCESS_2_TRANSFER_WRITE_BIT && a[1].access==VK_ACCESS_2_TRANSFER_READ_BIT);
    for (unsigned i=0;i<n;++i) a[i].image.layout=a[i].layout;
    ++a[0].image.epoch;
    ++sync;
  }
  void cmdResolveImage(VkResolveImageInfo2* op) {
    assert(op->srcImage==src->info().handle() && op->dstImage==dst->info().handle());
    assert(op->regionCount==16 && op->srcImageLayout==VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL &&
           op->dstImageLayout==VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    for (unsigned i=0;i<16;++i) {
      auto& p=op->pRegions[i];
      assert(p.srcOffset.x==int(i*160) && p.srcOffset.y==regions[i].offset.y &&
             p.extent.width==160 && p.extent.height==regions[i].extent.height);
    }
    ++x1;
  }
  template<typename... T> void copyImage(T...) { std::abort(); }
  template<typename... T> void resolveImageRp(T...) { std::abort(); }
#include "dispatch.inc"
#include "filter_draw.inc"
#include "consumer.inc"
  void frame(bool on) {
    auto& a=m_slice;
    auto p=std::make_shared<nvr30::Packet>();
    a.plan=p;
    p->tiles=15;
    ++a.view->info().epoch;
    a.active=m_nierFrame ? nvr30::schedule(m_sliceMode,m_nierFrame) : 15;
    for (unsigned k=0;k<4;k++) {
      p->current[43+16*k]=1;
      p->current[31+16*k]=float(m_nierFrame%8)/1024;
    }
    expected=p->current;
    if (a.active!=15) {
      a.staged=new ShadowCache::Slot;
      a.staged->data=new DxvkBuffer;
      for (unsigned k=0;k<4;k++)
        if (!(a.active&(1u<<k))) expected[31+16*k]=a.paired[31+16*k];
    }
    Rc<DxvkBuffer> original=new DxvkBuffer;
    original->bytes=p->current;
    m_uniformBuffers[10]={original};
    auto before=m_state.dyn.depthStencilState;
    auto sc=m_state.vp.scissorRects[0];
    ds->info().stencil=0;
    atlasConsumer(p,{4,1,0,0},10);
    assert(m_uniformBuffers[10].buffer==original && original->bytes==p->current);
    assert(a.paired==expected && a.frame==m_nierFrame && a.initialized && !a.staged && !a.plan);
    assert(a.epoch==a.view->info().epoch && a.expected==a.epoch && a.active==15);
    assert(binds==2*m_nierFrame && tracks==m_nierFrame && a.patches==tracks);
    assert(m_state.dyn.depthStencilState==before && m_state.dyn.stencilReference==1);
    assert(!std::memcmp(&sc,&m_state.vp.scissorRects[0],sizeof(sc)));
    auto& rt=m_state.om.renderTargets;
    assert(rt.color[0].view==src && rt.depth.view==ds && m_nierBlank==ds);
    for (unsigned i=1;i<8;i++) assert(!rt.color[i].view);
    assert(m_stencilOne==ds && m_stencilStart==m_nierFrame && !ds->info().stencil);
    finishStencil();
    assert(!m_stencilOne && ds->info().stencil==1 && ds->info().depth==0xabcdef);
    assert(ds->info().layout==VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    auto& f=m_filter[3];
    assert(f.pending && f.direct && f.inVersion==src->info().epoch && f.outVersion==dst->info().epoch);
    assert(resolveNierFilter(dst->im,src->im,{}) && !f.pending);
    if (on) {
      assert(src->info().epoch==1 && src->info().layout==VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
      assert(dst->info().layout==VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    }
    endFrame();
    unsigned repairs=on ? 0 : m_nierFrame;
    assert(!fallback && r10==m_nierFrame && m_nierShadowDirect==r10 && m_lightSaved==r10);
    assert(r11==16*repairs && x1==repairs && sync==repairs && spills==r10+repairs);
    assert(m_flags.dirty==17*repairs && m_shadowSeamlessHits==(on?r10:0));
  }
};

bool Context::opt4() const { return optIn; }

int main() {
  for (auto value:{"","0","01","1"}) {
    env::option=value;
    bool on=env::option!="0";
    Logger::lines.clear();
    {
      Context c;
      for (unsigned i=0;i<601;i++) {
        c.frame(on);
        assert(Logger::lines.size()==unsigned(on && i>=599));
      }
      if (on) assert(Logger::lines[0]=="NVR shadowSeamlessHits=600 shadowDirect=600 frame=600");
      printf("PASS option=%s R10=%u R11=%u X1=%u sync=%u b10=%u stencil=%llu\n",
        *value?value:"unset",c.r10,c.r11,c.x1,c.sync,c.tracks,(unsigned long long)c.m_stencilApply);
    }
    assert(Logger::lines.size()==(on?2u:0u));
    if (on) assert(Logger::lines.back()=="NVR shadowSeamlessHits=601 shadowDirect=601 frame=601");
    for (unsigned fault=0;fault<10;fault++) {
      Context c;
      VkDrawIndirectCommand d={4,1,0,0};
      switch (fault) {
        case 0: break; // unverified strip
        case 1: c.m_state.vp.viewports[0].width=1920; break;
        case 2: c.m_state.vp.scissorRects[0].extent.height=1439; break;
        case 3: c.src->info().sampleCount=4; break;
        case 4: c.m_nierBlank=nullptr; break;
        case 5: c.m_state.dyn.stencilReference=2; break;
        case 6: c.fs.name="unknown"; break;
        case 7: c.m_filter[3].outVersion++; break;
        case 8: c.m_filter[3]={}; break;
        case 9: d.firstVertex=1; break;
      }
      c.draw(1,&d,fault!=0);
      assert(c.fallback==1 && !c.r10 && !c.r11 && !c.x1 && !c.sync && !c.spills);
      assert(!c.m_shadowSeamlessHits && !c.m_stencilOne && !c.m_nierShadowDirect);
    }
  }
  for (auto samples:{4u,8u}) for (bool opt:{false,true}) for (unsigned mask:{15u,255u,14u,127u,~0u}) {
    Context c;
    c.optIn=opt;
    c.src->info().sampleCount=c.ds->info().sampleCount=samples;
    c.m_state.gp.state.ms.mask=mask;
    if (samples==4 ? opt && (mask&15)==15 : (mask&255)==255) {
      for (int i=0; i<10; ++i) c.frame(true);
    } else {
      VkDrawIndirectCommand d={4,1,0,0};
      c.draw(1,&d,true);
      assert(c.fallback==1 && !c.m_nierShadowDirect && !c.m_stencilOne);
    }
  }
  for (bool swap : {false,true}) {
    Context c;
    c.optIn=true;
    (swap ? c.ds : c.src)->info().sampleCount=4;
    VkDrawIndirectCommand d={4,1,0,0};
    c.draw(1,&d,true);
    assert(c.fallback==1 && !c.m_nierShadowDirect && !c.m_stencilOne);
  }
  puts("PASS shadow 20 count/opt/mask combinations and both mixed-count rejections");
  puts("PASS 40 fallbacks, slice 2, join 2, seed/wind 1, deferred stencil and telemetry");
}
