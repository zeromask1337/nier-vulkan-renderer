#define TEST_PAIRED
#include "bridge30_mock.cpp"
#include <numeric>

namespace env {
  static std::string getEnvVar(const char* key) {
    auto value=std::getenv(key);
    return value?value:"";
  }
}

static void options(Immediate& d) {
  auto& m_slice=d.c.m_slice;
  auto& m_sliceMode=d.m_sliceMode;
  auto& m_atlasPair=d.m_atlasPair;
  bool m_atlasTrace=false;
#include "atlas_options.inc"
#include "slice_options.inc"
  assert(m_atlasTrace==bool(m_slice.ext));
  assert(m_atlasPair==(m_slice.ext==1 && m_sliceMode==2));
}

int main() {
  // Retain the v3.0 depth-only control, then exercise the paired CS path.
  combined(nullptr);
  {
    Immediate d;
    unsetenv("NIER_SHADOW_SLICE_EXT");
    d.m_sliceMode=2;
    options(d);
    assert(d.m_atlasPair && d.c.m_slice.ext==1);
    nvr30::Planes planes{};
    for(unsigned k=0;k<4;k++)planes[43+16*k]=1;
    for(unsigned frame=1;frame<=2;frame++){
      nvr30::Light light{};
      light[15]=1;
      planes[79]=frame/1024.f;
      d.frame(frame,2,false,light,planes);
    }
    d.ps.name="fs.8602741fa1478df28ee6b402a5033071";
    auto old=d.c.m_uniformBuffers[10].buffer;
    d.screen();
    assert(d.c.m_uniformBuffers[10].buffer==old && d.c.m_slice.fogPatches==1);
  }
  for(unsigned ext:{0u,1u,2u}) for(unsigned fault=0;fault<10;fault++) {
    Immediate d;
    setenv("NIER_SHADOW_SLICE_EXT",std::to_string(ext).c_str(),1);
    for(unsigned mode:{0u,1u,2u}) {
      d.m_sliceMode=mode;
      options(d);
      assert(d.c.m_slice.ext==ext);
    }
    auto& c=d.c;
    auto& a=c.m_slice;
    Rc<DxvkImageView> z=new DxvkImageView, r=new DxvkImageView;
    r->value.id=reinterpret_cast<VkImage>(2);
    r->value.format=VK_FORMAT_R32_SFLOAT;
    auto& rt=c.m_state.om.renderTargets;
    rt.depth.view=z;
    rt.color[0].view=r;
    unsigned stamp[2][4]={};
    for(unsigned frame=1;frame<=8;frame++) {
      c.m_nierFrame=frame;
      c.deferClear(z);
      c.deferClear(r);
      auto p=std::make_shared<nvr30::Packet>();
      p->tiles=15;
      for(unsigned k=0;k<4;k++) {
        p->current[43+16*k]=1;
        p->current[31+16*k]=frame/1024.f;
      }
      if(frame==4) switch(fault) {
        case 1:p->current[31]=1;break;
        case 2:p->current[63]=1;break;
        case 3:p->current[79]=1;break;
        case 4:r->value.epoch++;break;
        case 5:r->value.id=reinterpret_cast<VkImage>(3);break;
        case 6:c.missingClear=true;break;
        case 7:p->tiles=7;break;
        case 8:r->value.sampleCount=2;break;
      }
      nvr30::Light light{};
      std::copy_n(&p->current[28],16,light.begin());
      auto previous=a.paired;
      c.atlasBegin(p,z,light,2,true,false);
      unsigned mask=a.active;
      if(ext!=1 || frame==1 || (frame==4 && (fault==1 || fault==4 || fault==5 || fault==8)))
        assert(mask==15);
      if(ext==1 && (frame==2 || frame==3 || (!fault && frame>1)))
        assert(mask==nvr30::schedule(2,frame));
      if(c.missingClear)mask=15;
      unsigned before=c.clears;
      c.pass({z,r},false,mask);
      assert(c.clears==before+(mask!=15));
      for(unsigned k=0;k<4;k++){
        if(k==2 && !c.missingClear)c.pass({z,r},true,mask);
        auto draws=c.draws;
        c.indexed(k,25);
        assert(c.draws==draws+((mask&(1u<<k))?25:0));
        for(auto& pixels:stamp) {
          if(c.draws!=draws)pixels[k]=frame;
          assert(pixels[k] && ((pixels[k]==frame)==bool(mask&(1u<<k))));
        }
      }
      Rc<DxvkBuffer> original=new DxvkBuffer;
      original->bytes=c.expected=p->current;
      c.m_uniformBuffers[10]=DxvkBufferSlice(original);
      for(unsigned k=0;k<4;k++)if(!(mask&(1u<<k)))nvr30::latch(c.expected,previous,k);
      c.atlasConsumer(p,{4,1,0,0},10);
      assert(!a.staged && !a.plan && a.active==15 && c.m_uniformBuffers[10].buffer==original);
      bool same=!(fault==9 && frame==4);
      if(!same)c.expected=p->current;
      c.atlasFog({4,1,0,0},same,true);
      assert(c.m_uniformBuffers[10].buffer==original && original->bytes==p->current);
      if(frame==4 && ext==1 && fault) {
        assert(a.issues);
        if(fault==1)assert(a.issues&nvr30::C0);
        if(fault==2)assert(a.issues&nvr30::C2);
        if(fault==3)assert(a.issues&nvr30::C3);
        if(fault==6)assert(a.issues&nvr30::Fold);
        if(fault==9)assert(a.issues&nvr30::Fog);
      }
      c.missingClear=false;
      r->value.sampleCount=1;
    }
    if(ext)assert(std::accumulate(std::begin(a.why.first),std::end(a.why.first),uint64_t{})==a.invalid);
    if(ext!=1)assert(!a.patches && !a.fogPatches && !c.clears && !a.skipped);
    if(ext==1 && !fault)assert(a.patches==7 && a.fogPatches==7 && a.invalid==1);
  }
  puts("PASS paired R32/D32, 240 frames, modes 0/1/2, R10 + volume restore, first causes, 9 faults");
}
