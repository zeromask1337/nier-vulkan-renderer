// CPU-only R07 tests. The optional replay reads private geometry and a row-to-event map.
#include "nier_geometry.h"
#include <vulkan/vulkan.h>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>

using namespace dxvk::nier;
namespace fs=std::filesystem;
using Bytes=std::vector<uint8_t>;
struct Seed { VkDrawIndexedIndirectCommand cmd; unsigned eid; };

static void limits() {
  SecondarySeeds<Seed> extra;
  for (unsigned i=0;i<32;++i) extra.add(47.-(i%12),Seed{{99,1,0,0,0},i});
  assert(extra.size==12 && extra.items[0].draw.eid==11 && extra.items[1].draw.eid==23);
  for (unsigned i=1;i<extra.size;++i) {
    auto& a=extra.items[i-1];
    auto& b=extra.items[i];
    assert(a.distance<b.distance || (a.distance==b.distance && a.draw.eid<b.draw.eid));
  }
  unsigned count=0;
  extra.append(34,0,[&](auto&){ ++count; });
  assert(count==2);
  extra.append(0,147901,[&](auto&){ ++count; });
  assert(count==3);
  extra.append(36,1,[&](auto&){ assert(false); });
  extra.append(0,148000,[&](auto&){ assert(false); });
  extra.append(0,148001,[&](auto&){ assert(false); });
  extra.items[0].draw.cmd.indexCount=102;
  extra.append(35,147901,[&](const Seed& s){ assert(s.eid==23); ++count; });
  assert(count==4);

  Transform m;
  assert(m.set({{{1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,36}}}));
  Bounds box;
  assert(box.add({{-12,-14,0}}) && box.add({{12,14,0}}));
  assert(!m.seedCandidate(box));
  assert(secondaryDistance(m,box,90)==36 && secondaryDistance(m,box,5000)==36);
  assert(!secondaryDistance(m,box,89) && !secondaryDistance(m,box,5001));
  m.value[3][3]=48.f;
  assert(!secondaryDistance(m,box,108));
  m.value[3][3]=35.99f;
  assert(m.seedCandidate(box) && !secondaryDistance(m,box,108));
  m.value[3][3]=40.f;
  box.lo[0]=-8;
  box.hi[0]=8;
  assert(!secondaryDistance(m,box,108));
  box.hi[0]=9;
  box.hi[1]=5;
  assert(!secondaryDistance(m,box,108));
  box.hi[1]=6;
  assert(secondaryDistance(m,box,108)==40);
  std::cout<<"PASS secondary gates, stable nearest 12 and shared draw/index caps\n";
}

static Bytes read(const fs::path& path) {
  Bytes b(fs::file_size(path));
  assert(std::ifstream(path,std::ios::binary).read(reinterpret_cast<char*>(b.data()),b.size()));
  return b;
}

static Transform matrix(const Bytes& data,unsigned offset=0) {
  Matrix m;
  assert(offset+sizeof(m)<=data.size());
  std::memcpy(&m,data.data()+offset,sizeof(m));
  Transform t;
  assert(t.set(m));
  return t;
}

