#pragma once
#include "nier_sprite_geometry.h"
#include <atomic>
#include <cstdlib>
#include <memory>

namespace dxvk::nier_sprite {
  enum class Mode { Off, Pack, Replay };

  inline Mode mode() {
    static const Mode result=[] {
      const auto* s=std::getenv("NIER_SPRITE_BATCH");
      const auto* fsr=std::getenv("NIER_FSR");
      const auto* hdr=std::getenv("NIER_HDR");
      const auto* scene=std::getenv("NIER_SCENE");
      if(!s || !scene || std::strcmp(scene,"1") ||
         (fsr && std::strcmp(fsr,"off")) || (hdr && std::strcmp(hdr,"full")))return Mode::Off;
      return !std::strcmp(s,"pack") ? Mode::Pack : !std::strcmp(s,"replay") ? Mode::Replay : Mode::Off;
    }();
    return result;
  }

  // The immediate context may append only while the whole packet is still
  // private to its command chunk. Once published only the CS accesses it.
  struct Batch {
    static constexpr uint32_t limit=16;
    uint32_t count=0;
    bool accepted=false;
    Quad layout;
    uint32_t selectors[limit];
    uint8_t data[limit][Quad::capacity];

    bool append(const Quad& q,uint32_t id) {
      if(count==limit || !q.count || q.count>Quad::maxStreams || !q.size || q.size>Quad::capacity)
        return false;
      if(count) {
        if(!layout.sameLayout(q))return false;
      } else {
        unsigned offset=0;
        for(unsigned j=0;j<q.count;++j) {
          const auto& s=q.streams[j];
          if(s.offset!=offset || !s.stride || s.stride>(q.size-offset)/4 || s.slot>=32)return false;
          offset+=4*s.stride;
        }
        if(offset!=q.size)return false;
        layout=q;
      }
      std::memcpy(data[count],q.bytes.data(),q.size);
      selectors[count++]=id;
      return true;
    }

    uint32_t selectorOffset() const {return layout.size*count;}
    uint32_t indexOffset() const {return selectorOffset()+16*count;}
    uint32_t byteSize() const {return indexOffset()+10*count;}

    // Preserve all four corners, the original strip winding, and blend
    // order. Each restart separates primitives of neighboring sprites.
    void pack(uint8_t* out) const {
      for(unsigned j=0;j<layout.count;++j) {
        const auto& s=layout.streams[j];
        auto* dst=out+s.offset*count;
        for(unsigned i=0;i<count;++i)
          std::memcpy(dst+4*s.stride*i,data[i]+s.offset,4*s.stride);
      }
      for(unsigned i=0;i<count;++i) {
        uint16_t strip[5];
        for(unsigned k=0;k<4;++k) {
          strip[k]=uint16_t(4*i+k);
          std::memcpy(out+selectorOffset()+16*i+4*k,selectors+i,4);
        }
        strip[4]=0xffff;
        std::memcpy(out+indexOffset()+10*i,strip,10);
      }
    }
  };

  struct Metrics {
    std::atomic<uint64_t> seen{0},state{0},selector{0},geometry{0},allocation{0},
        queued{0},singles{0},fallback{0},groups{0},sprites{0},bytes{0},programs{0},
        noProgram{0},pipelineFailed{0},unsafe{0},arena{0};
  };
  inline Metrics stats;

  template<class Context,class Draw>
  void execute(Context* ctx,Batch& b,unsigned ordinal,const Draw& original) {
    // Every command retains its original draw, including its position
    // relative to the intervening IA and constant-buffer binds.
    if(!ordinal) {
      if(b.count==1)++stats.singles;
      else {
        b.accepted=mode()==Mode::Pack && ctx->drawSpriteBatch(b);
        if(b.accepted) {
          ++stats.groups;
          stats.sprites+=b.count;
          stats.bytes+=b.byteSize();
        } else stats.fallback+=b.count;
      }
    }
    if(!b.accepted)ctx->drawIndexed(1,&original);
  }
}
