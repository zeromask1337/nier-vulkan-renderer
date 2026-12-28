#include "nvr30.h"
#include "nier_effects.h"
#include <cassert>
#include <memory>
#include <stdexcept>
#include <cstdio>
namespace nvr30=dxvk::nvr30;
#include "../util/rc/util_rc.h"
#include "../util/rc/util_rc_ptr.h"
using dxvk::Rc;
using dxvk::RcObject;
enum class DxvkCmdBuffer {ExecBuffer};
struct Logger { static void info(int){} };
namespace str { template<class... T> int format(T...){return 0;} }
namespace vk { unsigned getWritableAspectsForLayout(VkImageLayout){return VK_IMAGE_ASPECT_DEPTH_BIT;} }
struct DxvkError {};
struct DxvkBufferCreateInfo {
  unsigned size,usage,stages,access;
  const char* debugName;
};
struct DxvkBuffer : RcObject {
  nvr30::Planes bytes{};
  void* mapPtr(int){return bytes.data();}
};
struct DxvkBufferSlice {
  Rc<DxvkBuffer> buffer;
  explicit DxvkBufferSlice(Rc<DxvkBuffer> b={}):buffer(b){}
};
struct Image {
  VkImage id=reinterpret_cast<VkImage>(1);
  VkFormat format=VK_FORMAT_D32_SFLOAT;
  VkExtent3D extent={2048,2048,1};
  unsigned sampleCount=1,epoch=0;
  VkImageLayout layout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
  auto handle(){return id;}
  void nierInvalidate(){++epoch;}
  unsigned nierVersion(){return epoch;}
  auto queryLayout(VkImageSubresource){return layout;}
  Image& info(){return *this;}
};
struct DxvkImageView : RcObject {
  Image value;
  Image* image(){return &value;}
  Image& info(){return value;}
  VkImageSubresource imageSubresources(){return {VK_IMAGE_ASPECT_DEPTH_BIT,0,0};}
};
struct FB {
  Rc<DxvkImageView> view;
  FB& getDepthTarget(){return *this;}
  Rc<DxvkImageView> color;
  FB getColorTarget(int){return {color};}
  bool isFullSize(const Rc<DxvkImageView>&){return true;}
};
struct Ops {
  struct {VkAttachmentLoadOp loadOpD; VkClearDepthStencilValue clearValue;} depthOps;
  struct {VkAttachmentLoadOp loadOp; VkClearColorValue clearValue;} colorOps[1];
};
struct Device {
  unsigned creates=0;
  bool preferRenderPassOps=false,fail=false;
  Device& perfHints(){return *this;}
  Rc<DxvkBuffer> createBuffer(const DxvkBufferCreateInfo& b,unsigned){
    assert(b.size==368);
    if(fail)throw DxvkError();
    ++creates;return new DxvkBuffer;
  }
};
struct Context {
#include "shadow.inc"
  static constexpr unsigned MaxNumRenderTargets=8;
  Device device;
  Device* m_device=&device;
  unsigned m_nierFrame=1,m_foldClears=2,m_nvrLayout=63;
  float m_sliceLimit=32;
  bool nvrTarget(const Image&){return true;}
  DxvkBufferSlice m_uniformBuffers[11];
  nvr30::Planes expected{};
  unsigned observed=0;
  void bindUniformBuffer(VkShaderStageFlags stage,unsigned slot,DxvkBufferSlice slice){
    assert(stage==VK_SHADER_STAGE_FRAGMENT_BIT && slot==10);
    m_uniformBuffers[slot]=std::move(slice);
  }
  void draw(int,const VkDrawIndirectCommand*,bool){
    for(int i=0;i<17;i++){
      assert(m_uniformBuffers[10].buffer->bytes==expected);
      observed++;
    }
  }
  Context* m_cmd=this;
  struct {
    struct {struct {FB depth,color[8];} renderTargets;} om;
    struct {unsigned viewportCount=1; VkViewport viewports[1]; VkRect2D scissorRects[1];} vp;
  } m_state;
  Rc<ShadowCache::Slot> held[6];
  unsigned writes=0,clears=0,draws=0;
  void track(Rc<ShadowCache::Slot> s){held[writes++%6]=s;}
  void cmdClearAttachments(DxvkCmdBuffer,int count,const VkClearAttachment* a,unsigned n,VkClearRect* r){
    assert(a->aspectMask==VK_IMAGE_ASPECT_DEPTH_BIT && a->clearValue.depthStencil.depth==1);
    assert(count==(m_slice.color?2:1));
    if(count==2) {
      assert(a[1].aspectMask==VK_IMAGE_ASPECT_COLOR_BIT && a[1].colorAttachment==0);
      assert(a[1].clearValue.color.float32[0]==0.875f);
    }
    unsigned mask=0;
    for(unsigned j=0;j<n;j++) {
      auto& p=r[j].rect;
      assert(p.extent.width==1024 && p.extent.height==1024 && r[j].layerCount==1);
      mask|=1u<<((p.offset.x/1024)+2*(p.offset.y/1024));
    }
    assert(mask==m_slice.active);++clears;
  }
  void deferClear(Rc<DxvkImageView> imageView) {
    VkClearValue clearValue={};clearValue.depthStencil.depth=1;
    unsigned clearAspects=imageView->info().format==VK_FORMAT_R32_SFLOAT?
      VK_IMAGE_ASPECT_COLOR_BIT:VK_IMAGE_ASPECT_DEPTH_BIT;
#include "witness.inc"
  }
  bool missingClear=false;
  void pass(FB framebufferInfo,bool split,unsigned mask) {
    Ops ops={{split?VK_ATTACHMENT_LOAD_OP_LOAD:VK_ATTACHMENT_LOAD_OP_CLEAR,{1,0}}};
    ops.colorOps[0].loadOp=split || missingClear?VK_ATTACHMENT_LOAD_OP_LOAD:VK_ATTACHMENT_LOAD_OP_CLEAR;
    ops.colorOps[0].clearValue.float32[0]=0.875f;
#include "fold.inc"
    if(framebufferInfo.color) {
      assert(ops.colorOps[0].loadOp==((split || partial || missingClear)?VK_ATTACHMENT_LOAD_OP_LOAD:VK_ATTACHMENT_LOAD_OP_CLEAR));
      framebufferInfo.color->image()->nierInvalidate();
    }
    assert(partial==(mask!=15));
    assert(ops.depthOps.loadOpD==((split || partial)?VK_ATTACHMENT_LOAD_OP_LOAD:VK_ATTACHMENT_LOAD_OP_CLEAR));
    if(ops.depthOps.loadOpD==VK_ATTACHMENT_LOAD_OP_CLEAR)framebufferInfo.view->image()->nierInvalidate();
    framebufferInfo.view->image()->nierInvalidate();
    m_state.om.renderTargets.depth=framebufferInfo;
#include "clear.inc"
  }
  void indexed(unsigned k,unsigned count) {
    m_state.vp.viewports[0]={float((k%2)*1024),float((1+k/2)*1024),1024,-1024,0,1};
    m_state.vp.scissorRects[0]={{0,0},{32767,32767}};
#include "omit.inc"
    draws+=count;
  }
#include "begin.inc"
#include "consumer.inc"
};
struct DxvkCommandList {
  int n=0;
  void cmdCopyQueryPoolResults(DxvkCmdBuffer,VkQueryPool,int,int count,VkBuffer,unsigned off,unsigned stride,unsigned flags){
    assert(n++==0 && count==1 && off==256 && stride==8 && flags==(VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT));
  }
  void cmdPipelineBarrier(DxvkCmdBuffer,const VkDependencyInfo* d){
    auto b=*d->pBufferMemoryBarriers;
    assert(d->bufferMemoryBarrierCount==1 && b.offset==256 && b.size==32);
    if(n==1)assert(b.srcAccessMask==VK_ACCESS_2_TRANSFER_WRITE_BIT && b.dstAccessMask&VK_ACCESS_2_SHADER_READ_BIT);
    else assert(n==6 && b.srcAccessMask==VK_ACCESS_2_SHADER_WRITE_BIT && b.dstAccessMask==VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT);
    ++n;
  }
  void cmdBindPipeline(DxvkCmdBuffer,VkPipelineBindPoint,VkPipeline){assert(n++==2);}
  void cmdBindDescriptorSets(DxvkCmdBuffer,VkPipelineBindPoint,VkPipelineLayout,int,int,VkDescriptorSet*){assert(n++==3);}
  void cmdPushConstants(DxvkCmdBuffer,VkPipelineLayout,VkShaderStageFlags,int,int size,const void*){assert(n++==4 && size==20);}
  void cmdDispatch(DxvkCmdBuffer,int x,int y,int z){assert(n++==5 && x==1 && y==1 && z==1);}
};
struct WindSlot {
  VkBuffer buffer={};unsigned offset=256;
  WindSlot* data=this;
  WindSlot getSliceInfo(){return *this;}
  VkQueryPool query={};VkPipeline pipeline={};VkPipelineLayout layout={};VkDescriptorSet set={};
#include "convert.inc"
};
#include "nvr_join.h"
#include <string>
namespace nier {
#include "shapes.inc"
}
using DxvkContext=Context;
struct D3D11ShaderType {enum {eVertex,ePixel};};
struct D3D11ShaderResourceMapping {static unsigned computeCbvBinding(int,unsigned slot){return slot;}};
constexpr int D3D11_COMPARISON_LESS_EQUAL=4;
struct Immediate {
  struct State {
    bool ScissorEnable=false,DepthEnable=true,StencilEnable=false;
    int DepthFunc=D3D11_COMPARISON_LESS_EQUAL;
    State& Desc(){return *this;}
  } state;
  struct Raster {
    State* state;
    unsigned numViewports=1,numScissors=0;
    struct {float TopLeftX,TopLeftY,Width,Height,MinDepth,MaxDepth;} viewports[1]{};
    struct {int left,top,right,bottom;} scissors[1]={{0,0,2560,1440}};
  };
  struct View {
    DxvkImageView* v;
    auto GetImageViewPtr(){return v;}
  } depth;
  struct Shader {
    std::string name;
    nier::Shape shape=nier::Shape::Unknown;
    bool depthOnly=false,uavMask=false;
    auto GetCommonShader(){return this;}
    auto& GetBindingMask(){return *this;}
    auto& GetName(){return name;}
  } vs,ps;
  struct Buffer {
    unsigned ByteWidth;
    const void* ptr;
    auto Desc(){return this;}
    auto readScene(unsigned,unsigned size){
      assert(size==ByteWidth);
      return static_cast<const uint8_t*>(ptr);
    }
  } light,planes;
  static constexpr bool IsDeferred=false;
  static constexpr int D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP=5;
  struct Layout {
    unsigned GetAttributeCount()const{return 2;}
    unsigned GetBindingCount()const{return 2;}
    struct Input {
      unsigned binding,location,offset=0;
      VkFormat format;
      VkVertexInputRate inputRate=VK_VERTEX_INPUT_RATE_VERTEX;
    };
    struct Item {
      Input i;
      Input attribute()const{return i;}
      Input binding()const{return i;}
    };
    Item GetInput(unsigned i)const{
      return {{i%2,i%2,0,i%2?VK_FORMAT_R32G32_SFLOAT:VK_FORMAT_R32G32B32_SFLOAT}};
    }
  } layout;
  struct Quad {unsigned presentQuad;} quad[2]={{1},{2}};
  struct {
    struct {
      int primitiveTopology=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
      Layout* inputLayout;
      struct {Quad* buffer;unsigned offset,stride;} vertexBuffers[2];
    } ia;
    Raster rs;
    struct {View* dsv;State* dsState;} om;
    Shader *vs,*ps,*gs,*ds,*hs;
    struct {bool predicateObject;} pr;
    struct {struct {bool buffer;} targets[1];} so;
    struct {struct {Buffer* buffer;unsigned constantOffset,constantBound;} buffers[11];} cbv[2];
    struct {View* views[12];} srv[2];
  } m_state{};
  struct {unsigned frame=0,queries=0,geometry=2;} m_depth;
  struct Atlas {bool drop=true;} ticket;
  Atlas* m_atlas=nullptr;
  std::shared_ptr<nvr30::Packet> m_plan;
  Rc<DxvkImageView> m_planDepth=new DxvkImageView;
  unsigned m_sliceMode=0;
  bool m_atlasPair=false,m_haveR10=false;
  nvr30::Planes m_r10={};
  Context c;
  void clear(float Depth){
    auto dsv=&depth;
    unsigned aspectMask=VK_IMAGE_ASPECT_DEPTH_BIT;
#include "depth_clear.inc"
    c.deferClear(m_planDepth);
  }
  template<class F> void EmitCs(F f){f(&c);}
  void indexed(){
#include "immediate.inc"
  }
  void screen(){
    VkDrawIndirectCommand draw={4,1,0,0};
#include "volume.inc"
#include "screen.inc"
  }
  void frame(unsigned frame,unsigned mode,bool after,const nvr30::Light& b5,const nvr30::Planes& b10){
    auto& s=m_state;
    m_sliceMode=mode;
    c.m_nierFrame=frame;
    depth.v=m_planDepth.ptr();
    if(!after)clear(1);
    m_plan=std::make_shared<nvr30::Packet>();
    m_atlas=&ticket;
    s.om={&depth,&state};
    s.rs.state=&state;
    if(after)clear(1);
    light={128,&b5};
    s.cbv[0].buffers[5]={&light,0,8};
    s.vs=&vs;s.ps=&ps;
    unsigned mask=frame==1?15:nvr30::schedule(mode,frame);
    unsigned before=c.draws,clears=c.clears;
    for(unsigned k=0;k<4;k++){
      s.rs.viewports[0]={float(k%2*1024),float(k/2*1024),1024,1024,0,1};
      vs.name="vs.a676491d1527e1c99dc67c59b9216d6a";
      vs.shape=nier::identify(vs.name);
      ps.depthOnly=true;
      indexed();
      assert(m_plan->valid && m_plan->tiles==((2u<<k)-1));
      if(k==0 || k>=2)c.pass({m_planDepth},k!=0,mask);
      for(auto name:{"vs.53994f65900e6c5f0eefbc786f2ea9c0","vs.9f7d0d38d406de91d769d9ac9583f271",
                     "vs.12d5ace21549ba48609bffc8545d79e6","vs.8c26095a62195f4bb18c705ab53a0198"}){
        vs.name=name;vs.shape=nier::identify(name);
        indexed();
        assert(m_plan->valid);
      }
      for(auto name:{"vs.9767136f374655273bf4920cbb0c6b22","vs.769d1b6ac7eedd271cc54fcc0890c428",
                     "vs.b033179526b6ea111a93a0a42539038a","vs.6310e41014230f8320d5db8509c55b7c",
                     "vs.829d67bbd3a5f1bd04e39449719499e4"}){
        vs.name=name;vs.shape=nier::identify(name);
        ps.depthOnly=false;ps.name="fs.0026b14b5dd54fa38fdeb9562a045062";
        indexed();
        assert(m_plan->valid);
      }
      c.indexed(k,1);
    }
    assert(c.draws-before==2+unsigned(bool(mask&4))+unsigned(bool(mask&8)));
    assert(c.clears-clears==unsigned(mask!=15));
    m_atlas=nullptr;
    vs.name="vs.05b2d0e65872353e9501b61d5c65c1fe";
    ps.name="fs.096e7389bcb3fd0ef4ef37da4cc1e426";
    s.ia.inputLayout=&layout;
    s.ia.vertexBuffers[0]={&quad[0],0,12};
    s.ia.vertexBuffers[1]={&quad[1],0,8};
    planes={368,&b10};
    s.cbv[1].buffers[10]={&planes,0,23};
    s.srv[1].views[11]=&depth;
    Rc<DxvkBuffer> original=new DxvkBuffer;
    original->bytes=b10;
    c.m_uniformBuffers[10]=DxvkBufferSlice(original);
    c.expected=b10;
    for(unsigned k=0;k<4;k++)if(!(mask&(1<<k)))nvr30::latch(c.expected,c.m_slice.paired,k);
    screen();
    assert(!m_plan && c.m_slice.initialized && !c.m_slice.imm);
    assert(c.m_slice.patches==frame-1 && c.observed==frame*17);
    assert(c.m_uniformBuffers[10].buffer==original);
  }
};
static void combined(const char* path){
  nvr30::Planes inputs[15]{};
  if(path){
    auto f=std::fopen(path,"rb");assert(f);
    assert(std::fread(inputs,sizeof(nvr30::Planes),15,f)==15);std::fclose(f);
  }else for(auto& p:inputs)for(unsigned j=43;j<92;j+=16)p[j]=1;
  for(unsigned mode:{1u,2u})for(bool after:{false,true}){
    Immediate d;
    for(unsigned i=1;i<=5;i++){
      nvr30::SeedBatch seeds{};
      VkDrawIndexedIndirectCommand original[25]{};
      for(auto& draw:original)seeds.add(&draw);
      assert(!seeds.filter(original,25,[](auto&,auto&){return true;}));
      nvr30::WindBook wind;
      wind.start(reinterpret_cast<VkImage>(1));wind.finish();
      assert(wind.pending);
      VkMemoryBarrier2 m={VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,nullptr,0x400,0x100,0x1cf8,0x19a0};
      VkImageMemoryBarrier2 b={VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,nullptr,0x1cf8,0x19a0,0x400,0x180,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        VK_QUEUE_FAMILY_IGNORED,VK_QUEUE_FAMILY_IGNORED,reinterpret_cast<VkImage>(2),{1,0,1,0,1}};
      assert(nvr30::Release{}.append(m,b));
      // Cross-capture replay. The first pair uses the two recorded gate C0
      // snapshots and complete b10 payloads, collected independently.
      auto& snapshot=inputs[i%2?9:10];
      nvr30::Light light{};
      std::copy_n(&snapshot[28],16,&light[0]);std::copy_n(&snapshot[12],16,&light[16]);
      d.frame(i,mode,after,light,inputs[i%2?0:5]);
    }
    assert(d.c.m_slice.c2 && d.c.m_slice.c3 && d.c.m_slice.reject==nvr30::Cold);
    d.m_plan=std::make_shared<nvr30::Packet>();
    d.m_state.ia.vertexBuffers[1].stride=16;
    d.m_state.cbv[1].buffers[10].constantOffset=1;
    d.m_state.srv[1].views[11]=nullptr;
    d.ps.name="invalid";
    d.screen();
    assert(d.m_plan->imm==(nvr30::Constants|nvr30::Source|nvr30::Strip|nvr30::Program));
    auto& rs=d.m_state.rs;
    d.state.ScissorEnable=true;
    assert(!nvr30::immediateTile(rs));
    rs.numScissors=1;
    assert(nvr30::immediateTile(rs)==8);
    rs.scissors[0]={0,0,512,512};
    assert(!nvr30::immediateTile(rs));
    rs.numViewports=2;
    assert(!nvr30::immediateTile(rs));
    nvr30::Packet p;
    p.depthClear(0);assert(!p.valid && (p.imm&nvr30::Clear));
    p={};p.tiles=1;p.depthClear(1);assert(!p.valid);
  }
  printf("PASS %s b5/b10, extracted immediate + CS modes 1/2, disabled stale and intersecting scissors, both clear orders, triple passes, combined seed/wind/join helpers\n",path?"recorded":"synthetic");
}

