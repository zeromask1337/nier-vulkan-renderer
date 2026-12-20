// Standalone tests for physical buffer reuse, using mock reference-counted handles.
#include "nier_geometry.h"
#include <cassert>
#include <random>
#include <thread>
#include <cstdio>

using namespace dxvk::nier;
using Buffer=std::shared_ptr<unsigned>;
using Pool=BufferPool<Buffer,128,3>;

static void checkPool() {
  struct Heap { uint32_t heapFlags; uint64_t memoryBudget,memoryAllocated; };
  struct Device { uint32_t heapCount; Heap heaps[3]; };
  struct Type { uint32_t propertyFlags,heapIndex; };
  struct Properties { uint32_t memoryTypeCount;Type memoryTypes[4]; };
  Properties props{3,{{2,0},{1,1},{3,2},{1,2}}};
  Device d{1,{{0,0,0},{1,6ull<<30,3ull<<30}}};
  auto space=[&]{return Pool::hasSpace(d,props,1,1,2);};
  assert(!space());
  d.heapCount=2;
  assert(space());
  d.heapCount=3;
  d.heaps[2]={1,117ull<<20,128ull<<20};
  assert(space()); // small local BAR, only host-visible types
  props.memoryTypeCount=4;
  assert(!space()); // small heap can take unmapped device allocations
  props.memoryTypeCount=1;
  assert(!space()); // no eligible type
  props.memoryTypeCount=3;
  assert(space());
  d.heaps[1].memoryAllocated=(6ull<<30)-(768ull<<20)+1;
  assert(!space());
  d.heaps[1]={1,100,0};
  assert(!space());
  // A length ratio admits a probe, never a cache hit on its own.
  static_assert(Pool::companionParent(17765088)==31088904);
  static_assert(Pool::companionParent(6895248)==12066684);
  static_assert(!Pool::companionParent(0));
  static_assert(!Pool::companionParent(17765089));
  static_assert(!Pool::companionParent(32u<<20));
  static_assert(!Pool::companionParent(16u*7u*12345u));
  assert(!Pool::hasSpace(d,props,1,1,2,~uint64_t(0)));
  {
    using Primary=BufferPool<Buffer,4u<<20,2>;
    using Secondary=BufferPool<Buffer,2u<<20,1>;
    Primary parent;Secondary companion;
    std::vector<uint8_t> v(2u<<20,13);
    const uint32_t n=1u<<20,base=Primary::companionParent(n);
    assert(base>n && !parent.hasParent({n,1,0}));
    parent.put({base,1,0},{snapshot(v.data(),base),std::make_shared<unsigned>(7)});
    assert(parent.hasParent({n,1,0}) && !parent.hasParent({n,2,0}) && !parent.hasParent({n,1,1}));
    companion.put({n,1,0},{snapshot(v.data(),n),std::make_shared<unsigned>(8)});
    assert(*companion.find({n,1,0},v.data()).buffer==8);
    v[n-1]++;
    assert(!companion.find({n,1,0},v.data()).buffer);
    companion.clear();
    v[n-1]--;
    assert(*parent.find({base,1,0},v.data()).buffer==7);
  }
  Pool pool;
  std::array<unsigned char,144> src{};
  auto data=snapshot(src.data(),56);
  Pool::Key key{56,1,0};
  auto ref=std::make_shared<unsigned>(245);
  std::weak_ptr<unsigned> watch(ref);
  pool.put(key,{data,ref});
  ref.reset();
  assert(*pool.find(key,src.data()).buffer==245);
  for(unsigned j=0;j<key[0];j++) {
    src[j]=1;
    assert(!pool.find(key,src.data()).buffer);
    src[j]=0;
  }
  assert(!pool.find({56,2,0},src.data()).buffer);
  assert(!pool.find({56,1,4},src.data()).buffer);
  assert(!pool.find({52,1,0},src.data()).buffer);
  assert(!pool.find(key,nullptr).buffer);
  auto put=[&](unsigned n,unsigned i) {
    pool.put({n,1,0},{snapshot(src.data(),n),std::make_shared<unsigned>(i)});
  };
  put(36,1); put(16,2);
  auto hit=pool.find(key,src.data());
  assert(hit.bytes==data && *hit.buffer==245);
  put(24,3);
  assert(!pool.find({36,1,0},src.data()).buffer);
  assert(pool.find(key,src.data()).buffer);
  put(142,4); // too large
  assert(!pool.find({142,1,0},src.data()).buffer);
  put(128,5);
  assert(!pool.find(key,src.data()).buffer);
  assert(!watch.expired()); // independent holder
  hit={};
  assert(watch.expired());
  pool.clear();
  assert(!pool.find({128,1,0},src.data()).buffer);
  for(unsigned j=0;j<3;j++)put(24+j,4);
  put(128,7);
  put(128,8);
  assert(*pool.find({128,1,0},src.data()).buffer==8);
  pool.clear();
  // Same key, many loaders. A racing replacement can miss but may never
  // return an allocation associated with different immutable bytes.
  auto worker=[&](unsigned id) {
    std::array<uint8_t,56> in{};
    in[31]=uint8_t(id);
    for(unsigned i=0;i<2000;i++){
      pool.put(key,{snapshot(in.data(),in.size()),std::make_shared<unsigned>(id)});
      auto a=pool.find(key,in.data());
      assert(!a.buffer || (*a.buffer==id && a.bytes->at(31)==id));
      if(!(i%31))pool.clear();
    }
  };
  std::thread a(worker,1),b(worker,2),c(worker,3);
  worker(4);a.join();b.join();c.join();
}

