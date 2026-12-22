// Run with no arguments for synthetic cases, or pass the directory containing
// draws-2.csv and its buffer and constant snapshots. Does not require DXVK.
#include "../bridge/src/nier_geometry.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <sstream>
#include <thread>
using namespace dxvk::nier;
namespace fs=std::filesystem;
using Bytes=std::vector<uint8_t>;
constexpr Matrix identity={{{1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,1}}};

static void synthetic() {
  assert(weldShadow("vs.a676491d1527e1c99dc67c59b9216d6a"));
  assert(!weldShadow("vs.b033179526b6ea111a93a0a42539038a"));
  assert(identify("vs.386cf865a6c68fee7871c6768b999cdd")==Shape::Unknown);
  assert(identify("vs.b033179526b6ea111a93a0a42539038a")==Shape::CascadeCutout);
  for (unsigned stride:{12u,16u,20u}) {
    Bytes raw(5*stride+1);
    auto src=raw.data()+1;
    auto read=[&]{return Wind::read(src,5*stride);};
    assert(read().matches(stride,5) && !read().matches(stride,4) && !read().matches(8,5));
    assert(!Wind::read(nullptr,5*stride).matches(stride,5));
    assert(!Wind::read(src,5*stride-1).matches(stride,5));
    for (uint16_t h:{0x3c01,0xbc01,0x7c00,0x7e00,0xfc00}) {
      std::memcpy(src+4*stride+4,&h,2);
      assert(!read().matches(stride,5));
    }
    uint16_t one=0xbc00;
    std::memcpy(src+4*stride+4,&one,2);
    assert(read().matches(stride,5));
    if (stride==20) {
      float invalid=std::numeric_limits<float>::quiet_NaN();
      std::memcpy(src+8,&invalid,4);
      assert(!read().count);
    }
  }
  float wave[12]={};
  for (auto& f:wave) {
    f=std::numeric_limits<float>::infinity();
    assert(Wind::padding(wave)<0);
    f=std::numeric_limits<float>::quiet_NaN();
    assert(Wind::padding(wave)<0);
    f=0;
  }
  wave[0]=-.5f; wave[4]=1.f; wave[10]=-.75f;
  assert(std::abs(Wind::padding(wave)-(.02+1.01*2.01*1.25))<1e-8);
  assert(Wind{}.expand(Matrix{},identity,wave)<0);
  Transform clip;
  Matrix invalid=identity;
  invalid.row[3][2]=std::numeric_limits<float>::infinity();
  assert(!clip.set(invalid) && clip.set(identity));
  Bounds near;
  assert(near.add({{1.f,0,.5f}}) && !clip.outside(near,true));
  near.lo[0]=near.hi[0]=1.01f;
  assert(clip.outside(near,true) && !clip.outside(near,true,.011));
  assert(!clip.outside(near,true,-1) && !clip.outside(near,true,NAN));
  wave[2]=500000;
  assert(!Wind::boundedPhase(near,identity,wave,.02));

  Mesh v;
  v.positions={{{-4,0,.5f}},{{4,0,.5f}},{{0,0,.5f}},{{0,0,-1.f}}};
  std::vector<uint32_t> ib;
  for (int j=0;j<32768;++j) ib.insert(ib.end(),3,j%2);
  ib.insert(ib.end(),{0,1,2});
  ib.insert(ib.end(),3*192,3);
  ib.insert(ib.end(),{0,0,4});
  auto m=Mesh::capture(ib.data(),ib.size()*4,true);
  bool reused;
  assert(!m->range(v,0,0,576,reused) && !m->range(v,1,~0u,576,reused));
  assert(!m->range(v,1,ib.size()-3,3,reused));
  auto r=m->range(v,1,0,576,reused);
  assert(r && !reused && !r->published.load() && !clip.outside(r->bounds,true));
  assert(m->range(v,1,0,576,reused)==r && reused);
  std::vector<std::thread> threads;
  for (unsigned i=0;i<8;i++) threads.emplace_back([&]{
    if (auto t=m->hierarchy(*r,v)) assert(t->outside(clip,true));
  });
  for (auto& t:threads) t.join();
  auto tree=m->hierarchy(*r,v);
  assert(tree && tree->outside(clip,true) && tree==r->published.load());
  Matrix translated=identity;
  translated.row[0][3]=4; // visible instance after a completely hidden one
  Transform second;
  assert(second.set(translated) && !tree->outside(second,true));
  auto get=[&](uint32_t first,uint32_t count) {
    auto range=m->range(v,1,first,count,reused);
    assert(range);
    return m->hierarchy(*range,v);
  };
  assert(!get(0,573) && !get(0,3*32769));
  Mesh::BuildBudget budget;
  auto shortRange=m->range(v,1,3,576,reused);
  auto large=m->range(v,1,0,3*32768,reused);
  assert(m->hierarchy(*shortRange,v,&budget) && budget.remaining==budget.limit-192);
  assert(!m->hierarchy(*large,v,&budget) && !large->published.load());
  budget={};
  assert(m->hierarchy(*large,v,&budget)->nodes.size()==2047 && !budget.remaining);
  assert(m->hierarchy(*r,v,&budget)==tree);
  assert(!get(3*32768-573,576)->outside(clip,true));
  auto z=get(3*32769,576);
  assert(z->outside(clip,true) && !z->outside(clip,false));
  assert(m->range(v,1ull<<32|1,0,576,reused)!=r && !reused);
  assert(!std::memcmp(m->indices.data(),ib.data(),ib.size()*4));
  std::cout<<"PASS layout, wind, planes, reuse, concurrent publication and visibility\n";
}