#ifndef TEST_PAIRED
#include "../d3d11/nier_surface.h"
#include <fstream>
namespace fog {
namespace nier=dxvk::nier;
namespace env { static std::string option; static auto getEnvVar(const char*){return option;} }
struct D3D11ShaderType {enum {ePixel};};
struct DxvkShader : RcObject {};
struct DxvkImageView : RcObject {
  unsigned sampleCount=1,layerCount=6,aspects=VK_IMAGE_ASPECT_COLOR_BIT,usage=VK_IMAGE_USAGE_SAMPLED_BIT;
  VkFormat format=VK_FORMAT_R16G16B16A16_SFLOAT;
  VkImageViewType viewType=VK_IMAGE_VIEW_TYPE_CUBE;
  Image backing;
  auto& info(){return *this;}
  Image* image(){return &backing;}
  Rc<DxvkImageView> GetImageView(){return this;}
};
struct DxvkSampler : RcObject {
  struct {struct {bool compareEnable=false;} p;} u;
  auto& key(){return *this;}
  Rc<DxvkSampler> GetDXVKSampler(){return this;}
};
struct DxvkContext {
  struct {struct {struct {Rc<DxvkShader> fs;} shaders;} gp;} m_state;
  struct {Rc<DxvkImageView> imageView;} m_resources[20];
  Rc<DxvkSampler> m_samplers[13];
  Rc<DxvkShader> expected;
  unsigned m_effectFogHits=0,m_effectFogMisses=0,binds=0,draws=0;
  unsigned m_fxMode=0;
  bool m_fxExpect=false;
  dxvk::nier_effects::Workload m_fxWork;
  template<VkShaderStageFlagBits stage> void bindShader(Rc<DxvkShader>&& shader){
    static_assert(stage==VK_SHADER_STAGE_FRAGMENT_BIT);
    m_state.gp.shaders.fs=std::move(shader);
    ++binds;
  }
  void draw(int n,const VkDrawIndirectCommand*){assert(n==1 && m_state.gp.shaders.fs==expected);++draws;}
  void drawIndexed(int n,const VkDrawIndexedIndirectCommand*){assert(n==1 && m_state.gp.shaders.fs==expected);++draws;}
#include "fog_draw.inc"
};
struct Immediate {
  DxvkContext cs;
  struct PS {
    bool effectFog=true;
    Rc<DxvkShader> original=new DxvkShader,fogAlias=new DxvkShader;
    auto GetShader()const{return original;}
    PS* GetCommonShader(){return this;}
  } ps;
  struct {
    PS* ps=nullptr;
    struct {Rc<DxvkImageView> views[20];} srv[1];
    struct {Rc<DxvkSampler> samplers[13];} samplers[1];
    struct {bool predicateObject=false;} pr;
  } m_state;
  struct {bool queries=false;} m_depth;
  std::function<void(DxvkContext*)> pending;
  template<class F> void EmitCs(F draw){pending=draw;}
  bool enabled(const char* value){
    env::option=value;
    bool m_effectFog=false;
#include "fog_enabled.inc"
    return m_effectFog;
  }
  template<class Cmd>
#include "fog_gate.inc"
};
static void run(){
  Immediate d;
  for(auto value:{"","1","2","01","true","1 "})assert(d.enabled(value));
  assert(!d.enabled("0"));
  auto& cs=d.cs;
  auto& s=d.m_state;
  auto& shader=cs.m_state.gp.shaders.fs;
  s.ps=&d.ps;
  auto& v=s.srv[0].views;
  auto& samp=s.samplers[0].samplers[12];
  const VkDrawIndirectCommand plain{6,1,0,0};
  const VkDrawIndexedIndirectCommand indexed{6,1,0,0,0};
  d.ps.effectFog=false;
  assert(!d.tryEffectFog(plain) && !d.pending);
  d.ps.effectFog=true;
  for(unsigned k=0;k<20;k++){
    shader=d.ps.original;
    d.ps.fogAlias=new DxvkShader;
    d.m_depth.queries=s.pr.predicateObject=false;
    v[12]=v[19]=new DxvkImageView;
    samp=new DxvkSampler;
    if(k==1)v[19]=new DxvkImageView; // Same underlying VkImage, distinct view object
    if(k==2)v[12]=v[19]=nullptr;
    if(k==3)samp=nullptr;
    if(k==4)samp->u.p.compareEnable=true;
    if(k==5)v[12]->viewType=VK_IMAGE_VIEW_TYPE_2D;
    if(k==6)v[12]->format=VK_FORMAT_UNDEFINED;
    if(k==7)d.m_depth.queries=true;
    if(k==8)s.pr.predicateObject=true;
    if(k==9)d.ps.fogAlias=nullptr;
    if(k==10)v[12]->backing.sampleCount=4;
    if(k==11)v[12]->usage=0;
    if(k==12)v[12]->aspects=VK_IMAGE_ASPECT_DEPTH_BIT;
    if(k==13)v[12]->layerCount=12;
    if(k==19)v[12]->viewType=VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
    cs.m_resources[12].imageView=v[12];
    cs.m_resources[19].imageView=v[19];
    cs.m_samplers[12]=samp;
    assert(k%2 ? d.tryEffectFog(indexed) : d.tryEffectFog(plain));
    // Rebind after the immediate check. The queued command must revalidate.
    if(k==14)cs.m_resources[19].imageView=new DxvkImageView;
    if(k==15)cs.m_resources[12].imageView=nullptr;
    if(k==16)cs.m_samplers[12]=new DxvkSampler;
    if(k==17)v[12]->format=VK_FORMAT_R32_SFLOAT;
    if(k==18)shader=new DxvkShader;
    auto prior=shader;
    cs.expected=k==0||k==19?d.ps.fogAlias:prior;
    d.pending(&cs);
    assert(shader==prior && cs.draws==k+1);
  }
  assert(cs.m_effectFogHits==2 && cs.m_effectFogMisses==18 && cs.binds==4);
  for (auto mode:{0u,1u,9u,16u}) for(bool camera:{false,true}) for(auto indices:{4u,36u}) {
    cs.m_fxMode=mode;
    cs.m_fxExpect=camera;
    cs.m_fxWork={};
    auto packet=indexed;
    packet.indexCount=indices;
    assert(d.tryEffectFog(packet));
    d.pending(&cs);
    assert(cs.m_fxWork.blocked==(mode==16 && camera && indices==36));
    assert(shader==d.ps.original);
  }
  puts("PASS heavy fog veto scoped to late effects, known camera and 36 indices");
  puts("PASS effectFogAliasHits=2 effectFogAliasMisses=18 immediate and CS rebind, sampler, view, format and PS restore");
}
#include "fog_rewrite.inc"
static void module(const char* in,const char* out){
  std::ifstream file(in,std::ios::binary|std::ios::ate);
  auto bytes=std::streamoff(file.tellg());
  assert(bytes>20 && bytes%4==0);
  std::vector<uint32_t> orig(size_t(bytes)/4);
  file.seekg(0);assert(file.read(reinterpret_cast<char*>(orig.data()),bytes));
  auto ref=orig,code=orig;
  auto result=nier::surface::simplify(ref,0,true);
  if(!out){assert(!result && !rewrite(code) && code==orig);return;}
  assert(result==0x10000u && rewrite(code) && code==ref && code.size()==orig.size());
  assert(!rewrite(ref) && code==ref);
  size_t p=5;
  while(p<orig.size() && orig[p]==code[p])p+=orig[p]>>16;
  assert(p+5<=orig.size() && orig[p]==((5u<<16)|spv::OpImageSampleImplicitLod));
  assert(code[p]==((4u<<16)|spv::OpCopyObject) && code[p+4]==((1u<<16)|spv::OpNop));
  for(size_t i=0;i<orig.size();i++)if(i!=p && i!=p+3 && i!=p+4)assert(code[i]==orig[i]);
  auto other=orig;
  other[p+4]=0;assert(!rewrite(other)); // different direction
  other=orig;
  other[p]=(5u<<16)|spv::OpImageSampleExplicitLod;assert(!rewrite(other));
  for(size_t i=5;i<p;i+=orig[i]>>16){
    if((orig[i]&65535)==spv::OpSampledImage && orig[i+2]==orig[p+3]){
      other=orig;
      other[i+4]=0;assert(!rewrite(other)); // different sampler
      other=orig;
      other[i+1]=0;assert(!rewrite(other)); // incompatible type
    }
  }
  std::ofstream output(out,std::ios::binary);
  assert(output.write(reinterpret_cast<const char*>(code.data()),bytes));
}
}