static void checkView() {
  std::mt19937 rand(524220);
  std::vector<uint8_t> in(28*8192+1);
  auto p=in.data()+1;
  const auto n=uint32_t(in.size()-1);
  for(auto& x:in)x=uint8_t(rand());
  const uint32_t bits[] = {0x80000000u, 0x7fc00abcu, 0xff800000u};
  std::memcpy(p,bits,12);
  auto raw=snapshot(p,n);
  auto v=Mesh::attach(raw,false), i=Mesh::attach(raw,true);
  auto source=Mesh::capture(p,n,false,true);
  assert(!Mesh::attach({},false) && !Mesh::attach(snapshot(p,7),true));
  assert(!Mesh::attach(snapshot(p,27),false));
  assert(!i->vertexCount() && i->indexBytes()==n);
  assert(!std::memcmp(i->indexData(),p,n));
  assert(v->vertexCount()==source->positions.size() && v->hasBones() && !v->indexBytes());
  for(uint32_t j=0;j<v->vertexCount();j++){
    auto a=v->pointAt(j);
    auto b=v->jointAt(j);
    assert(!std::memcmp(&a,&source->positions[j],12));
    assert(!std::memcmp(&b,&source->skin[j],8));
  }
  std::array<uint32_t,3> idx{0,1,2};
  auto bytes=snapshot(idx.data(),12);
  auto one=Mesh::attach(bytes,true),two=Mesh::attach(bytes,true);
  assert(!one->get(*v,33,0,3));
  std::memset(p,0,3*28);
  for(unsigned j=0;j<3;++j) {
    p[j*28+24]=255;
    Point point{{float(j),float(-int(j)),float(j+1)}};
    std::memcpy(p+j*28,&point,12);
  }
  v=Mesh::attach(snapshot(p,84),false);
  auto b=one->get(*v,34,0,3);
  assert(b && b->hi[0]==2 && b->lo[1]==-2 && b->hi[2]==3);
  assert(one->rig(*v,34,0,3,1) && one->clusters(*v,34,0,3,3,4));
  assert(two->cache.empty() && two->sets.empty() && two->rigs.empty());
  idx[2]=3;
  auto bad=Mesh::attach(snapshot(idx.data(),12),true);
  assert(!bad->get(*v,34,0,3) && !bad->rig(*v,34,0,3,1));
}
int main() {
  checkPool();
  checkView();
  std::puts("PASS immutable storage, strict matching, eviction, concurrent use and geometry");
}
