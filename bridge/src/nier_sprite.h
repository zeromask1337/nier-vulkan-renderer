#pragma once
#include "nier_sprite_batch.h"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

namespace dxvk::nier_sprite {
  inline bool trace() {
    static const bool enabled=[] {
      const char* s=std::getenv("NIER_SPRITE_BATCH");
      return s && !std::strcmp(s,"trace");
    }();
    return enabled;
  }

  // Read only the first word captured at creation of an immutable 16-byte
  // constant buffer. Never read a mapped driver allocation or guess an ID.
  template<class Binding> bool selector(const Binding& b,uint32_t& result) {
    if(!b.buffer || !b.buffer->spriteKnown || b.constantOffset || b.constantBound!=1)
      return false;
    result=b.buffer->spriteSelector;
    return true;
  }

  struct BindingKey {
    uint64_t cookie{},gen{};
    uint32_t offset{},size{};
    bool operator==(const BindingKey& b)const{
      return cookie==b.cookie && gen==b.gen && offset==b.offset && size==b.size;
    }
  };

  struct Snapshot {
    uint32_t vs{},ps{},first{},format{},mask{},stencil{};
    int32_t vertex{};
    bool known{},immutable{};
    const void* chunk{};
    BindingKey index;
    std::array<BindingKey,32> streams{};
    std::array<BindingKey,4> fixed{};
    std::array<const void*,5> textures{};
    std::array<const void*,16> samplers{};
    std::array<const void*,8> state{};
    bool sameMaterial(const Snapshot& b) const {
      return state==b.state && fixed==b.fixed && textures==b.textures && samplers==b.samplers &&
             index==b.index && format==b.format && mask==b.mask && stencil==b.stencil &&
             first==b.first && vertex==b.vertex;
    }
  };

  // Hypothetical groups of at most 16 sprites, always in submission order.
  // This is an upper bound. It ignores unobserved commands, resource writes,
  // dynamic viewport/scissor changes, descriptor lifetime and upload cost.
  // No result here may authorize skipping, moving or combining a draw.
  struct Group {
    uint64_t joins{};
    uint32_t length{};
    void add(bool adjacent) {
      if(!adjacent || length==16)length=1;
      else {++length;++joins;}
    }
  };

  struct Probe {
    const bool enabled=trace();
    const bool active=mode()!=Mode::Off;
    std::shared_ptr<Batch> group;
    uint64_t epoch{};
    bool unfinished{};
    uint32_t badTopology{},badFormat{},badIndexSize{},badIndexOffset{},badIndexCopy{},badLayout{};
    uint32_t badStride{},badSize{},badCopy{},badOffset{},badExtent{},badFlags{};

    void startDraw(unsigned count) {
      if(unfinished || count!=4)group.reset();
      unfinished=true;
    }

    void publish() {
      group.reset();
      ++epoch;
    }

