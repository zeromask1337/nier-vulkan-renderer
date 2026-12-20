// Compare per-sample HDR output of the captured sparse-draw path with
// the same command stream replayed using six full-screen rectangles.
#include <cstdint>
#include <cstring>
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
static void check(bool ok, const char* m){if(!ok)throw std::runtime_error(m);}
static int run(IReplayController* r, char** arg) {
    auto handle=dlopen(arg[2],RTLD_NOW|RTLD_LOCAL);
    check(handle,"test layer unavailable");
    auto change=reinterpret_cast<int(*)(int,const VkRect2D*)>(dlsym(handle,"nvrSetClip"));
    check(change,"test layer ABI mismatch");
    VkRect2D windows[6]{};
    for(unsigned i=0;i<7;i++){
        unsigned ev=std::stoul(arg[3+i]);
        r->SetFrameEvent(ev,true);
        const auto& v=r->GetVulkanPipelineState()->viewportScissor.viewportScissors;
        check(v.size()==1,"unexpected viewport count");
        auto s=v[0].scissor;
        cerr<<"event "<<ev<<" "<<s.x<<","<<s.y<<" "<<s.width<<"x"<<s.height<<'\n';
        if(i==6){
            check(s.x==0 && s.y==0 && s.width==2560 && s.height==1440,"leaked scissor");
        }else{
            check(s.x>=0 && s.y>=0 && s.width>1 && s.height>1 && s.width*s.height<2560*1440,"missing scissor");
            windows[i]={{s.x,s.y},{uint32_t(s.width),uint32_t(s.height)}};
        }
    }
    const unsigned scene=std::stoul(arg[10]);
    r->SetFrameEvent(scene,true);
    const auto& fb=r->GetVulkanPipelineState()->currentPass.framebuffer;
    check(!fb.attachments.empty(),"missing attachments");
    auto color=fb.attachments[0].resource;
    TextureDescription desc{};
    for(auto& t:r->GetTextures())if(t.resourceId==color)desc=t;
    check(desc.width==2560 && desc.height==1440 && desc.msSamp>=1 && desc.msSamp<=8,"unexpected scene");
    unsigned samples=desc.msSamp;
    std::vector<bytebuf> base;
    cout<<"variant,sample,bytes,changed,sha256\n";
    auto frames=[&](int m,const char* variant,bool init,unsigned n){
        uint64_t diff=0;
        change(m,windows);
        r->SetFrameEvent(scene,true);
        int applied=change(0,nullptr);
        cerr<<variant<<" "<<applied<<" edits\n";
        check(m==0 || applied>=6,"inactive replay edits");
        for(unsigned i=0;i<n;i++){
            auto b=r->GetTextureData(color,Subresource(0,0,i));
            check(b.size()==2560*1440*4,"short color sample");
            if(init)base.push_back(b);
            uint64_t d=0;
            if(memcmp(b.data(),base[i].data(),b.size()))
                for(size_t j=0;j<b.size();j++)d+=b[j]!=base[i][j];
            cout<<variant<<','<<i<<','<<b.size()<<','<<d<<','<<digest(b.data(),b.size()).data()<<'\n';
            cout.flush();
            diff+=d;
        }
        return diff;
    };
    frames(0,"bounded",true,samples);
    auto changed=frames(1,"fullscreen",false,samples);
    check(frames(2,"empty",false,1)>0,"sensitivity check failed");
    check(!frames(0,"restored",false,samples),"unstable baseline");
    dlclose(handle);
    return changed?3:0;
}
int main(int argc,char** argv) {
    if(argc!=11) return 1;
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController* r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    int rc=2;
    if(result.OK()) {
        try{rc=run(r,argv);}
        catch(const std::exception& e){std::cerr<<e.what()<<'\n';}
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return rc;
}
