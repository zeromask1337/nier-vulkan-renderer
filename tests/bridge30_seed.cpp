#include "nvr30.h"
#include "../d3d11/nier_sprite.h"
#include <cstdio>
#include <cassert>
#include <memory>
#include <vector>
namespace nvr30=dxvk::nvr30;
namespace nier {
#include "secondary.inc"
}
template<typename T> using Rc=std::shared_ptr<T>;
struct DxvkShader {};
struct DxvkBufferSlice {};
struct D3D11ShaderType {enum {eVertex};};
struct D3D11ShaderResourceMapping {static unsigned computeCbvBinding(int,unsigned slot){return slot;}};
struct DxvkContext {
  std::unique_ptr<nvr30::SeedBatch> m_seedFilter;
#include "filter.inc"
  unsigned retained=0, checks=0;
  void drawIndexed(size_t count,const VkDrawIndexedIndirectCommand*){retained+=count;}
  void drawLit(size_t,const VkDrawIndexedIndirectCommand*,int){assert(false);}
  unsigned draws=0,tagged=0,binds=0;
  nvr30::Identity identity{};
  void bindIndexBuffer(DxvkBufferSlice,VkIndexType){++binds;}
  void bindVertexBuffer(int,DxvkBufferSlice,int){++binds;}
  void bindUniformBuffer(int,int,DxvkBufferSlice){++binds;}
  template<int> void bindShader(Rc<DxvkShader>){}
  void seedDraw(nvr30::Token* token,VkDrawIndexedIndirectCommand cmd){
    draws++;
    if(token){
      ++tagged;
      assert(cmd.firstIndex<16 || cmd.firstIndex>=396);
      assert(token->objectSlot==11 && token->cameraSlot==0);
      token->executed=identity;
    }
  }
  bool seedDuplicate(const nvr30::Token& t,const VkDrawIndexedIndirectCommand& d){++checks;return t.match(identity,d);}
};
#include "prefix.inc"
#include "../util/util_flags.h"
#include "../util/util_math.h"
#include "../util/rc/util_rc.h"
namespace dxvk {
#include "chunk.inc"
#include "chunk_impl.inc"
}
using Command=VkDrawIndexedIndirectCommand;
static auto current=
#include "indexed.inc"
;
static auto baseline=[](DxvkContext* ctx,const Command* draws,size_t count){
  ctx->drawIndexed(count,draws);
};
static_assert(std::is_empty_v<decltype(current)>);
static_assert(sizeof(dxvk::DxvkCsDataCmd<decltype(current),Command>)==
              sizeof(dxvk::DxvkCsDataCmd<decltype(baseline),Command>));