    template<class State,class Draw,class Stage> bool collect(const State& s,const Draw& a,
        unsigned queries,unsigned variant,Stage v,Stage p,Quad& q,uint32_t& id) {
      if(!s.vs || !s.ps || s.vs->GetCommonShader()->GetName()!="vs.c49e185220c3d34734d9bed26a3039f8" ||
         s.ps->GetCommonShader()->GetName()!="fs.75668fce923df1e3de39163831d7b588")return false;
      ++stats.seen;
      if(queries || variant || s.gs || s.ds || s.hs || s.pr.predicateObject ||
         !s.om.rtvs[0] || s.om.rtvs[1] ||
         s.vs->GetCommonShader()->GetBindingMask().uavMask ||
         s.ps->GetCommonShader()->GetBindingMask().uavMask) {
        ++stats.state;return false;
      }
      for(const auto& target:s.so.targets)if(target.buffer){++stats.state;return false;}
      uint32_t ps;
      if(!selector(s.cbv[v].buffers[1],id) || !selector(s.cbv[p].buffers[1],ps) || ps!=id) {
        ++stats.selector;return false;
      }
      if(!extract(s.ia,a,q)){
        ++stats.geometry;
        const auto& ib=s.ia.indexBuffer;
        const auto* layout=s.ia.inputLayout.ptr();
        badTopology=unsigned(s.ia.primitiveTopology);badFormat=unsigned(ib.format);
        badIndexOffset=ib.offset+a.firstIndex*(ib.format==57?2u:4u);
        if(ib.buffer){
          badIndexSize=ib.buffer->Desc()->ByteWidth;
          badIndexCopy=ib.buffer->spriteSource.size();
        }
        badLayout=layout?layout->GetBindingCount():0;
        for(unsigned j=0;j<badLayout;++j){
          auto b=layout->GetInput(layout->GetAttributeCount()+j).binding();
          auto& vertex=s.ia.vertexBuffers[b.binding];
          badExtent=b.extent;badStride=vertex.stride;badOffset=vertex.offset;
          if(!vertex.buffer)break;
          auto* desc=vertex.buffer->Desc();
          badSize=desc->ByteWidth;badFlags=desc->BindFlags;
          badCopy=vertex.buffer->spriteSource.size();
          if(!badExtent || badExtent>badStride || badOffset+badExtent>badCopy)break;
        }
        return false;
      }
      return true;
    }
    uint64_t draws{},skipped{},ready{},equalIds{},immutable{},runs{},adjacent{},appended{},
      comparable{},sameSelectors{},consecutive{},images{},samplers{},geometry{},streamZero{},
      material{},stable{},linear{},chunkBreaks{},indexFixed{},vertexFixed{},untracked{};
    uint32_t frame{};
    bool have{},pending{};
    Snapshot last;
    Group list16,pack16;
    void split(){have=pending=false;}
    void begin(uint32_t count) {
      // A prior early-out before packet construction also breaks adjacency.
      if(pending || count!=4)split();
      pending=count==4;
    }

    void push(const Snapshot& s) {
      pending=false;
      ready+=s.known;
      equalIds+=s.known && s.vs==s.ps;
      immutable+=s.immutable;
      bool pack=false,list=false;
      if(!have)++runs;
      else {
        ++adjacent;
        const bool same=last.sameMaterial(s);
        const bool vertices=last.streams==s.streams;
        const bool values=last.known && s.known;
        const bool step=values && uint64_t(last.vs)+1==s.vs && uint64_t(last.ps)+1==s.ps;
        comparable+=values;
        sameSelectors+=values && last.vs==s.vs && last.ps==s.ps;
        consecutive+=step;
        images+=last.textures!=s.textures;
        samplers+=last.samplers!=s.samplers;
        geometry+=!vertices;
        streamZero+=last.streams[0].cookie!=s.streams[0].cookie;
        material+=same;
        stable+=same && vertices;
        linear+=same && vertices && step;
        chunkBreaks+=last.chunk!=s.chunk;
        pack=same && values && last.immutable && s.immutable && last.chunk==s.chunk;
        list=pack && vertices;
      }
      list16.add(list);
      pack16.add(pack);
      last=s;
      have=true;
    }

