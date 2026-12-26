#include "nvr30.h"
#include "nier_msaa.h"
namespace nier_msaa = dxvk::nier_msaa;
#include <cassert>
#include <cstdio>
#include <memory>
#include <string>
namespace nvr30=dxvk::nvr30;
template<typename T> using Rc=std::shared_ptr<T>;
constexpr int MaxNumRenderTargets=8;
enum class DxvkContextFlag {GpRenderPassBound,GpRenderPassSecondaryCmd};
enum class DxvkStatCounter {CmdDrawCalls};
struct DxvkDepthBounds { int x,y; bool operator==(const DxvkDepthBounds&)const=default; };
namespace vk { unsigned getWritableAspectsForLayout(int){return VK_IMAGE_ASPECT_DEPTH_BIT;} }
enum { DXGI_FORMAT_R32_UINT=42,D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST=4,D3D11_USAGE_IMMUTABLE=1 };
struct D3D11ShaderType {enum {eVertex};};
struct D3D11ShaderResourceMapping {static unsigned computeCbvBinding(int,unsigned slot){return slot;}};
struct DxvkShader {
  std::string name;
  int seedRole=0,uavMask=0;
  Rc<DxvkShader> fast[3],surface[4],cube[4];
  auto GetName(){return name;}
  auto debugName(){return name;}
  auto GetCommonShader(){return this;}
  auto& GetBindingMask(){return *this;}
};
struct Image {
  VkFormat format=VK_FORMAT_D24_UNORM_S8_UINT;
  bool shared=false;
  unsigned flags=0,sampleCount=8,layout=1;
  Image* image(){return this;}
  Image& info(){return *this;}
  VkImage handle(){return reinterpret_cast<VkImage>(this);}
};
struct Buffer {
  uint64_t id=1,offset=256,size=5696;
  int Usage=D3D11_USAGE_IMMUTABLE;
  bool mesh=true;
  struct {unsigned gen=2;} scene;
  unsigned char bytes[5696]{};
  auto readScene(unsigned,unsigned n){assert(n<=sizeof(bytes));return bytes;}
  auto GetCookie(){return id;}
  auto cookie()const{return id;}
  auto nvrGeneration()const{return scene.gen;}
  auto Desc(){return this;}
  struct Info {VkBuffer buffer;uint64_t offset,size;};
  Info getSliceInfo()const{return {reinterpret_cast<VkBuffer>(reinterpret_cast<uintptr_t>(this)),offset,size};}
  auto length()const{return 5696;}
  auto buffer()const{return this;}
};
struct Slot {unsigned query=0;Buffer storage;Buffer* data=&storage;};
struct DxvkContext {
  bool optIn=false;
  bool opt4() const {return optIn;}
  struct {
    bool test(DxvkContextFlag f)const{return f==DxvkContextFlag::GpRenderPassBound;}
  } m_flags;
  struct {
    struct {struct {struct {Image* view=nullptr;} color[8],depth;} renderTargets;} om;
    struct {
      struct {bool tcs=false,tes=false,gs=false;Rc<DxvkShader> vs,fs;} shaders;
      struct {
        struct {bool enableAlphaToCoverage()const{return false;} unsigned mask=255; unsigned sampleMask()const{return mask;}} ms;
        struct {bool feedbackLoop()const{return false;}} om;
        struct {
          auto conservativeMode()const{return VK_CONSERVATIVE_RASTERIZATION_MODE_DISABLED_EXT;}
          auto polygonMode()const{return VK_POLYGON_MODE_FILL;}
          bool depthClipEnable()const{return true;}
        } rs;
      } state;
    } gp;
    struct {
      struct {
        bool write=true;
        bool depthTest()const{return true;}
        bool stencilTest()const{return false;}
        bool depthWrite()const{return write;}
        auto depthCompareOp()const{return write?VK_COMPARE_OP_LESS_OR_EQUAL:VK_COMPARE_OP_EQUAL;}
      } depthStencilState;
      DxvkDepthBounds depthBounds={0,1};
      struct {int depthBiasConstant=0,depthBiasSlope=0;} depthBias;
      int frontFace=0,cullMode=1;
    } dyn;
    struct {unsigned viewportCount=1;VkViewport viewports[1]={{0,1440,2560,-1440,0,1}};
      VkRect2D scissorRects[1]={{{0,0},{2560,1440}}};} vp;
    struct {unsigned vertexStrides[2]={28,16};VkIndexType indexType=VK_INDEX_TYPE_UINT32;
      Buffer indexBuffer,vertexBuffers[2];} vi;
  } m_state;
  struct {Image* depth=nullptr;bool read=false;} m_distance;
  Buffer m_uniformBuffers[12];
  uint64_t m_passEpoch=1;
#include "seed_identity.inc"
  Slot slot;
  struct {
    Slot* slot=nullptr;bool seen=false;Image* image=nullptr;nvr30::WindBook book;
    nvr30::WindKey key;nvr30::Slice cb[3];nvr30::Identity identity;
    unsigned issued=0,used=0;
  } state;
  decltype(state)* m_wind=&state;
  bool m_nierShadow=false;
  unsigned direct=0,indirect=0,failed=0,normal=0,queries=0;
  DxvkContext* m_cmd=this;
  void temporalDraw(bool){}
  void track(Slot*){}
  void windReject(unsigned,uint64_t reason){failed++;assert(reason);state.book.reset();}
  void drawLit(int,const VkDrawIndexedIndirectCommand*,Rc<DxvkShader>){normal++;}
  void drawIndexed(int,const VkDrawIndexedIndirectCommand*){normal++;}
  template<int> void bindShader(Rc<DxvkShader> s){m_state.gp.shaders.fs=s;}
  template<bool,bool> bool commitGraphicsState(){return true;}
  void cmdBeginQuery(int,int,int){++queries;}
  void cmdEndQuery(int,int){assert(queries==1);--queries;}
  void cmdDrawIndexed(unsigned n,unsigned m,unsigned f,int b,unsigned i){
    assert(n==8394 && m==89 && !f && !b && !i && queries && !m_state.gp.shaders.fs);direct++;
  }
  void cmdDrawIndexedIndirect(VkBuffer b,uint64_t off,unsigned n,unsigned stride){
    assert(b==slot.data->getSliceInfo().buffer && off==264 && n==1 && stride==20);
    assert(m_state.gp.shaders.fs->name=="specialized");indirect++;
  }
  void addStatCtr(DxvkStatCounter,int){}
#include "wind.inc"
};
struct WindLayout {
  struct Input {
    unsigned location=0,bindingId=0,offset=0;
    VkFormat format={};
    VkVertexInputRate inputRate={};
    VkVertexInputAttributeDescription attribute() const {return {location,bindingId,format,offset};}
    VkVertexInputBindingDescription binding() const {return {bindingId,0,inputRate};}
  };
  Input a[10]={};
  unsigned n=0;
  unsigned GetAttributeCount()const{return n;}
  unsigned GetBindingCount()const{return 2;}
  Input GetInput(unsigned i)const{return a[i];}
};
struct Immediate {
  DxvkContext ctx;
  struct {unsigned queries=0,frame=9;} m_depth;
  struct {
    Rc<DxvkShader> vs,ps;
    bool hs=false,ds=false,gs=false;
    struct {bool predicateObject=false;} pr;
    struct {bool dsv=true;} om;
    struct {struct {bool buffer=false;} targets[4];} so;
    struct {
      struct : WindLayout {
        auto ptr(){return this;}
        bool operator!()const{return false;}
      } inputLayout;
      unsigned primitiveTopology=4;
      struct {Buffer* buffer=nullptr;unsigned offset=0,format=42,stride=28;} indexBuffer,vertexBuffers[2];
    } ia;
    struct {struct {Buffer* buffer=nullptr;unsigned constantOffset=0,constantBound=356;} buffers[12];} cbv[1];
  } m_state;
  template<bool... Options,class T> void EmitCs(T cmd){cmd(&ctx);}
#include "gate.inc"
  void role(bool lit) {
    auto& s=m_state;
    auto& l=s.ia.inputLayout;
    l.n=0;
    l.a[l.n++]={0,0,0,VK_FORMAT_R32G32B32_SFLOAT};
    if(lit){
      l.a[l.n++]={1,0,12,VK_FORMAT_R8G8B8A8_UNORM};
      l.a[l.n++]={2,0,16,VK_FORMAT_R16G16_SFLOAT};
      l.a[l.n++]={3,0,20,VK_FORMAT_R16G16_SFLOAT};
    }
    l.a[l.n++]={lit?4u:1u,0,24,VK_FORMAT_R8G8B8A8_UNORM};
    l.a[l.n++]={lit?5u:2u,1,0,VK_FORMAT_R16G16B16A16_SFLOAT};
    l.a[l.n].bindingId=0;l.a[l.n+1].bindingId=1;
    auto& vi=ctx.m_state.vi;
    s.ia.indexBuffer.buffer=&vi.indexBuffer;
    for(int k=0;k<2;k++){
      s.ia.vertexBuffers[k].buffer=&vi.vertexBuffers[k];
      s.ia.vertexBuffers[k].stride=vi.vertexStrides[k];
    }
    vi.indexBuffer.offset=268369920;vi.indexBuffer.size=33576;
    vi.vertexBuffers[0].offset=191823872;vi.vertexBuffers[0].size=112504;
    vi.vertexBuffers[1].offset=191758336;vi.vertexBuffers[1].size=64288;
    vi.indexBuffer.id=97237;vi.vertexBuffers[0].id=97235;vi.vertexBuffers[1].id=97236;
    for(int k:{0,2,11}){
      ctx.m_uniformBuffers[k].id=k==0?299:k==2?97260:97265;
      s.cbv[0].buffers[k].buffer=&ctx.m_uniformBuffers[k];
      s.cbv[0].buffers[k].constantBound=k==0?16:k==2?3:356;
    }
    s.vs=ctx.m_state.gp.shaders.vs=std::make_shared<DxvkShader>();
    s.ps=ctx.m_state.gp.shaders.fs=std::make_shared<DxvkShader>();
    s.vs->name=lit?"vs.386cf865a6c68fee7871c6768b999cdd":"vs.650f14a9a14b0a0759e2586ef72a2c99";
    s.ps->name=lit?"fs.06f5e95fe7f8e3459799bdad491996e8":"fs.2c489581bea68e77ef6f0709c62edf3c";
    s.ps->seedRole=lit?0:3;
    auto shader=std::make_shared<DxvkShader>();shader->name="specialized";
    s.ps->surface[2]=s.ps->cube[2]=s.ps->fast[1]=shader;
    ctx.m_state.dyn.depthStencilState.write=!lit;ctx.m_distance.read=lit;
  }
};
struct DxvkBufferSlice {explicit DxvkBufferSlice(int){}};
#define unlikely(x) (x)
struct Weld {
  unsigned binds=0,calls=0;
  void bindIndexBuffer(DxvkBufferSlice,VkIndexType){binds++;}
  void bindVertexBuffer(int,DxvkBufferSlice,int){binds++;}
  void drawIndexed(unsigned n,VkDrawIndexedIndirectCommand* d){assert(n==2 && d[0].firstIndex==0 && d[1].firstIndex==2);calls++;}
  nvr30::SeedBatch batch{};
  bool hasSeedFilter() const {return batch.used;}
  size_t filterSeedBatch(VkDrawIndexedIndirectCommand* d,size_t n){
    return batch.filter(d,n,[](auto&,auto&){return true;});
  }
  void execute(VkDrawIndexedIndirectCommand* draws,size_t count){
    auto ctx=this;int index=1,vertex=2;DxvkBufferSlice oldIndex(3),oldVertex(4);
#include "weld.inc"
  }
};
int main(int argc,char** argv){
  for(unsigned n:{1u,2u,4u,8u})for(bool opt:{false,true})for(unsigned mask:{15u,255u,~0u}){
    DxvkContext c;
    Image z;
    z.sampleCount=n;
    c.optIn=opt;
    c.m_state.om.renderTargets.depth.view=c.m_distance.depth=&z;
    c.m_state.gp.shaders.vs=std::make_shared<DxvkShader>();
    c.m_state.gp.shaders.vs->name="vs.eac4ef0e3d9c5ac08bd55608bdfaf880";
    c.m_state.gp.state.ms.mask=mask;
    nvr30::Token token{};
    token.cameraSlot=0;token.objectSlot=2;
    auto id=c.seedIdentity(token);
    assert(bool(id.depth)==(n==8 || (opt && n==4)));
    if(!id.depth)continue;
    assert(id.mask==mask && id.depth==z.handle() && id.epoch==1);
    ++c.m_passEpoch;
    assert(c.seedIdentity(token).epoch!=id.epoch);
    c.m_distance.read=true;
    assert(!c.seedIdentity(token).depth);
  }
  puts("PASS 24 seed identity cases, raw masks, depth handles, pre-read and pass epochs");
  VkDrawIndexedIndirectCommand draw={8394,89,0,0,0};
  for(unsigned samples:{4u,8u}) for(unsigned mask:{15u,255u,~0u,14u,127u})
  for(bool opt:{false,true}) for(unsigned v:{2u,6u,10u})for(unsigned f=0;f<=9;f++){
    Immediate d;
    auto& c=d.ctx;
    Image z,color;color.format=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    z.sampleCount=color.sampleCount=samples;
    c.optIn=opt;
    c.m_state.gp.state.ms.mask=mask;
    c.state.slot=&c.slot;
    c.m_state.om.renderTargets.depth.view=c.m_distance.depth=&z;
    d.role(false);
    if(argc==2){
      auto fp=std::fopen(argv[1],"rb");assert(fp);
      for(unsigned k:{0,2,11}){
        size_t n=k==0?128:k==2?48:5696;
        assert(std::fread(c.m_uniformBuffers[k].bytes,1,n,fp)==n);
      }
      assert(std::fgetc(fp)==EOF);std::fclose(fp);
    }
    assert(d.tryWind(draw,0));
    if ((samples==4 && !opt) || (mask & (samples==4?15u:255u))!=(samples==4?15u:255u)) {
      assert(!c.direct && c.failed && c.normal==1);
      continue;
    }
    assert(c.state.issued==1 && c.state.book.pending && c.direct==1 && !c.failed);
    c.state.book.copied=f!=1;
    c.m_state.om.renderTargets.color[0].view=&color;
    d.role(true);
    if(f==2)c.m_uniformBuffers[11].bytes[73]++;
    if(f==3)c.m_uniformBuffers[2].scene.gen++;
    if(f==4)c.m_state.dyn.cullMode++;
    if(f==5)c.m_state.vi.vertexBuffers[1].scene.gen++;
    if(f==6)c.m_state.dyn.depthStencilState.write=true;
    if(f==7)color.sampleCount=samples==4?8:4;
    if(f==8)c.m_state.gp.state.ms.mask&=~1u;
    if(f==9)c.m_state.gp.state.ms.mask^=1u<<12; // Raw mask identity must survive.
    assert(d.tryWind(draw,v));
    assert(c.m_state.gp.shaders.fs==d.m_state.ps);
    assert(c.indirect==!f && c.state.used==!f && c.normal==bool(f) && c.failed==bool(f));
  }
  Weld w;
  VkDrawIndexedIndirectCommand d[3]={{3,1,0,0,0},{3,1,1,0,0},{3,1,2,0,0}};
  w.batch.add(d+1);
  w.execute(d+1,1);assert(!w.binds && !w.calls);
  w.batch.add(d+1);
  w.execute(d,3);assert(w.binds==4 && w.calls==1);
  puts("PASS extracted tryWind and windDraw E3226 -> E7490, fast/surface/cube, cmdDrawIndexedIndirect and 600 sample, mask, identity and fallback cases, extracted weld zero binds on skip and one compact batch");
}