template<class F>
static size_t record(F fn,bool once,unsigned perBatch) {
  dxvk::DxvkCsChunk chunk;
  chunk.init(dxvk::DxvkCsChunkFlag::SingleUse);
  DxvkContext ctx;
  ctx.identity.depth=reinterpret_cast<VkImage>(1);
  auto prefix=std::make_shared<DepthPrefix>();
  if(once) prefix->winners=std::make_unique<nvr30::SeedBatch>();
  assert(chunk.push([prefix](DxvkContext* c){prefix->run(c);}));
  dxvk::DxvkCsDataBlock* data=nullptr;
  uintptr_t lo=0,hi=0;
  for(unsigned i=0;i<400;i++){
    Command* ptr;
    if(i%perBatch==0){
      data=chunk.pushCmd<Command>(fn,1);
      assert(data);
      ptr=static_cast<Command*>(data->first());
    }else ptr=static_cast<Command*>(chunk.pushData(data,1));
    assert(ptr);
    new(ptr) Command{30,1,i<16?i:396+i,0,0};
    if(i<25){
      DepthPrefix::Draw rec{};
      rec.cmd=*ptr;rec.original=ptr;
      prefix->early.push_back(rec);
    }
    prefix->draws++;
    if(!i)lo=reinterpret_cast<uintptr_t>(ptr);
    hi=reinterpret_cast<uintptr_t>(ptr+1);
  }
  auto bytes=hi-lo+sizeof(dxvk::DxvkCsDataCmd<F,Command>);
  chunk.executeAll(&ctx);
  assert(chunk.empty() && ctx.draws==25 && ctx.checks==(once?25:0));
  assert(ctx.retained==(once?375:400) && !ctx.hasSeedFilter());
  return bytes;
}
// Exercise the actual batching tail and EmitCsCmd, including prefix reset
// on allocation failure. No device or D3D object is required.
struct Recorder {
  using DxvkVertexInput=int;
  using DxvkViewport=float;
  enum class D3D11CmdType {None,DrawIndexed};
  enum class GpuFlushType {ImplicitWeakHint};
  static constexpr bool IsDeferred=false;
  struct Shader {
    int fast[4]{},surface[4]{},cube[4]{};
    Shader* GetCommonShader(){return this;}
  } shader;
  struct {Shader* ps;} m_state{&shader};
  std::shared_ptr<DepthPrefix> m_prefix=std::make_shared<DepthPrefix>();
  std::shared_ptr<int> m_sceneCopy,m_quad,m_twin;
  DepthPrefix::Draw* m_candidate=nullptr;
  dxvk::DxvkCsChunk chunk;
  auto AllocCsChunk()->dxvk::DxvkCsChunk* {assert(false);return nullptr;}
  void EmitCsChunk(dxvk::DxvkCsChunk*){assert(false);}
  void cancelDistance4(){ assert(false); }
  Recorder* GetTypedContext(){return this;}
  void ConsiderFlush(GpuFlushType){assert(false);}
  dxvk::DxvkCsChunk* m_csChunk=&chunk;
  dxvk::DxvkCsDataBlock* m_csData=nullptr;
  D3D11CmdType m_csDataType=D3D11CmdType::None;
  unsigned m_litBatch=0;
  dxvk::nier_sprite::Probe m_sprite;
#include "emit.inc"
#include "original.inc"
  void BatchDrawIndexed(const Command& draw){
    unsigned variant=0;
#include "batch.inc"
  }
  void run(bool once,unsigned group,size_t expected){
    // This extract starts after shader matching. Exercise both outcomes.
    assert(m_sprite.enabled);
    m_sprite.have=once;
    DxvkContext ctx;
    ctx.identity.depth=reinterpret_cast<VkImage>(1);
    chunk.init(dxvk::DxvkCsChunkFlag::SingleUse);
    if(once)m_prefix->winners=std::make_unique<nvr30::SeedBatch>();
    assert(chunk.push([prefix=m_prefix](DxvkContext* c){prefix->run(c);}));
    uintptr_t lo=0,hi=0;
    for(unsigned i=0;i<400;i++){
      if(i%group==0)m_csDataType=D3D11CmdType::None;
      Command cmd{30,1,i<16?i:396+i,0,0};
      if(i<25){
        auto& rec=m_prefix->early.emplace_back();
        rec.cmd=cmd;
        if(once)m_candidate=&rec;
      }
      ++m_prefix->draws;
      BatchDrawIndexed(cmd);
      assert(m_prefix && !m_candidate);
      if(!i)lo=reinterpret_cast<uintptr_t>(m_csData->first());
      hi=reinterpret_cast<uintptr_t>(m_csData->at(m_csData->count()));
    }
    assert(hi-lo+sizeof(dxvk::DxvkCsDataCmd<decltype(current),Command>)==expected);
    assert(m_sprite.appended==(once ? 400-400/group : 0));
    chunk.executeAll(&ctx);
    assert(ctx.draws==25 && ctx.retained==(once?375:400) && !ctx.hasSeedFilter());
  }
};
static void chunks(){
  for(unsigned group:{2u,4u,400u}){
    auto bytes=record(baseline,false,group);
    assert(record(current,false,group)==bytes && record(current,true,group)==bytes);
    for(bool once:{false,true}) Recorder{}.run(once,group,bytes);
    printf("PASS 400 BatchDrawIndexed calls, %u batches, v2.9 = off = on = %zu bytes excluding shared prefix, no split\n",400/group,bytes);
  }
  DxvkContext ctx;
  Command stream[300]{};
  auto filter=std::make_unique<nvr30::SeedBatch>();
  for(unsigned i=100;i<125;i++)filter->add(stream+i);
  assert(filter->overlaps(stream+98,3) && filter->overlaps(stream+124,4));
  ctx.setSeedFilter(std::move(filter));
  for(unsigned i=0;i<80;i++){
    auto p=stream+(i<40?i:125+i);
    assert(!ctx.m_seedFilter->overlaps(p,1));
    current(&ctx,p,1);
  }
  assert(!ctx.checks && ctx.m_seedFilter->used==25 && ctx.retained==80);
  DepthPrefix{}.run(&ctx);
  assert(!ctx.hasSeedFilter());
  puts("PASS 80 range rejects, 0 identity calls, next prefix clears stale tokens");
}
int main(){
  setenv("NIER_SPRITE_BATCH","trace",1);
  chunks();
  for(unsigned fault=0;fault<=3;fault++){
    DxvkContext ctx;
    ctx.identity.depth=reinterpret_cast<VkImage>(1);
    DepthPrefix p{};
    p.winners=std::make_unique<nvr30::SeedBatch>();
    p.secondary=std::make_unique<nier::SecondarySeeds<DepthPrefix::Draw>>();
    p.draws=fault==1?39:405;
    VkDrawIndexedIndirectCommand draws[405]{};
    for(unsigned j=0;j<405;j++){
      draws[j]={j<16?8100u:2001u,1,j,0,0};
      DepthPrefix::Draw rec{};
      rec.cmd=draws[j];
      if(!(fault==2 && j==4))rec.original=&draws[j];
      if(j<16){
        p.early.push_back(rec);
        p.indices+=rec.cmd.indexCount;
      }else p.secondary->add(47.0-0.02*j,std::move(rec));
    }
    p.run(&ctx);
    assert(ctx.draws==(fault==1?0:25));
    assert(ctx.binds==(fault==1?0:78));
    assert(ctx.tagged==(fault==1?0:fault==2?24:25));
    assert(ctx.hasSeedFilter()==bool(ctx.tagged));
    if(fault==3)ctx.identity.epoch++;
    auto n=ctx.hasSeedFilter()?ctx.filterSeedBatch(draws,405):405;
    assert(n==(fault==1 || fault==3?405:fault==2?381:380));
    assert(!ctx.hasSeedFilter());
    if(!fault)for(unsigned j=0;j<n;j++)assert(draws[j].firstIndex==j+16);
  }
  puts("PASS extracted DepthPrefix and SecondarySeeds, 405 candidates, 16+9 tagged, 380 retained, prefix threshold, chunk rollover and epoch fallback");
}