    template<class State,class Draw,class Stage> void observe(const State& s,const Draw& a,
        unsigned queries,unsigned variant,const void* chunk,Stage v,Stage p) {
      if(!s.vs || !s.ps || s.vs->GetCommonShader()->GetName()!="vs.c49e185220c3d34734d9bed26a3039f8" ||
         s.ps->GetCommonShader()->GetName()!="fs.75668fce923df1e3de39163831d7b588"){
        split();return;
      }
      ++draws;
      auto reject=[&]{++skipped;split();};
      auto layout=s.ia.inputLayout.ptr();
      const auto& ib=s.ia.indexBuffer;
      if(!layout || !ib.buffer || !s.om.rtvs[0] || s.om.rtvs[1] ||
         a.instanceCount!=1 || a.firstInstance || s.gs || s.ds || s.hs || s.pr.predicateObject ||
         queries || variant || s.vs->GetCommonShader()->GetBindingMask().uavMask ||
         s.ps->GetCommonShader()->GetBindingMask().uavMask)return reject();
      for(const auto& target:s.so.targets)if(target.buffer)return reject();
      Snapshot t{};
      t.chunk=chunk;
      const auto& cv=s.cbv[v].buffers;
      const auto& cp=s.cbv[p].buffers;
      t.known=selector(cv[1],t.vs) && selector(cp[1],t.ps);
      auto key=[](const auto& b) -> BindingKey {
        if(!b.buffer)return {};
        return {b.buffer->GetCookie(),b.buffer->scene.gen,b.constantOffset,b.constantBound};
      };
      t.fixed={key(cv[0]),key(cp[7]),key(cp[12]),key(cp[13])};
      const auto& tex=s.srv[p].views;
      t.textures={tex[0].ptr(),tex[2].ptr(),tex[13].ptr(),tex[27].ptr(),s.srv[v].views[27].ptr()};
      for(unsigned i=0;i<16;++i)t.samplers[i]=s.samplers[p].samplers[i].ptr();
      t.state={s.vs.ptr(),s.ps.ptr(),layout,s.om.rtvs[0].ptr(),s.om.dsv.ptr(),
               s.om.cbState.ptr(),s.om.dsState.ptr(),s.rs.state.ptr()};
      t.mask=s.om.sampleMask;t.stencil=s.om.stencilRef;
      t.first=a.firstIndex;t.vertex=a.vertexOffset;
      t.index={ib.buffer->GetCookie(),0,ib.offset,0};
      t.format=unsigned(ib.format);
      // D3D11_USAGE_IMMUTABLE = 1, VK_VERTEX_INPUT_RATE_VERTEX = 0.
      bool fixedVertices=layout->GetBindingCount()!=0;
      for(unsigned j=0;j<layout->GetBindingCount();++j){
        auto binding=layout->GetInput(layout->GetAttributeCount()+j).binding();
        if(binding.binding>=t.streams.size() || binding.inputRate!=0)
          return reject();
        const auto& vb=s.ia.vertexBuffers[binding.binding];
        if(!vb.buffer || !vb.buffer->GetCookie() || !vb.stride)return reject();
        t.streams[binding.binding]={vb.buffer->GetCookie(),0,vb.offset,vb.stride};
        fixedVertices&=vb.buffer->Desc()->Usage==1;
      }
      bool fixedIndex=t.index.cookie && ib.buffer->Desc()->Usage==1;
      indexFixed+=fixedIndex;vertexFixed+=fixedVertices;
      t.immutable=fixedIndex && fixedVertices;
      untracked+=!t.known;
      push(t);
    }

    template<class Log> void end(Log log) {
      split();
      if(++frame%120 || (!draws && !active))return;
      std::string l="NVR particles frame="+std::to_string(frame);
      auto field=[&](const char* name,uint64_t value){
        l+=" sprite";l+=name;l+="=";l+=std::to_string(value);
      };
      if(active){
        field("Seen",stats.seen);field("State",stats.state);field("BadId",stats.selector);
        field("BadGeometry",stats.geometry);field("Alloc",stats.allocation);field("Queued",stats.queued);
        field("Singles",stats.singles);field("Fallback",stats.fallback);field("Groups",stats.groups);
        field("Packed",stats.sprites);field("Bytes",stats.bytes);field("Programs",stats.programs);
        field("NoProgram",stats.noProgram);field("PipelineFailed",stats.pipelineFailed);
        field("Unsafe",stats.unsafe);field("Arena",stats.arena);
        if(badTopology) {
          field("Topology",badTopology);field("Format",badFormat);field("IbSize",badIndexSize);
          field("IbOffset",badIndexOffset);field("IbCopy",badIndexCopy);field("Layout",badLayout);
          field("VbStride",badStride);field("VbSize",badSize);field("VbCopy",badCopy);
          field("VbOffset",badOffset);field("VbExtent",badExtent);field("VbFlags",badFlags);
        }
        log(l);return;
      }
      field("Draws",draws);field("Skipped",skipped);field("Ready",ready);field("Unknown",untracked);
      field("EqualIds",equalIds);field("Immutable",immutable);field("Runs",runs);
      field("Adjacent",adjacent);field("Appended",appended);field("Comparable",comparable);
      field("SameSelectors",sameSelectors);field("Consecutive",consecutive);
      field("Images",images);field("Samplers",samplers);field("Geometry",geometry);
      field("StreamZero",streamZero);field("Material",material);field("Stable",stable);
      field("Linear",linear);field("ChunkBreaks",chunkBreaks);field("IndexFixed",indexFixed);
      field("VertexFixed",vertexFixed);field("List16",list16.joins);field("Pack16",pack16.joins);
      log(l);
    }
  };
}
