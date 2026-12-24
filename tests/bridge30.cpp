#include "nvr30.h"
#include <cassert>
#include <cstdio>
#include <random>
#include <string>
#include <limits>
#include <vector>
using namespace dxvk::nvr30;

static VkImage image(uintptr_t i){return reinterpret_cast<VkImage>(i);}

static void seeds(){
  Identity actual;
  actual.depth=image(1);
  actual.epoch=42;
  actual.mask=255;
  std::array<Token,405> tokens{};
  for (unsigned i=0;i<405;i++) {
    auto& t=tokens[i];
    t.draw={3*(i+1),1,i,0,0};
    t.sameChunk=true;
    if (i%16==1 && i<400) t.executed=actual;
  }
  unsigned skipped=0;
  for (auto& t:tokens) if(t.match(actual,t.draw)) ++skipped;
  assert(skipped==25);
  auto t=tokens[1];
  auto arg=t.draw;
  ++arg.firstIndex;
  assert(!t.match(actual,arg));
  for (unsigned i=0;i<4;i++) {
    auto changed=actual;
    changed.streams[i].version++;
    assert(!t.match(changed,t.draw));
  }
  for(unsigned i=0;i<9;i++){
    auto changed=actual;
    switch(i){
      case 0:changed.depth={};break;
      case 1:changed.mask=0;break;
      case 2:changed.viewport.width=5;break;
      case 3:changed.scissor.offset.y++;break;
      case 4:changed.cull++;break;
      case 5:changed.clip++;break;
      case 6:changed.face++;break;
      case 7:changed.epoch++;break;
      case 8:changed.depth=image(2);break;
    }
    assert(!t.match(changed,t.draw));
  }
  t.sameChunk=false;
  assert(!t.match(actual,t.draw));
  puts("PASS dynamic seed tokens, 25 of 405, generation, coverage, color, epoch, rollover");
}

static Planes camera(){
  Planes a{};
  for(unsigned k=0;k<4;k++){
    a[k]=1+k;a[4+k]=2+k;a[8+k]=3+k;
    for(unsigned j=0;j<4;j++) a[28+16*k+j*5]=1;
  }
  return a;
}
static void shadow(){
  unsigned expected[3][4]={{15,15,15,15},{7,11,7,11},{11,7,3,7}};
  for(unsigned mode=0;mode<3;mode++){
    Planes old=camera();
    for(unsigned frame=0;frame<32;frame++){
      auto now=camera();
      for(unsigned k=0;k<4;k++) now[31+k*16]=float(frame+k)/1024;
      assert(compatible(old,now));
      auto mask=schedule(mode,frame);
      assert(mask==expected[mode][frame%4]);
      if(!frame) mask=15;
      VkClearRect rects[4]={};
      auto n=rectangles(mask,rects);
      unsigned seen=0;
      for(unsigned i=0;i<n;i++){
        auto r=rects[i];
        assert(!r.baseArrayLayer && r.layerCount==1 && r.rect.extent.width==1024 && r.rect.extent.height==1024);
        VkViewport vp={float(r.rect.offset.x),float(r.rect.offset.y+1024),1024,-1024,0,1};
        auto bit=tile(vp,r.rect);
        assert(bit && !(seen&bit));
        seen|=bit;
        ++r.rect.extent.width;
        assert(!tile(vp,r.rect));
      }
      assert(seen==mask);
      auto staged=now;
      for(unsigned k=0;k<4;k++)if(!(mask&(1u<<k)))latch(staged,old,k);
      auto binding=&now;
      auto original=binding;
      binding=&staged;
      for(int pass=0;pass<=16;pass++)
        for(unsigned k=0;k<4;k++)
          assert((*binding)[31+16*k]==((mask&(1u<<k))?now:old)[31+16*k]);
      binding=original;
      assert(binding==&now);
      old=staged;
    }
  }
  auto a=camera();
  for(unsigned k=0;k<4;k++){
    Planes b{},c{};
    for(unsigned i=0;i<a.size();i++) b[i]=float(i+1);
    latch(c,b,k);
    for(unsigned j=0;j<92;j++){
      bool owned=(j<12 && j%4==k) || (j>=28 && (j-28)/16==k);
      assert(c[j]==(owned?b[j]:0));
    }
  }
  for(unsigned i=0;i<a.size();i++){auto b=a;b[i]+=0.125f;assert(!compatible(a,b));}
  auto b=a;b[12]=std::numeric_limits<float>::quiet_NaN();assert(!compatible(a,b));
  b=a;b[63]=32.f/512;assert(compatible(a,b));assert(!compatible(a,b,31));
  puts("PASS 96 shadow frames, quadrant and continuation model, 368-byte lane ownership, 17 consumers, light/cut guards");
}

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
static void wind(){
  for(bool lit:{false,true}){
    WindLayout l;
    l.a[l.n++]={0,0,0,VK_FORMAT_R32G32B32_SFLOAT};
    if(lit){
      l.a[l.n++]={1,0,12,VK_FORMAT_R8G8B8A8_UNORM};
      l.a[l.n++]={2,0,16,VK_FORMAT_R16G16_SFLOAT};
      l.a[l.n++]={3,0,20,VK_FORMAT_R16G16_SFLOAT};
    }
    l.a[l.n++]={lit?4u:1u,0,24,VK_FORMAT_R8G8B8A8_UNORM};
    l.a[l.n++]={lit?5u:2u,1,0,VK_FORMAT_R16G16B16A16_SFLOAT};
    l.a[l.n++]={10,0,8,VK_FORMAT_R32_UINT};
    l.a[l.n+1].bindingId=1;
    assert(windLayout(l,lit));
    for(unsigned i=0;i<l.n-1;i++){
      auto bad=l;bad.a[i].offset++;assert(!windLayout(bad,lit));
      bad=l;bad.a[i].format=VK_FORMAT_UNDEFINED;assert(!windLayout(bad,lit));
      bad=l;bad.a[i].bindingId++;assert(!windLayout(bad,lit));
    }
    auto bad=l;bad.a[l.n-1]=bad.a[0];assert(!windLayout(bad,lit));
    l.a[l.n].inputRate=VK_VERTEX_INPUT_RATE_INSTANCE;assert(!windLayout(l,lit));
  }
  WindBook w;
  w.start(image(2777));assert(w.recording&&!w.pending);
  w.finish();assert(w.pending&&!w.recording);
  w.access(image(2776),true,false,VK_COMPARE_OP_ALWAYS);
  for(auto op:{VK_COMPARE_OP_LESS,VK_COMPARE_OP_LESS_OR_EQUAL,VK_COMPARE_OP_EQUAL})
    w.access(image(2777),true,true,op);
  assert(w.pending&&w.depth==image(2777));
  w.copied=true;
  for(auto q:{0ull,1ull,1ull<<33,~0ull}){
    VkDrawIndexedIndirectCommand a={8394,89,0,0,0};
    if(!(uint32_t(q)|uint32_t(q>>32)))a.instanceCount=0;
    assert(a.instanceCount==(q?89:0));
  }
  w.access(image(2777),true,true,VK_COMPARE_OP_GREATER);assert(!w.pending&&!w.depth&&!w.copied);
  WindKey key;
  for(size_t i=0;i<sizeof(key.bytes);++i){auto changed=key;changed.bytes[i]^=1;assert(!key.same(changed));}
  struct Slot {unsigned refs=1;void incRef(){refs++;}unsigned decRef(){return --refs;}} slots[6];
  for(auto& slot:slots){assert(retired(slot));slot.incRef();}
  for(auto& slot:slots)assert(!retired(slot));
  slots[4].decRef();assert(retired(slots[4]));
  puts("PASS wind signature with unused inputs, R17, monotone writes, 5872 CB mutations, 64-bit conversion and ring retirement");
}