int main(int argc,char** argv){
  if(argc>=3 && std::string(argv[1])=="--fog"){
    fog::module(argv[2],argc==4?argv[3]:nullptr);
    return 0;
  }
  fog::run();
  combined(argc>1?argv[1]:nullptr);
  WindSlot slot;
  DxvkCommandList commands;
  slot.convert(&commands,{8394,89,0,0,0});
  assert(commands.n==7);
  for(unsigned mode:{1u,2u})for(unsigned fault=0;fault<=15;fault++){
    Context c;
    Rc<DxvkImageView> view=new DxvkImageView;
    auto& image=view->value;
    for(unsigned frame=1;frame<=24;frame++){
      auto p=std::make_shared<nvr30::Packet>();
      nvr30::Planes now{};
      for(unsigned k=0;k<4;k++){
        now[k]=5+k;now[k+4]=.01f;now[k+8]=.05f;
        now[28+16*k+15]=1;
        now[28+16*k+3]=float(frame)/1024;
      }
      if(frame==3 && fault==8)c.device.fail=false;
      if(frame==2 && fault==8)c.device.fail=true;
      c.m_nierFrame=frame;
      if(frame==9)switch(fault){
        case 1:image.extent.width=4096;break;
        case 2:image.id=reinterpret_cast<VkImage>(2);break;
        case 3:image.epoch++;break;
        case 4:image.layout=VK_IMAGE_LAYOUT_UNDEFINED;break;
        case 5:now[12]=0.1;break;
        case 6:now[31]=1;break;
        case 7:c.m_nierFrame+=5;break;
        case 9:c.device.preferRenderPassOps=true;break;
        case 10:c.m_nvrLayout=0;break;
        case 11:c.m_foldClears=1;break;
        case 12:now[4]=0.2;break;
        case 13:now[63]=2;break;
        case 14:c.deferClear(view);break;
      }
      c.deferClear(view);
      if(fault!=15 || frame!=8)c.held[c.writes%6]=nullptr;
      nvr30::Light light{};
      std::copy_n(&now[28],16,&light[0]);std::copy_n(&now[12],16,&light[16]);
      c.atlasBegin(p,view,light,mode,true,true);
      c.atlasBegin(p,view,light,mode,true,true);
      assert(c.m_slice.frames==frame);
      bool full=frame==1 || (frame==2 && fault==8) || (frame==8 && fault==15) ||
        (frame==9 && fault && fault!=8 && fault!=12 && fault!=13 && fault!=15) ||
        (frame==10 && (fault==5 || fault==6 || fault==7 || fault==9 || fault==12 || fault==13));
      unsigned mask=full?15:nvr30::schedule(mode,frame);
      assert(c.m_slice.active==mask);
      auto clears=c.clears,draws=c.draws;
      c.pass({view},false,mask);
      c.indexed(0,395);c.indexed(1,400);
      if(frame%3)c.pass({view},true,mask);
      c.indexed(2,400);c.indexed(3,400);
      assert(c.clears==clears+!full);
      assert(c.draws==draws+795+400*bool(mask&4)+400*bool(mask&8));
      p->tiles=15;p->current=now;
      Rc<DxvkBuffer> original=new DxvkBuffer;
      original->bytes=now;
      c.m_uniformBuffers[10]=DxvkBufferSlice(original);
      c.expected=now;
      for(int k=0;k<4;k++)if(!(mask&(1<<k)))nvr30::latch(c.expected,c.m_slice.paired,k);
      c.atlasConsumer(p,{4,1,0,0},10);
      assert(c.m_uniformBuffers[10].buffer==original && original->bytes==now);
      assert(c.observed==frame*17 && (c.device.preferRenderPassOps ? !c.m_slice.initialized : c.m_slice.epoch==image.epoch));
      if(frame>=3)assert(c.device.creates==6);
      c.device.preferRenderPassOps=false;c.m_nvrLayout=63;c.m_foldClears=2;
      image.extent.width=2048;image.layout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    }
  }
  puts("PASS 768 frames modes 1/2, R02 witness, R09 before b10, 512 continuations, 13056 bindings, restore, 6 UBOs, busy fallback, cuts and 15 faults, wind convert");
}
#endif
