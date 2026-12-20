// Compare the complete 2048x2048 shadow atlas from both streams in one
// capture. Require a fully matched replay, a negative, and a restored control.
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <vector>
#include <dlfcn.h>
#include <vulkan/vulkan.h>
#include "renderdoc_replay.h"
#include "material.hpp"
REPLAY_PROGRAM_MARKER()
using namespace nvr;
using std::cerr;
using std::cout;
using E=ActionDescription;
using F=ActionFlags;
static void check(bool ok, const char* message) {
    if(!ok) throw std::runtime_error(message);
}
struct Entry {
    VkDrawIndexedIndirectCommand cmd;
    uint32_t mask;
};
struct List {
    uint32_t event = 0;
    ResourceId depth;
    std::vector<Entry> list;
    unsigned split=0, full=0, outside=0, extra=0;
    void collect(const rdcarray<E>& actions, unsigned tag=0) {
        for(const auto& a:actions) {
            if(a.eventId>event) continue;
            unsigned type=tag;
            auto name=a.customName.c_str();
            if(std::strstr(name,"NVR reference original draw")) type=2|4;
            if(std::strstr(name,"NVR selected cluster")) type=1|4;
            if(std::strstr(name,"NVR test rejected draw")) type=2|4;
            if(std::strstr(name,"NVR test rejected draw group")) type=1|2|4;
            if((a.flags&F::Drawcall) && (a.flags&F::Indexed) && !(a.flags&F::Indirect)) {
                if(type) check(a.depthOut==depth,"wrong shadow target");
                if(type==7) ++outside;
                if(type==5) ++split;
                if(type==6) ++full;
                list.push_back({{a.numIndices,a.numInstances,a.indexOffset,a.baseVertex,a.instanceOffset},type});
            }
            collect(a.children,type);
        }
    }
};

static int run(IReplayController* r,const char* lib) {
    List l;
    for(const auto& t:r->GetTextures()) {
        if(t.width!=2048 || t.height!=2048 || t.msSamp!=1 || t.format.Name()!="D32") continue;
        for(auto& use:r->GetUsage(t.resourceId)) {
            if(use.usage!=ResourceUsage::DepthStencilTarget) continue;
            check(!l.event || l.depth==t.resourceId,"ambiguous atlas");
            l.event=std::max(l.event,use.eventId);
            l.depth=t.resourceId;
        }
    }
    check(l.event,"shadow pass unavailable");
    l.collect(r->GetRootActions());
    cerr<<"Draws "<<l.list.size()<<" reference "<<l.full<<" visible "<<l.split<<" outside "<<l.outside<<'\n';
    check(l.full && l.split && l.outside,"empty or missing dual replay markers");
    r->SetFrameEvent(l.event,true);
    auto h=dlopen(lib,RTLD_NOW|RTLD_LOCAL);
    check(h,"no replay layer");
    auto change=reinterpret_cast<int(*)(unsigned,const Entry*,unsigned,unsigned*,unsigned*)>(dlsym(h,"nvrSectors"));
    check(change,"wrong replay layer ABI");
    bytebuf reference;
    cout<<"event,variant,stream,skipped,original_including_culled,selected,rejected_groups,bytes,changed_bytes,sha256\n";
    auto sample=[&](unsigned mode,const char* name) {
        change(mode,l.list.data(),l.list.size(),nullptr,nullptr);
        r->SetFrameEvent(l.event,true);
        unsigned seen=0,mismatch=0;
        auto skipped=change(0,nullptr,0,&seen,&mismatch);
        auto count=std::count_if(l.list.begin(),l.list.end(),[&](auto x){ return x.mask & mode; });
        cerr<<name<<" seen "<<seen<<" skipped "<<skipped<<"/"<<count<<" mismatch "<<mismatch<<"\n";
        check(seen==l.list.size() && skipped==count && !mismatch,"replay stream mismatch");
        auto bytes=r->GetTextureData(l.depth,{0,0,0});
        check(bytes.size()==2048*2048*4,"atlas length");
        if(reference.empty()) reference=bytes;
        size_t diff=0;
        if(std::memcmp(bytes.data(),reference.data(),bytes.size()))
            for(size_t p=0;p<bytes.size();++p) diff+=bytes[p]!=reference[p];
        cout<<l.event<<','<<name<<','<<seen<<','<<skipped<<','<<l.full<<','<<l.split<<','<<l.outside<<','
            <<bytes.size()<<','<<diff<<','<<digest(bytes.data(),bytes.size()).data()<<'\n';
        cout.flush();
        return diff;
    };
    sample(1,"reference");
    auto diff=sample(2,"clustered");
    check(sample(4,"negative")>0,"negative control insensitive");
    check(!sample(1,"restored"),"unstable reference replay");
    dlclose(h);
    return diff ? 3 : 0;
}

int main(int argc,char** argv) {
    if(argc!=3) return 1;
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController *r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    int status=2;
    if(result.OK()) {
        try { status=run(r,argv[2]); }
        catch(const std::exception& e) { cerr<<e.what()<<'\n'; }
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return status;
}
