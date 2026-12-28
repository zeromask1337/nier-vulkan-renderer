// CPU replay of the actual DXVK camera preflight and resolve branch.
#include "nier_graph.h"
#include "../d3d11/nier_retire.h"
#include "../util/rc/util_rc.h"
#include "../util/rc/util_rc_ptr.h"
#include <cassert>
#include <cstdio>
#include <vector>
#include <array>
#include <functional>
#include <map>
#include <string>
#include <utility>
using dxvk::Rc;
using dxvk::RcObject;
namespace nier_msaa=dxvk::nier_msaa;
struct DxvkError {};
struct DxvkImageCreateInfo {
  VkSampleCountFlagBits sampleCount=VK_SAMPLE_COUNT_4_BIT;
  VkExtent3D extent={2560,1440,1};
  VkImageType type=VK_IMAGE_TYPE_2D;
  VkFormat format=VK_FORMAT_R32_SFLOAT;
  VkImageTiling tiling=VK_IMAGE_TILING_OPTIMAL;
  unsigned usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,flags=0,mipLevels=1,numLayers=1;
  bool shared=false,transient=false;
};
struct DxvkImage : RcObject,DxvkImageCreateInfo {
  unsigned epoch=0;
  VkImage id=reinterpret_cast<VkImage>(this);
  auto handle(){return id;}
  auto nierVersion(){return epoch;}
  void nierInvalidate(){++epoch;}
  const auto& info(){return *this;}
};
struct View : RcObject {
  Rc<DxvkImage> im;
  VkFormat format;
  explicit View(const Rc<DxvkImage>& i):im(i),format(i->format){}
  auto& info(){return *this;}
  auto image(){return im;}
  auto GetImageViewPtr(){return this;}
  Rc<View> GetImageView(){return this;}
  auto handle(){return im->handle();}
};
static unsigned fault;
struct DxvkMetaCopyViews {
  Rc<View> srcImageView,srcStencilView,dstImageView;
  DxvkMetaCopyViews(Rc<DxvkImage> dst,VkImageSubresourceLayers color,VkFormat df,
                    Rc<DxvkImage> depth,VkImageSubresourceLayers z,VkFormat sf){
    assert(df==VK_FORMAT_R32_SFLOAT && sf==VK_FORMAT_D24_UNORM_S8_UINT);
    assert(color.aspectMask==1 && z.aspectMask==6 && color.layerCount==1 && z.layerCount==1);
    if(fault==1)throw DxvkError();
    if(fault==2)throw std::bad_alloc();
    if(fault!=3)srcImageView=new View(depth);
    if(fault!=4)srcStencilView=new View(depth);
    if(fault!=5)dstImageView=new View(dst);
  }
};
enum class DxvkContextFlag {GpDirtyRenderTargets};
struct DxvkContext {
  inline static std::atomic_bool nierTrackQueue{true};
  static constexpr unsigned MaxNumRenderTargets=8;
  unsigned m_drFast=0,m_nierFrame=1,m_nierAttempts=0,spills=0,normal=0,encodes=0;
  bool opt=true;
  bool opt4()const{return opt;}
  DxvkImage* bound=nullptr;
  bool nvrBound(DxvkImage* i){return i==bound;}
  struct {
    bool dirty=false;
    void set(DxvkContextFlag){dirty=true;}
  } m_flags;
  struct {
    struct {struct {struct {Rc<View> view;} color[8],depth;} renderTargets;} om;
    struct {struct {struct {bool feedback=false;bool feedbackLoop(){return feedback;}} om;} state;} gp;
    struct {unsigned viewportCount=1;VkViewport viewports[1]={{0,1440,2560,-1440,0,1}};} vp;
  } m_state;
  struct Clear {Rc<View> imageView;unsigned clearAspects=1,discardAspects=0;VkClearValue clearValue;};
  std::vector<Clear> m_deferredClears;
  struct Cache {Rc<DxvkImage> src,dst;unsigned sv,dv;VkFormat fmt;};
  std::vector<Cache> m_nierResolved;
  DxvkContext* m_common=this;
  auto& metaResolve(){return *this;}
  struct Pipe {bool layout,pipeline;};
  Pipe getPipeline(VkFormat f,VkSampleCountFlagBits n,VkResolveModeFlagBits op,VkResolveModeFlagBits encoder){
    assert(f==VK_FORMAT_R32_SFLOAT && n==4 && op==2 && unsigned(encoder)==(2u<<m_drFast));
    if(fault==6)throw DxvkError();
    return {fault!=7,fault!=8};
  }
#include "footprint.inc"
#include "camera_state.inc"
#include "camera_plan.inc"
#include "camera_begin.inc"
  void spillRenderPass(bool all){assert(all);++spills;}
  void resolveImageFb(const Rc<DxvkImage>& dstImage,const Rc<DxvkImage>& srcImage,
      const VkImageResolve& region,VkFormat format,VkResolveModeFlagBits depthMode,VkResolveModeFlagBits stencilMode){
    auto dstFormat=dstImage->format,srcFormat=srcImage->format;
#include "camera_encoder.inc"
    assert(distance && depthMode==2 && !stencilMode && region.srcSubresource.aspectMask==6);
    assert(srcImage==m_distance.depth && dstImage==m_plan4.dst);
    ++encodes;
    dstImage->nierInvalidate();
  }
  void resolve(const Rc<DxvkImage>& dstImage,const Rc<DxvkImage>& srcImage,VkImageResolve region,
      VkFormat format=VK_FORMAT_R32_SFLOAT,VkResolveModeFlagBits mode=VK_RESOLVE_MODE_AVERAGE_BIT,
      VkResolveModeFlagBits stencilMode=VK_RESOLVE_MODE_NONE){
#include "camera_resolve.inc"
    assert(!m_distance.color);
    ++normal;
    dstImage->nierInvalidate();
    if(camera4)learnDistance4();
  }
};
struct Fixture : DxvkContext {
  Rc<DxvkImage> src=new DxvkImage,z=new DxvkImage,dst=new DxvkImage;
  VkImageSubresourceLayers sub={1,0,0,1};
  VkImageResolve whole={sub,{},sub,{},{2560,1440,1}};
  Fixture(){
    dst->sampleCount=VK_SAMPLE_COUNT_1_BIT;
    z->format=VK_FORMAT_D24_UNORM_S8_UINT;
    z->usage=VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
    fault=0;
  }
  void setup(){
    m_flags={};m_distance={};
    m_state.om.renderTargets.color[0].view=new View(src);
    m_state.om.renderTargets.depth.view=new View(z);
    m_distanceClear=src;
    m_distanceDepth=z;
    src->nierInvalidate();z->nierInvalidate();
    m_clear4=src->nierVersion();
    m_depth4=z->nierVersion();
    m_deferredClears={{m_state.om.renderTargets.color[0].view}};
    m_deferredClears[0].clearValue.color.float32[0]=1;
    planDistance4(src,z,dst);
  }
  void warm(){
    setup();
    beginDistance();
    assert(!m_distance.color && !m_flags.dirty && m_deferredClears.size()==1);
    resolve(dst,src,whole);
    assert(normal==1 && m_learned4.observed && !m_plan4.dst && !encodes);
    ++m_nierFrame;
    setup();
  }
  void retained(){
    assert(!m_flags.dirty && !m_distance.color && m_state.om.renderTargets.color[0].view);
    assert(!spills && !encodes);
  }
};
namespace nier=dxvk::nier;
namespace env {
  static std::map<std::string,std::string> opts;
  static auto getEnvVar(const char* key){return opts[key];}
  static auto getExeName(){return opts["exe"];}
}
namespace nier_compat { static bool supported(bool ok){return ok;} }
namespace nvr_fsr {
  static bool menu=false;
  struct Screen {
    unsigned width=2560,height=1440,choice=0;
    bool matches(unsigned x,unsigned y){return width==x && height==y;}
  };
  static Screen screen;
  static Screen* shared(){return &screen;}
  static auto outputSize(Screen* s){return *s;}
}
struct Device {
  bool ok=true;
  bool properties()const{return ok;}
#include "msaa_device.inc"
};
#include "../util/util_bit.h"
namespace bit=dxvk::bit;
#include "camera_mask.inc"
enum D3D11ShaderType : uint32_t { eCompute=5 };
struct Immediate {
  struct Srvs {uint32_t maxCount=0;std::array<Rc<View>,128> views;};
  std::array<D3D11BindingMask,6> sent{};
  void BindShaderResource(D3D11ShaderType stage,uint32_t slot,View* view) {
    assert(!pending && !view && slot < m_state.srv[stage].maxCount);
    sent[stage].setSrv(slot);
  }
#include "camera_dirty.inc"
  enum {D3D11_BIND_RENDER_TARGET=32,D3D11_BIND_SHADER_RESOURCE=8,D3D11_USAGE_DEFAULT=0};
  Device device;
  Device* m_device=&device;
  struct {bool queries=false;} m_depth;
  struct {
    struct {std::array<Rc<View>,8> rtvs;Rc<View> dsv;} om;
    struct {bool predicateObject=false;} pr;
    std::array<Srvs,6> srv;
    struct {std::array<D3D11BindingMask,6> bindingsDirty;} lazy;
  } m_state;
  std::function<void(DxvkContext*)> pending;
  template<class F> void EmitCs(F f){pending=f;}
  bool nierBound(bool bound){return bound;}
#include "camera_ticket.inc"
#include "camera_record.inc"
  struct Desc {
    struct {unsigned Count=4;} SampleDesc;
    unsigned Width=2560,Height=1440,ArraySize=1,MipLevels=1,Usage=0,CPUAccessFlags=0,MiscFlags=0,BindFlags=32;
  } srcDesc,dstDesc;
  struct Texture {Rc<DxvkImage> im;auto GetImage(){return im;}} src,dst;
  void publish(unsigned k){
    auto srcTextureInfo=&src,dstTextureInfo=&dst;
    VkFormat format=VK_FORMAT_R32_SFLOAT;
    struct {VkFormat Format=VK_FORMAT_R32_SFLOAT;} srcFormatInfo,dstFormatInfo;
    unsigned DstSubresource=k==3,SrcSubresource=k==4;
    bool pDstResource=k==5;
    if(k==6)srcFormatInfo.Format=VK_FORMAT_R32_UINT;
    if(k==7)dstFormatInfo.Format=VK_FORMAT_R32_UINT;
    if(k==8)format=VK_FORMAT_UNDEFINED;
#include "camera_publish.inc"
  }
};
static void immediate(){
  Device device;
  env::opts={{"NIER_MSAA","4"},{"exe","NieRAutomata.exe"},{"SteamAppId","524220"},
    {"NIER_SCENE","1"},{"NIER_FILTERS","2"},{"NIER_RESOLVE","queue"},{"NIER_HDR","full"},{"NIER_FSR","off"}};
  assert(device.nierMsaa4());
  nvr_fsr::menu=true;
  for(unsigned choice=0;choice<7;choice++){
    nvr_fsr::screen.choice=choice;
    assert(device.nierMsaa4()==!choice);
  }
  nvr_fsr::screen={1920,1080,0};
  assert(!device.nierMsaa4());
  nvr_fsr::screen={};
  for(unsigned k=0;k<23;k++){
    Immediate d;
    Fixture f;
    d.src.im=f.src;d.dst.im=f.dst;
    d.dstDesc.SampleDesc.Count=1;
    d.m_white4=f.src;
    d.m_state.om.rtvs[0]=new View(f.src);
    d.m_state.om.dsv=new View(f.z);
    if(k==18)f.z->usage=0;
    if(k==19)d.m_state.om.rtvs[2]=new View(f.dst);
    if(k==20)f.z->sampleCount=VK_SAMPLE_COUNT_8_BIT;
    if(k==21)d.device.ok=false;
    DxvkContext::nierTrackQueue=k!=22;
    // Pending nulls in both words, a clean null, a dirty live view
    // and a slot past maxCount. Only the two pending nulls can be flushed.
    for(unsigned stage=0;stage<6;stage++){
      auto& mask=d.m_state.lazy.bindingsDirty[stage];
      auto& srv=d.m_state.srv[stage];
      srv.maxCount=127;
      srv.views[2]=new View(f.dst);
      for(unsigned slot:{2u,63u,64u,127u})mask.setSrv(slot);
      mask.setCbv(1);
    }
    d.recordDistance4();
    for(unsigned stage=0;stage<6;stage++){
      const auto& mask=d.m_state.lazy.bindingsDirty[stage];
      const auto& sent=d.sent[stage];
      if(k>=18)assert(sent.empty());
      else {
        assert(sent.srvMask[0]==(1ull<<63) && sent.srvMask[1]==1);
        assert(mask.srvMask[0]==4 && mask.srvMask[1]==(1ull<<63));
      }
      assert(mask.cbvMask==2 && d.m_state.srv[stage].views[2]);
    }
    if(k>=18){assert(!d.pending && !d.m_r07);continue;}
    assert(d.pending && d.m_r07);
    if(k==1)d.cancelDistance4();
    if(k==2)d.pending(&f); // bounded timeout before the app publishes
    if(k==9)d.dstDesc.SampleDesc.Count=4;
    if(k==10)d.srcDesc.Width--;
    if(k==11)d.dstDesc.MipLevels=2;
    if(k==12)d.srcDesc.BindFlags|=128;
    if(k==13)d.src.im=f.dst;
    if(k==14)d.m_depth.queries=true;
    if(k==15)d.m_state.pr.predicateObject=true;
    if(k==16){d.m_state.om.dsv=nullptr;d.recordDistance4();}
    if(k==17)nvr_fsr::screen.choice=1;
    if(d.m_r07)d.publish(k);
    d.pending(&f);
    assert(!d.m_r07 && bool(f.m_plan4.dst)==!k);
    if(!k)assert(f.m_plan4.dst==f.dst && f.m_plan4.color==f.src && f.m_plan4.depth==f.z);
    nvr_fsr::screen.choice=0;
  }
  puts("PASS 23 immediate ticket/resolve cases, opt-in and live FSR menu transitions");
}
int main(){
  immediate();
  using Ticket=dxvk::nier::DepthTicket;
  Ticket canceled,timeout,full;
  canceled.finish(false);timeout.take(0);timeout.finish(true);full.finish(true);
  assert(canceled.take(0)==Ticket::Action::Copy && timeout.take(0)==Ticket::Action::Copy &&
         full.take(0)==Ticket::Action::Skip);
  for(unsigned fast:{0u,1u,2u}){
    Fixture f;f.m_drFast=fast;f.warm();
    f.beginDistance();
    assert(f.m_flags.dirty && f.m_deferredClears.empty() && f.m_distance.color==f.src);
    assert(f.m_distance.depth==f.z && !f.m_state.om.renderTargets.color[0].view);
    f.opt=false; // A menu change cannot resurrect discarded R32.
    f.resolve(f.dst,f.src,f.whole);
    assert(f.m_distance.read && f.spills==1 && f.encodes==1 && f.m_reconstructions==1);
    assert(f.m_nierResolved.size()==1 && f.m_nierResolved[0].sv==f.src->epoch &&
           f.m_nierResolved[0].dv==f.dst->epoch && f.m_nierAttempts==1);
  }
  for(unsigned k=1;k<=34;k++){
    Fixture f;f.warm();fault=k;
    switch(k){
      case 9:f.opt=false;break;
      case 10:f.z->sampleCount=VK_SAMPLE_COUNT_8_BIT;break;
      case 11:f.src->sampleCount=VK_SAMPLE_COUNT_8_BIT;break;
      case 12:f.z->usage&=~VK_IMAGE_USAGE_SAMPLED_BIT;break;
      case 13:f.dst->usage=VK_IMAGE_USAGE_SAMPLED_BIT;break;
      case 14:f.m_state.gp.state.om.feedback=true;break;
      case 15:f.m_state.om.renderTargets.color[1].view=new View(f.dst);break;
      case 16:f.m_state.vp.viewports[0].x=1;break;
      case 17:f.m_plan4={};break;
      case 18:f.dst->nierInvalidate();break;
      case 19:f.z->nierInvalidate();break;
      case 20:f.src->nierInvalidate();break;
      case 21:f.dst->id=nullptr;break;
      case 22:f.z->id=nullptr;break;
      case 23:f.src->id=nullptr;break;
      case 24:++f.m_nierFrame;break;
      case 25:f.m_plan4.dst=new DxvkImage;break;
      case 26:f.bound=f.src.ptr();break;
      case 27:f.bound=f.z.ptr();break;
      case 28:f.bound=f.dst.ptr();break;
      case 29:f.dst->extent.width=1920;break;
      case 30:f.dst->shared=true;break;
      case 31:f.dst->sampleCount=VK_SAMPLE_COUNT_4_BIT;break;
      case 32:f.m_deferredClears[0].clearValue.color.float32[0]=0;break;
      case 33:f.m_deferredClears[0].discardAspects=1;break;
      case 34:f.m_deferredClears.clear();break;
    }
    const auto count=f.m_deferredClears.size();
    f.beginDistance();
    f.retained();
    assert(f.m_deferredClears.size()==count);
  }
  for(unsigned k=0;k<8;k++){
    Fixture f;f.setup();
    if(k==0)f.m_state.vp.viewportCount=2;
    f.beginDistance();f.retained();
    if(k==1)f.whole.srcOffset.x=1;
    if(k==2)f.whole.dstSubresource.layerCount=2;
    if(k==3)f.whole.extent.width--;
    if(k==4)f.whole.srcSubresource.mipLevel++;
    if(k==5)f.dst=new DxvkImage;
    if(k==6)f.dst->format=VK_FORMAT_R32_UINT;
    f.resolve(f.dst,f.src,f.whole,VK_FORMAT_R32_SFLOAT,k==7?VK_RESOLVE_MODE_MIN_BIT:VK_RESOLVE_MODE_AVERAGE_BIT);
    assert(f.normal==1 && !f.m_learned4.observed);
  }
  for(bool opt:{false,true}){
    Fixture f;f.opt=opt;
    f.src->sampleCount=f.z->sampleCount=VK_SAMPLE_COUNT_8_BIT;
    f.setup();f.m_plan4={};
    f.beginDistance();
    assert(f.m_flags.dirty && f.m_distance.color==f.src && f.m_deferredClears.empty());
    for(auto count:{VK_SAMPLE_COUNT_1_BIT,VK_SAMPLE_COUNT_2_BIT,VK_SAMPLE_COUNT_4_BIT,VK_SAMPLE_COUNT_8_BIT}){
      DxvkImageCreateInfo i;
      i.format=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
      i.sampleCount=count;
      using Area=DxvkContext::NierFootprint;
      assert(Area::eligibleMs(i,opt)==(count==8 || (opt && count==4)));
      assert(Area::eligible(i,VK_SAMPLE_COUNT_1_BIT)==(count==1));
      i.usage|=VK_IMAGE_USAGE_STORAGE_BIT;
      assert(!Area::eligibleMs(i,opt));
    }
  }
  puts("PASS DR cold and warm 4x modes 0/1/2, 34 preflight failures, 8 learning rejections, 8x control, area and ticket guards");
}
