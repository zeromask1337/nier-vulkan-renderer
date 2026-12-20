// Measure index reuse and exact input equivalence on captured instanced trees.
// Only aggregate counts leave the replay. Geometry is never written to disk.
#include "renderdoc_replay.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <map>
#include <array>
#include <stdexcept>
#include <vector>
#include <string>

REPLAY_PROGRAM_MARKER()
namespace {
using std::string;
using std::vector;
using Fields = vector<uint32_t>;

void check(bool b, const char* message) {
    if (!b) throw std::runtime_error(message);
}
uint32_t misses(const Fields& ids, unsigned size) {
    Fields cache(size,UINT32_MAX);
    unsigned n=0;
    for(auto i:ids) if(std::find(cache.begin(),cache.end(),i)==cache.end())
        cache[n++%size]=i;
    return n;
}
struct Projection {
    Fields ids;
    std::map<string,uint32_t> equivalence;
    void append(const string& key) {
        ids.push_back(equivalence.emplace(key,uint32_t(equivalence.size())).first->second);
    }
    void report() const {
        std::cout << ',' << equivalence.size() << ',' << misses(ids,32);
    }
};
void read(IReplayController* r, unsigned e, unsigned n, unsigned start, unsigned base) {
    check(n && n<=1000000 && base<=1000000,"unexpected draw bounds");
    r->SetFrameEvent(e,true);
    auto p = r->GetVulkanPipelineState();
    const auto& ib=p->inputAssembly.indexBuffer;
    auto stride=ib.byteStride;
    check(stride==2 || stride==4,"index type");
    auto data=r->GetBufferData(ib.resourceId,ib.byteOffset+uint64_t(start)*stride,n*stride);
    check(data.size()==n*stride,"missing indices");
    Fields idx(n);
    for(unsigned i=0;i<n;++i) {
        memcpy(&idx[i],data.data()+stride*i,stride);
        check(idx[i]<1000000,"index out of range");
        idx[i]+=base;
    }
    auto lo=*std::min_element(idx.begin(),idx.end());
    auto hi=*std::max_element(idx.begin(),idx.end());
    auto stream=[&](unsigned slot,unsigned expected) {
        const auto& streams=p->vertexInput.vertexBuffers;
        check(slot<streams.size(),"unbound stream");
        auto vb=streams[slot];
        check(vb.byteStride==expected,"vertex stride");
        unsigned size=expected*(hi-lo+1);
        auto b=r->GetBufferData(vb.resourceId,vb.byteOffset+uint64_t(lo)*expected,size);
        check(b.size()==size,"short vertex read");
        return b;
    };
    auto vertex=stream(0,28);
    auto basis=stream(1,16);
    Projection pos,depth,alpha,lit,full;
    unsigned stationary=0,flat=0;
    for(auto i:idx) {
        const char* a=reinterpret_cast<const char*>(vertex.data()+28*(i-lo));
        const char* b=reinterpret_cast<const char*>(basis.data()+16*(i-lo));
        string xyz(a,12);
        pos.append(xyz);
        string wind=xyz+string(a+24,2)+string(b,6);
        depth.append(wind);
        alpha.append(wind+string(a+16,4));
        lit.append(wind+string(a+12,12));
        full.append(string(a,28)+string(b,16));
        stationary+=a[24]==0;
        flat+=a[25]==0;
    }
    std::map<std::array<uint32_t,3>,unsigned> triangles;
    unsigned duplicate=0,pairs=0,reverse=0,both=0;
    for(unsigned j=0;j+2<n;j+=3) {
        auto tri=std::array<uint32_t,3>{depth.ids[j],depth.ids[j+1],depth.ids[j+2]};
        auto low=std::min_element(tri.begin(),tri.end());
        std::rotate(tri.begin(),low,tri.end());
        duplicate+=triangles[tri]++>0;
        std::swap(tri[1],tri[2]);
        pairs+=triangles[tri]>0;
        if(j>=3 && tri[0]==depth.ids[j-3] && tri[1]==depth.ids[j-2] && tri[2]==depth.ids[j-1])reverse++;
    }
    for(auto& row:triangles) {
        auto key=row.first;
        std::swap(key[1],key[2]);
        both+=row.second && triangles[key];
    }
    std::cout<<e<<','<<n<<','<<lo<<','<<hi<<','<<misses(idx,32);
    for(auto test:{&pos,&depth,&alpha,&lit,&full})test->report();
    std::cout<<','<<stationary<<','<<flat<<','<<duplicate<<','<<pairs<<','<<reverse<<','<<both<<','<<int(p->rasterizer.cullMode)<<','<<int(p->depthStencil.depthFunction)<<'\n'<<std::flush;
}
} // namespace
int main(int argc,char** argv){
    if(argc<6 || (argc-2)%4)return 1;
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto file=RENDERDOC_OpenCaptureFile();
    auto status=file->OpenFile(argv[1],"rdc",nullptr);
    IReplayController* r=nullptr;
    if(status.OK())rdctie(status,r)=file->OpenCapture(ReplayOptions(),nullptr);
    file->Shutdown();
    int result=2;
    if(status.OK()) {
        try {
            std::cout<<"event,count,lo,hi,fifo32,pos,missPos,depth,missDepth,alpha,missAlpha,lit,missLit,full,missFull,windZero,phaseZero,duplicates,reversed,adjacent,paired,cull,depthFunc\n";
            auto val=[&](int i){return unsigned(std::stoul(argv[i]));};
            for(int i=2;i<argc;i+=4)read(r,val(i),val(i+1),val(i+2),val(i+3));
            result=0;
        }catch(const std::exception& e){std::cerr<<e.what()<<'\n';}
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return result;
}