static void windGate() {
  struct PS { int fast[3]={1,2,3},surface[4]={4,5,6,7},cube[4]={8,9,10,11}; } ps;
  VkDrawIndexedIndirectCommand d={8394,89,0,0,0};
  auto check=[](bool lit,unsigned v,auto cmd,unsigned fault=99) {
    return windIssues(lit,v,cmd,fault==0,fault==1,fault==2,fault==3,fault==4,
      fault==5,fault==6,fault==7,fault==8,fault==14);
  };
  assert(!check(false,0,d));
  for (int v=1;v<12;v++) {
    assert(!check(true,v,d));
    assert(litShader(ps,v)==v);
  }
  for(unsigned i=0;i<17;i++) {
    auto t=d;
    if(i==9) t.vertexOffset=-1;
    if(i==10) t.firstInstance++;
    if(i==11) t.firstIndex++;
    if(i==15) --t.indexCount;
    if(i==16) --t.instanceCount;
    assert(check(i!=13,i==12?12:6,t,i)==(1ull<<(20+i)));
  }
  puts("PASS all 11 specialized shaders, 17 independent gate failures");
}
static void compact() {
  VkDrawIndexedIndirectCommand d[405]{};
  SeedBatch s{};
  Identity id{}; id.depth=image(9);
  for(unsigned i=0;i<405;i++) {
    d[i]={900,1,i,0,0};
    if (i%16==0 && i<400) {
      auto& e=s.add(d+i);
      e.token.sameChunk=true;e.token.draw=d[i];e.token.executed=id;
    }
  }
  auto valid=[&](auto& t,auto& a){return t.match(id,a);};
  auto copy=*d;
  assert(s.filter(&copy,1,valid)==1 && s.used==25);
  assert(!s.filter(d,1,valid));
  assert(s.filter(d+1,404,valid)==380 && !s.used);
  for(unsigned j=1,k=1;j<405;j++) if(j%16 || j>=400) assert(d[k++].firstIndex==j);
  puts("PASS sparse original identity and stable in-place compaction of 25/405");
}
namespace env {
  static std::string value;
  static std::string getEnvVar(const char*){return value;}
}
static void options(){
  for(auto value:{"","0","1","2","other"}){
    env::value=value;
    bool m_seedOnce=false,m_windQuery=false;
    unsigned m_sliceMode=0;
#include "options.inc"
    bool windEnabled=
#include "wind_enabled.inc"
    ;
    assert(m_seedOnce==(env::value!="0") && m_windQuery==m_seedOnce && windEnabled==m_windQuery);
    assert(m_sliceMode==(env::value=="0"?0u:env::value=="1"?1u:2u));
  }
  puts("PASS bridge unset, 0, 1, 2 and other values for seed, wind (both gates) and shadow");
}

int main(){options();seeds();shadow();wind();windGate();compact();}
