// Compare all R32 and depth samples and the shadow atlas in a single frame
// containing paired draws. The replay layer validates every direct indexed draw.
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
struct Targets {
    ResourceId depth, color;
    uint32_t event=0;
    bool shadow=false;
    unsigned both=0;
    std::vector<Entry> list;
    std::vector<VkDrawIndexedIndirectCommand> normal, packed;

    void collect(const rdcarray<E>& actions,unsigned tag=0) {
        for(const auto& a:actions) {
            if(a.eventId>event) continue;
            unsigned type=tag;
            auto name=a.customName.c_str();
            if(std::strstr(name,"NVR reference positions")) type=2|4;
            if(std::strstr(name,"NVR packed positions")) type=1|4;
            if((a.flags&F::Drawcall) && (a.flags&F::Indexed) && !(a.flags&F::Indirect)) {
                if(type && a.depthOut!=depth) {
                    check(shadow,"unexpected position target");
                    type=0;
                }
                VkDrawIndexedIndirectCommand draw{a.numIndices,a.numInstances,a.indexOffset,
                    a.baseVertex,a.instanceOffset};
                if(type==6) normal.push_back(draw);
                if(type==5) packed.push_back(draw);
                if(type && !shadow) check(a.outputs[0]==color,"wrong color target");
                list.push_back({draw,type});
            }
            collect(a.children,type);
        }
    }

    void findDepth(const rdcarray<E>& actions) {
        for(const auto& a:actions) {
            if(a.eventId==event) depth=a.depthOut;
            findDepth(a.children);
        }
    }
};

static int compare(IReplayController* r,void* h,bool shadow) {
    Targets b;
    b.shadow=shadow;
    for(const auto& t:r->GetTextures()) {
        auto slot=shadow ? ResourceUsage::DepthStencilTarget : ResourceUsage::ColorTarget;
        if(shadow) {
            if(t.width!=2048 || t.height!=2048 || t.msSamp!=1 || t.format.Name()!="D32") continue;
        } else if(t.width!=2560 || t.height!=1440 || t.msSamp!=8 || t.format.Name()!="R32_FLOAT") continue;
        for(auto& use:r->GetUsage(t.resourceId)) {
            if(use.usage!=slot) continue;
            auto& target=shadow ? b.depth : b.color;
            check(!b.event || target==t.resourceId,"ambiguous attachment");
            b.event=std::max(b.event,use.eventId);
            target=t.resourceId;
        }
    }
    check(b.event,"pass unavailable");
    if(!shadow) b.findDepth(r->GetRootActions());
    check(b.depth!=ResourceId(),"missing depth");
    b.collect(r->GetRootActions());
    check(!b.normal.empty() && b.normal.size()==b.packed.size(),"unpaired position streams");
    check(!std::memcmp(b.normal.data(),b.packed.data(),b.normal.size()*sizeof(b.normal.front())),
        "draw commands disagree");
    r->SetFrameEvent(b.event,true);
    auto change=reinterpret_cast<int(*)(unsigned,const Entry*,unsigned,unsigned*,unsigned*)>(dlsym(h,"nvrSectors"));
    check(change,"wrong replay layer ABI");
    std::vector<bytebuf> reference(shadow ? 1 : 16);
    auto sample=[&](unsigned mode,const char* name) {
        change(mode,b.list.data(),b.list.size(),nullptr,nullptr);
        r->SetFrameEvent(b.event,true);
        unsigned seen=0,mismatch=0;
        auto skipped=change(0,nullptr,0,&seen,&mismatch);
        auto count=std::count_if(b.list.begin(),b.list.end(),[&](auto x){ return x.mask & mode; });
        cerr<<b.event<<" "<<name<<" seen "<<seen<<" skipped "<<skipped<<"/"<<count<<" mismatch "<<mismatch<<"\n";
        check(seen==b.list.size() && skipped==count && !mismatch,"replay stream mismatch");
        size_t delta=0;
        for(uint32_t i=0;i<reference.size();i++) {
            bool ds=shadow || i>=8;
            auto bytes=r->GetTextureData(ds ? b.depth : b.color,{0,0,i%8});
            auto& baseline=reference[i];
            check(shadow ? bytes.size()==2048*2048*4 : bytes.size()>=2560*1440*4,"bad attachment");
            if(baseline.empty()) baseline=bytes;
            check(bytes.size()==baseline.size(),"changed readback size");
            size_t diff=0;
            if(std::memcmp(bytes.data(),baseline.data(),bytes.size()))
                for(size_t p=0;p<bytes.size();++p) diff+=baseline[p]!=bytes[p];
            cout<<b.event<<','<<name<<','<<(shadow?"D32":ds?"D24S8":"R32")<<','<<i%8
                <<','<<seen<<','<<skipped<<','<<b.normal.size()<<','<<bytes.size()<<','<<diff
                <<','<<digest(bytes.data(),bytes.size()).data()<<'\n';
            delta+=diff;
            if(mode==4) break;
        }
        cout.flush();
        return delta;
    };
    sample(1,"reference");
    auto diff=sample(2,"packed");
    check(sample(4,"negative")>0,"negative control insensitive");
    check(!sample(1,"restored"),"unstable reference replay");
    return diff ? 3 : 0;
}

static int run(IReplayController* r,const char* lib) {
    auto h=dlopen(lib,RTLD_NOW|RTLD_LOCAL);
    check(h,"no replay layer");
    cout<<"event,variant,target,sample,stream,skipped,paired,bytes,changed_bytes,sha256\n";
    int ret=compare(r,h,false);
    ret|=compare(r,h,true);
    dlclose(h);
    return ret;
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