static Bytes read(const fs::path& path) {
  Bytes bytes(fs::file_size(path));
  assert(std::ifstream(path,std::ios::binary).read(reinterpret_cast<char*>(bytes.data()),bytes.size()));
  return bytes;
}
template<class T> static T load(const Bytes& data,size_t off=0) {
  assert(data.size()>=sizeof(T) && off<=data.size()-sizeof(T));
  T result;
  std::memcpy(&result,data.data()+off,sizeof(T));
  return result;
}
struct Count {
  unsigned draws=0;
  uint64_t indices=0;
  void add(uint64_t n) { ++draws; indices+=n; }
};
std::ostream& operator<<(std::ostream& os,Count c) { return os<<c.draws<<"/"<<c.indices; }

// Independent double-precision verification. Every vertex of each triangle,
// and every corner of its local deformation cube, must be strictly outside
// a COMMON plane. Convexity then excludes the entire clipped primitive.
using Vector=std::array<double,4>;
static Vector multiply(const Matrix& a, const Vector& b) {
  Vector result{};
  for (unsigned j=0;j<4;++j)
    for (unsigned k=0;k<4;++k) result[j]+=a.row[j][k]*b[k];
  return result;
}
// Independently evaluate both wave terms from the captured COLOR and half
// normals. For billboards the offset uses columns divided by *row* lengths.
static void checkMotion(const Mesh& vb,unsigned i,const Matrix& model,const Matrix& view,
                        const Bytes& stream,const float* wave,double pad) {
  const auto step=stream.size()/vb.vertexCount();
  const auto base=i*step;
  Point point=vb.pointAt(i);
  Vector local={point.v[0],point.v[1],point.v[2],1};
  if (step==20) {
    double m[3][3]={};
    for (unsigned j=0;j<3;++j) for (unsigned k=0;k<3;++k)
      for (unsigned l=0;l<4;++l) m[j][k]+=double(view.row[j][l])*model.row[l][k];
    for (unsigned k=0;k<3;++k) {
      double len=0,dot=0;
      for (unsigned j=0;j<3;++j) {
        len+=m[k][j]*m[k][j];
        dot+=m[j][k]*load<float>(stream,base+8+4*j);
      }
      local[k]+=dot/std::sqrt(len);
    }
  }
  auto p=multiply(model,local);
  const auto color=vb.raw->data()+28*i+24;
  double a=wave[1]-wave[2]*std::hypot(p[0],p[1],p[2]);
  double b=wave[5]-wave[6]*(color[1]/255.);
  assert(std::abs(a)<262144 && std::abs(b)<262144);
  for (unsigned k=0;k<3;++k) {
    auto h=load<uint16_t>(stream,base+k*2);
    int exp=(h>>10)&31;
    double normal=std::ldexp((h&1023)+(exp?1024:0),std::max(exp,1)-25);
    if (h&0x8000) normal=-normal;
    assert(std::abs(normal)<=1.);
    double f=k==1 ? std::max(.2f,wave[9]) : wave[8+k];
    double oscillation=k==1 ? std::cos(b) : std::sin(k==2 ? b*.7f : b);
    double motion=((std::cos(a)+1)*wave[0]*normal+(oscillation+1)*wave[4]*f)*(color[0]/255.);
    assert(std::abs(local[k]+motion-point.v[k])<=pad);
  }
}
static void verify(const Mesh& ib,const Mesh& vb,unsigned first,unsigned count,unsigned stride,
                   const Matrix& model,const Matrix& view,const Matrix& projection,double pad,bool z,
                   const Bytes* stream,const float* wave) {
  for (unsigned j=0;j<count;j+=3) {
    unsigned common=z ? 63 : 15;
    for (unsigned k=0;k<3;++k) {
      uint32_t index=0;
      std::memcpy(&index,ib.indexData()+size_t(first+j+k)*stride,stride);
      assert(index<vb.vertexCount());
      if (stream) checkMotion(vb,index,model,view,*stream,wave,pad);
      auto p=vb.pointAt(index);
      unsigned mask=z ? 63 : 15;
      for (unsigned corner=0;corner<(pad>0 ? 8u : 1u);++corner) {
        Vector q={0,0,0,1};
        for (unsigned l=0;l<3;++l) q[l]=p.v[l]+((corner>>l)&1 ? pad : -pad);
        auto [x,y,d,w]=multiply(projection,multiply(view,multiply(model,q)));
        double plane[]={w+x,w-x,w+y,w-y,d,w-d};
        for (unsigned l=0;l<6;++l) {
          assert(std::isfinite(plane[l]));
          if (plane[l]>=-1e-5) mask&=~(1u<<l);
        }
      }
      assert(mask);
      common&=mask;
    }
    assert(common);
  }
}

