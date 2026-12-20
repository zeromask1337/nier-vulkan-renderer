// Run on a private RenderDoc 1.46 reference capture. Only counts and digests leave memory.
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <filesystem>
#include <stdexcept>
#include <vector>
#include "renderdoc_replay.h"
#include "material.hpp"
#include <dlfcn.h>
#include <vulkan/vulkan.h>
REPLAY_PROGRAM_MARKER()
using namespace nvr;
using std::cerr;
using std::cout;
using std::string;
static void check(bool ok, const char* msg) { if (!ok) throw std::runtime_error(msg); }
static unsigned width=2560,height=1440,samples=8;

static const ActionDescription* drawAt(const rdcarray<ActionDescription>& actions, uint32_t event) {
    for (auto& action:actions) {
        if (action.eventId==event) return &action;
        if (auto* sub=drawAt(action.children,event)) return sub;
    }
    return nullptr;
}

struct Pass {
    uint32_t event=0;
    ResourceId color,depth;
    unsigned draws=0;
};
static Pass findPass(IReplayController* r) {
    Pass pass;
    for (auto& t:r->GetTextures()) {
        if (t.width!=width || t.height!=height || t.msSamp!=samples || t.format.Name()!="R32_FLOAT") continue;
        for (auto& use:r->GetUsage(t.resourceId)) {
            if (use.usage!=ResourceUsage::ColorTarget) continue;
            auto* action=drawAt(r->GetRootActions(),use.eventId);
            if (!action || !(action->flags & ActionFlags::Drawcall) || action->depthOut==ResourceId()) continue;
            check(!pass.event || (pass.color==t.resourceId && pass.depth==action->depthOut),"ambiguous depth attachments");
            pass={use.eventId,t.resourceId,action->depthOut,pass.draws+1};
        }
    }
    check(pass.draws>20,"no valid depth pass");
    cerr<<"Depth pass has "<<pass.draws<<" draws, ends at "<<pass.event<<'\n';
    r->SetFrameEvent(pass.event,true);
    return pass;
}
using Draw = VkDrawIndexedIndirectCommand;
static int run(IReplayController* r,const char* lib,const char* path) {
    auto pass=findPass(r);
    auto handle=dlopen(lib,RTLD_NOW|RTLD_LOCAL);
    check(handle,"test layer unavailable");
    auto change=reinterpret_cast<int(*)(unsigned,const Draw*,unsigned)>(dlsym(handle,"nvrReplaySeed"));
    check(change,"test layer ABI mismatch");
    std::ifstream records(path);
    std::vector<Draw> list;
    for(Draw d{};records>>d.indexCount>>d.instanceCount>>d.firstIndex>>d.vertexOffset>>d.firstInstance;)
        list.push_back(d);
    check(records.eof() && !list.empty(),"invalid draw list");
    change(0,list.data(),list.size());
    std::array<bytebuf,16> reference;
    cout<<"event,draws,variant,attachment,sample,bytes,changed_bytes,sha256\n";
    auto sample=[&](const char* variant, bool first, bool both) {
        uint64_t changed=0;
        r->SetFrameEvent(pass.event,true);
        for(unsigned i=0;i<(both?2*samples:1);i++) {
            auto bytes=r->GetTextureData(i<samples?pass.color:pass.depth,Subresource(0,0,i%samples));
            check(bytes.size()>=size_t(width)*height*4,"short attachment");
            auto& base=reference[i];
            if (first) base=bytes;
            check(base.size()==bytes.size(),"changed attachment size");
            size_t diff=0;
            if(memcmp(base.data(),bytes.data(),bytes.size()))
                for(size_t j=0;j<bytes.size();++j) diff+=base[j]!=bytes[j];
            cout<<pass.event<<','<<pass.draws<<','<<variant<<','<<(i<samples?"color":"depthStencil")<<','
                <<i%samples<<','<<bytes.size()<<','<<diff<<','<<digest(bytes.data(),bytes.size()).data()<<'\n';
            changed+=diff;
        }
        cout.flush();
        cerr<<variant<<" changed "<<changed<<" bytes\n";
        return changed;
    };
    sample("seeded",true,true);
    change(2,nullptr,0);
    check(sample("negative",false,false)>0,"negative control had no effect");
    check(change(1,nullptr,0)>int(list.size()),"missing replay interception");
    auto changed=sample("unseeded",false,true);
    auto seen=change(0,nullptr,0);
    cerr<<"Skipped "<<seen<<"/"<<list.size()<<" early draws\n";
    check(seen==int(list.size()),"missing depth draws");
    if(samples==1) {
        change(3,nullptr,0);
        auto delta=sample("unaligned",false,true);
        auto edits=change(0,nullptr,0);
        cerr<<"Viewport edits "<<edits<<", changed bytes "<<delta<<'\n';
        check(edits==int(list.size()),"did not exercise jitter");
    }
    check(!sample("restored",false,true),"unstable reference replay");
    dlclose(handle);
    return changed ? 3 : 0;
}
int main(int argc,char** argv) {
    if(argc!=4 && argc!=6) return 1;
    if(argc==6) {
        width=std::stoul(argv[4]);height=std::stoul(argv[5]);samples=1;
        if(!width || !height || width>2560 || height>1440) return 1;
    }
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController *r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    int status=2;
    if(result.OK()) {
        try { status=run(r,argv[2],argv[3]); }
        catch(const std::exception& e) { cerr<<e.what()<<'\n'; }
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return status;
}
