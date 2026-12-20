// Compare several candidate render graphs with a capture of one frame.
// Use a private test manifest and the indicated Vulkan replay layer.
#include <dlfcn.h>
#include <stdexcept>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <iostream>
#include <algorithm>
#include <vector>
#include <fstream>
#include <string>
#include <map>
#include <array>
#include "renderdoc_replay.h"
REPLAY_PROGRAM_MARKER()
using std::cerr;
using std::cout;
static void check(bool ok, const char* msg) { if (!ok) throw std::runtime_error(msg); }
static bool report(unsigned mode,const bytebuf& ref,const bytebuf& cand) {
    check(ref.size()==cand.size() && ref.size()==2560*1440*4,"size");
    uint64_t diff=0,large=0,noticeable=0,severe=0,maxabs=0,maxdelta=0,sum=0,sq=0;
    uint64_t hist[256]{};
    for(size_t p=0;p<ref.size();p+=4) {
        uint64_t worst=0;
        for(unsigned i=0;i<3;i++) {
            uint64_t x=std::abs(int(ref[p+i])-int(cand[p+i]));
            sum+=x;
            sq+=x*x;
            worst=std::max(worst,x);
            maxabs=std::max(maxabs,uint64_t(ref[p+i]));
        }
        hist[worst]++;
        diff+=worst>0;
        large+=worst>2;
        noticeable+=worst>8;
        severe+=worst>32;
        maxdelta=std::max(maxdelta,worst);
    }
    const double n=ref.size()/4;
    auto q=[&](double v){uint64_t t=0;for(unsigned i=0;i<256;i++){t+=hist[i];if(t>n*v)return i;}return 255u;};
    cout<<mode<<','<<ref.size()/4<<','<<diff<<','<<large<<','<<noticeable<<','<<severe<<','<<q(.95)<<','<<q(.99)<<','<<q(.999)<<','<<maxdelta<<','<<sum/(n*3)<<','<<std::sqrt(sq/(n*3))<<','<<(sq?10*std::log10(255*255*n*3/sq):999)<<','<<maxabs<<'\n';
    cout.flush();return diff!=0;
}
static int run(IReplayController* r,int argc,char** argv) {
    auto output=unsigned(std::stoul(argv[2]));
    auto fetch=[&](){
        r->SetFrameEvent(output,true);
        const auto& targets=r->GetVulkanPipelineState()->currentPass.framebuffer.attachments;
        check(!targets.empty(),"missing present");
        auto present=targets[0].resource;
        return r->GetTextureData(present,{0,0,0});
    };
    auto ref=fetch();
    cout<<"variant,pixels,different,over2,over8,over32,p95,p99,p999,max,mae,rmse,psnr,range\n";
    check(argc==4,"expected frame path, present event, replay layer");
    auto lib=dlopen(argv[3],RTLD_NOW | RTLD_NOLOAD);
    check(lib,"missing private replay layer");
    struct Close { void* handle; ~Close(){ dlclose(handle); } } close{lib};
    auto select=reinterpret_cast<int(*)(uint32_t)>(dlsym(lib,"nvrReplayGroup"));
    check(select,"missing test entry");
    int n=select(0);
    check(n>0,"manifest failed");
    bool active=false;
    for(int i=1;i<=n;++i){
        check(select(unsigned(i))==n,"replay activation failed");
        auto candidate=fetch();
        check(select(0)==n,"unverified frame");
        active|=report(unsigned(i),ref,candidate);
    }
    auto after=fetch();
    bool changed=report(0,ref,after);
    check(!changed && !std::memcmp(ref.data(),after.data(),ref.size()),"unstable replay");
    check(active,"no output changes in any candidate");
    return 0;
}
int main(int argc,char** argv) {
    if(argc!=4) return 1;
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController* r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    int rc=2;
    if(result.OK()) {
        try{rc=run(r,argc,argv);}
        catch(const std::exception& e){std::cerr<<e.what()<<'\n';}
        r->Shutdown();
    }else cerr<<"RenderDoc error "<<unsigned(result.code)<<'\n';
    RENDERDOC_ShutdownReplay();
    return rc;
}