// Simulate the already shipped R32 sector policy to separate BVH savings
// from triangles that the original renderer would already have skipped.
static unsigned residual(Mesh& ib,Mesh& vb,uint64_t cookie,unsigned first,unsigned count,
                         const std::vector<Transform>& instances,bool z) {
  unsigned total=count*instances.size();
  if (count<7200 || instances.size()>16) return total;
  auto parts=ib.clusters(vb,cookie,first,count,768,4);
  if (!parts) return total;
  unsigned hidden=0, active=0;
  for (auto& m:instances) {
    bool open=false;
    for (auto& p:parts->blocks) {
      if (m.outside(p.bounds,z)) {
        hidden+=p.count;
        open=false;
      } else {
        active+=!open;
        open=true;
      }
    }
  }
  return active<=48 && hidden>=active*384 ? total-hidden : total;
}

static void replay(const fs::path& dir,bool z) {
  std::map<unsigned,std::unique_ptr<Mesh>> buffers;
  std::map<unsigned,Wind> wind;
  std::map<unsigned,Bytes> auxiliary;
  std::map<size_t,std::vector<fs::path>> sizes;
  for (auto& f:fs::directory_iterator(dir))
    if (f.path().filename().string().starts_with("buffer-")) sizes[f.file_size()].push_back(f.path());
  auto mesh=[&](unsigned cookie,unsigned length,bool index) -> Mesh& {
    auto& m=buffers[cookie];
    if (!m) {
      auto bytes=read(dir/("buffer-"+std::to_string(cookie)+".bin"));
      assert(bytes.size()==length);
      m=Mesh::attach(snapshot(bytes.data(),length),index);
    }
    assert(m && m->rawIndex==index);
    return *m;
  };
  struct Stats { Count seen,box,tree,extra; };
  std::map<std::string,Stats> stats;
  Count checked,added,seed,seedRemoved,prefix,prefixRemoved;
  std::ifstream csv(dir/"draws-2.csv");
  std::string line;
  assert(std::getline(csv,line));
  unsigned row=1;
  while (std::getline(csv,line)) {
    ++row;
    std::replace(line.begin(),line.end(),',',' ');
    std::istringstream input(line);
    std::string vs,ps,record;
    unsigned color,width,samples,depth,cbmask,ic,io,stride,iu,is,vc,vo,vsr,vu,size,count,n,first,base,start;
    assert(input>>color>>width>>samples>>depth>>vs>>ps>>cbmask>>ic>>io>>stride>>iu>>is>>
           vc>>vo>>vsr>>vu>>size>>count>>n>>first>>base>>start);
    auto s=identify(vs);
    if (s==Shape::Unknown || s==Shape::Palette || s==Shape::Wind || count<90 ||
        stride!=(billboard(s)?2u:4u)) continue;
    assert(depth && !io && !vo && !base && !start && iu==1 && vu==1 && vsr==28 &&
           n && n<=128 && (instanced(s) || n==1) && !(count%3));
    assert((shadow(s) && width==2048 && color==100 && samples==1) ||
           (!shadow(s) && width==2560 && (color==100 || color==122) && samples==8));
    auto& ib=mesh(ic,is,true);
    auto& vb=mesh(vc,size,false);
    std::map<unsigned,Bytes> cb;
    while (input>>record) {
      std::replace(record.begin(),record.end(),':',' ');
      std::istringstream desc(record);
      unsigned slot,id,offset,rows,bound,usage,bytes;
      uint64_t ptr;
      assert(desc>>slot>>id>>offset>>rows>>bound>>usage>>bytes);
      if (slot!=(shadow(s)?5u:0u) && slot!=11 && !(slot==2 && (simpleWind(s)||billboard(s)))) continue;
      assert(desc>>ptr);
      unsigned need=slot==11 ? 4*n : slot==2 ? 3 : slot==5 ? 4 : 8;
      assert(!offset && usage==2 && bound>=need && bytes>=16*need);
      cb[slot]=read(dir/("cb-2-"+std::to_string(id)+"-0-"+std::to_string(ptr)+".bin"));
      assert(cb[slot].size()>=16*need);
    }
    Matrix view=load<Matrix>(cb.at(shadow(s)?5:0));
    Matrix proj=shadow(s)?identity:load<Matrix>(cb.at(0),64);
    Transform camera,projection;
    assert(camera.set(view) && projection.set(proj));
    if (!shadow(s)) camera=projection.compose(camera);
    bool reused;
    auto range=billboard(s)?nullptr:ib.range(vb,vc,first,count,reused);
    assert(billboard(s) || range);
    auto b=billboard(s)?ib.leaf(vb,vc,first,count):&range->bounds;
    assert(b);
    const bool deformed=simpleWind(s) || billboard(s);
    std::array<float,12> wave{};
    if (deformed) {
      wave=load<decltype(wave)>(cb.at(2));
      unsigned step=billboard(s)?20:16;
      const auto length=step*vb.vertexCount();
      if (!wind.count(vc)) {
        // This capture omits VB1 IDs. Do not silently choose among candidates.
        const auto& files=sizes.at(length);
        assert(files.size()==1);
        auto& bytes=auxiliary[vc];
        bytes=read(files.front());
        wind[vc]=Wind::read(bytes.data(),bytes.size());
        std::cout<<"VB0 "<<vc<<" candidate VB1 "<<files[0].filename()<<'\n';
      }
      assert(wind[vc].matches(step,vb.vertexCount()));
    } else {
      // Warm range lookup, as on the second frame.
      assert(ib.range(vb,vc,first,count,reused)==range && reused);
    }
    bool whole=true,hidden=true;
    std::vector<Transform> instances;
    std::vector<double> pads;
    for (unsigned j=0;j<n;++j) {
      Matrix model=load<Matrix>(cb.at(11),64*j);
      Transform world;
      assert(world.set(model));
      auto mvp=camera.compose(world);
      double pad=billboard(s)?wind.at(vc).expand(view,model,wave.data()):
                 simpleWind(s)?Wind::padding(wave.data()):0.;
      assert(!deformed || Wind::boundedPhase(*b,model,wave.data(),pad));
      pads.push_back(pad);
      instances.push_back(mvp);
      const auto rel=mvp.classify(*b,z,pad);
      assert((rel==Transform::Clip::Outside)==mvp.outside(*b,z,pad));
      if (rel==Transform::Clip::Outside) continue;
      whole=false;
      auto tree=deformed ? nullptr : ib.hierarchy(*range,vb);
      if (rel==Transform::Clip::Inside) assert(!tree || !tree->outside(mvp,z));
      if (rel!=Transform::Clip::Straddle || !tree || !tree->outside(mvp,z)) hidden=false;
    }
    auto& out=stats[vs.substr(3,8)];
    out.seen.add(n*count);
    if (!whole && vs=="vs.eac4ef0e3d9c5ac08bd55608bdfaf880" &&
        count<=14400 && instances[0].seedCandidate(*b)) {
      seed.add(count);
      if (hidden) seedRemoved.add(count);
      // The first 19 geometric candidates match the recorded depth prefix.
      // Later chunk/state boundaries cannot be reconstructed from this CSV.
      constexpr unsigned recorded[]={2700,5550,1671,1479,14046,2790,6477,7608,6324,2157,
                                     8679,2790,1974,2229,6291,13383,111,435,1194};
      if (seed.draws<=std::size(recorded)) {
        assert(count==recorded[seed.draws-1]);
        prefix.add(count);
        if (hidden) prefixRemoved.add(count);
      }
    }
    if (!hidden) continue;
    for (unsigned j=0;j<n;++j)
      verify(ib,vb,first,count,stride,load<Matrix>(cb.at(11),64*j),view,proj,pads[j],z,
             deformed ? &auxiliary.at(vc) : nullptr,wave.data());
    checked.add(n*count);
    if (whole) out.box.add(n*count);
    else out.tree.add(n*count);
    bool sectors=s==Shape::Cascade || s==Shape::CascadeInstances;
    if (whole && (sectors || s==Shape::Camera || s==Shape::CameraInstances)) continue;
    unsigned saved=sectors ? residual(ib,vb,vc,first,count,instances,z) : n*count;
    if (saved) {
      added.add(saved);
      out.extra.add(saved);
    }
  }
  std::cout<<"depthClip="<<z<<" shader tested AABB BVH additional-after-sectors\n";
  for (auto& [name,c]:stats)
    std::cout<<name<<' '<<c.seen<<' '<<c.box<<' '<<c.tree<<' '<<c.extra<<'\n';
  std::cout<<"seed candidates "<<seed<<" removed "<<seedRemoved<<" prefix "<<prefix
           <<" removed "<<prefixRemoved<<" additional "<<added<<" verified "<<checked
           <<" triangles "<<checked.indices/3<<" false positives 0\n";
  assert(row>3498 && stats.size()==17 && prefix.indices==87888);
  assert(seed.draws==24 && seed.indices==121068 && seedRemoved.draws==6 && seedRemoved.indices==33150);
  assert(prefixRemoved.draws==3 && prefixRemoved.indices==16806);
  assert(added.draws==(z?163u:159u) && added.indices==(z?897792u:894192u));
  assert(checked.draws==(z?895u:891u) && checked.indices==(z?2711493u:2707893u));
}
int main(int argc,char** argv) {
  synthetic();
  if (argc==2) for (bool z:{false,true}) replay(argv[1],z);
}