static void recorded(const fs::path& root,const fs::path& map) {
  std::map<unsigned,unsigned> events;
  std::ifstream mapping(map);
  std::string line;
  assert(std::getline(mapping,line));
  while (std::getline(mapping,line)) {
    std::istringstream s(line);
    std::string col;
    unsigned row=0;
    for (unsigned i=1;i<=9;++i) {
      assert(std::getline(s,col,','));
      if (i==4) row=std::stoul(col);
      if (i==9) events[row]=std::stoul(col);
    }
  }
  std::map<unsigned,std::unique_ptr<Mesh>> meshes;
  auto load=[&](unsigned id,unsigned size,bool index)->Mesh& {
    auto& m=meshes[id];
    if (!m) {
      auto data=std::make_shared<Bytes>(read(root/("buffer-"+std::to_string(id)+".bin")));
      assert(data->size()==size);
      m=Mesh::attach(data,index);
    }
    assert(m && m->rawIndex==index);
    return *m;
  };
  std::ifstream csv(root/"draws-2.csv");
  assert(std::getline(csv,line));
  unsigned row=1,indices=0;
  std::vector<unsigned> primary;
  SecondarySeeds<Seed> extra;
  while (std::getline(csv,line)) {
    ++row;
    std::replace(line.begin(),line.end(),',',' ');
    std::istringstream input(line);
    std::string vs,ps,record;
    unsigned color,width,samples,depth,cbmask,ic,io,bytes,iu,is,vc,vo,stride,vu,size,count,n,first,base,start;
    assert(input>>color>>width>>samples>>depth>>vs>>ps>>cbmask>>ic>>io>>bytes>>iu>>is>>
           vc>>vo>>stride>>vu>>size>>count>>n>>first>>base>>start);
    if (vs!="vs.eac4ef0e3d9c5ac08bd55608bdfaf880" || count<90 || count>14400) continue;
    assert(depth && color==100 && width==2560 && samples==8 && bytes==4);
    assert(!io && !vo && !base && !start && stride==28 && iu==1 && vu==1 && n==1 && !(count%3));
    auto& ib=load(ic,is,true);
    auto& vb=load(vc,size,false);
    std::map<unsigned,Bytes> cb;
    while (input>>record) {
      std::replace(record.begin(),record.end(),':',' ');
      std::istringstream desc(record);
      unsigned slot,id,offset,rows,bound,usage,length;
      uint64_t ptr;
      assert(desc>>slot>>id>>offset>>rows>>bound>>usage>>length);
      if (slot!=0 && slot!=11) continue;
      assert(desc>>ptr);
      unsigned need=slot==11 ? 4 : 8;
      assert(!offset && usage==2 && bound>=need && length>=16*need);
      cb[slot]=read(root/("cb-2-"+std::to_string(id)+"-0-"+std::to_string(ptr)+".bin"));
      assert(cb[slot].size()>=16*need);
    }
    const auto view=matrix(cb.at(0),64).compose(matrix(cb.at(0)));
    const auto m=view.compose(matrix(cb.at(11)));
    bool reused;
    auto r=ib.range(vb,vc,first,count,reused);
    assert(r);
    const auto rel=m.classify(r->bounds,false);
    if (rel==Transform::Clip::Outside) continue;
    if (rel==Transform::Clip::Straddle)
      if (auto t=ib.hierarchy(*r,vb); t && t->outside(m,false,true)) continue;
    const auto id=events.at(row);
    if (m.seedCandidate(r->bounds)) {
      // The first recorded command chunk ends at E3045. Later chunks lack CSV markers.
      if (id<=3045) {primary.push_back(id); indices+=count;}
    } else if (double d=secondaryDistance(m,r->bounds,count)) {
      assert(id<=3045);
      extra.add(d,Seed{{count,1,first,0,0},id});
    }
  }
  const std::vector<unsigned> original={2667,2672,3008,3010,3011,3012,3013,3014,
    3015,3017,3018,3020,3021,3032,3039,3041};
  assert(primary==original && indices==71082 && extra.size==8);
  auto order=primary;
  double last=0;
  extra.append(primary.size(),indices,[&](const Seed& seed) {
    auto d=extra.items[order.size()-primary.size()].distance;
    assert(d>=last);
    std::cout<<"E"<<seed.eid<<" d="<<d<<" count="<<seed.cmd.indexCount<<'\n';
    last=d;
    order.push_back(seed.eid);
    indices+=seed.cmd.indexCount;
  });
  auto expected=original;
  expected.insert(expected.end(),{2669,2716,2729,2726,2737,2704,2671,2720});
  assert(order==expected && indices==90618 && primary==original);
  std::cout<<"PASS draws-2.csv, 16 primary seeds / 71082 indices, 24 total / 90618 indices\n";
}

int main(int argc,char** argv) {
  assert(argc==1 || argc==3);
  limits();
  if (argc==3) recorded(argv[1],argv[2]);
}
