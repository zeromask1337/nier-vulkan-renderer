// Verify both sparse resolves and all HDR samples after their consumers.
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
static int run(IReplayController* r,int argc,char** arg) {
    // The historical captures use partial resolves. For the strict default
    // restore both full resolves before comparing skin and filter scissors.
    const bool full=!std::strcmp(arg[argc-1],"--full-resolve");
    if(full && --argc<13)return 1;
    auto handle=dlopen(arg[2],RTLD_NOW|RTLD_LOCAL);
    check(handle,"test layer unavailable");
    auto change=reinterpret_cast<int(*)(int,unsigned,const VkRect2D*,int*)>(dlsym(handle,"nvrSetArea"));
    check(change,"test layer ABI mismatch");
    std::vector<unsigned> ev;
    for(int k=3;k<argc;++k)ev.push_back(std::stoul(arg[k]));
    const unsigned actors=ev.size()-9;
    const unsigned total=actors+6;
    std::vector<VkRect2D> windows;
    ResourceId mask,hdr;
    for(unsigned i=0;i<total+2;++i){
        r->SetFrameEvent(ev[i],true);
        const auto* vk=r->GetVulkanPipelineState();
        const auto& v=vk->viewportScissor.viewportScissors;
        check(v.size()==1,"unexpected viewport count");
        auto s=v[0].scissor;
        const auto& fb=vk->currentPass.framebuffer;
        check(!fb.attachments.empty(),"missing attachments");
        auto color=fb.attachments[0].resource;
        if(!i)mask=color;
        if(i<actors || i==actors+2 || i==actors+5)check(mask==color,"mask identity changed");
        if(i>=total){
            if(i==total)hdr=color;
            check(color==hdr && s.x==0 && s.y==0 && s.width==2560 && s.height==1440,"leaked state");
        }else{
            check(s.x>=0 && s.y>=0 && s.width>1 && s.height>1 && s.width*s.height<2560*1440,"missing scissor");
            windows.push_back({{s.x,s.y},{uint32_t(s.width),uint32_t(s.height)}});
        }
    }
    VkRect2D bounds{};
    auto collect=[&](VkRect2D b){
        if(!bounds.extent.width){bounds=b;return;}
        int right=std::max(bounds.offset.x+int(bounds.extent.width),b.offset.x+int(b.extent.width));
        int bottom=std::max(bounds.offset.y+int(bounds.extent.height),b.offset.y+int(b.extent.height));
        bounds.offset.x=std::min(bounds.offset.x,b.offset.x);
        bounds.offset.y=std::min(bounds.offset.y,b.offset.y);
        bounds.extent={unsigned(right-bounds.offset.x),unsigned(bottom-bounds.offset.y)};
    };
    for(unsigned i=0;i<actors;++i)collect(windows[i]);
    windows.push_back(bounds);
    collect(windows[actors+2]);
    collect(windows[actors+5]);
    windows.push_back(bounds);
    std::vector<unsigned> res;
    for(const auto& u:r->GetUsage(mask))if(u.usage==ResourceUsage::ResolveSrc && u.eventId>=ev[0] && u.eventId<ev[total])
        res.push_back(u.eventId);
    check(res.size()==2 && res[0]<ev[actors] && res[1]>ev[total-1],"not a two-resolve frame");
    ResourceId dest;
    for(const auto& t:r->GetTextures()){
        if(t.width!=2560 || t.height!=1440 || t.msSamp!=1)continue;
        int n=0;
        for(const auto& u:r->GetUsage(t.resourceId))if(u.usage==ResourceUsage::ResolveDst &&
            (u.eventId==res[0] || u.eventId==res[1]))++n;
        if(n==2){check(dest==ResourceId(),"multiple outputs");dest=t.resourceId;}
    }
    check(dest!=ResourceId(),"missing resolved mask");
    r->SetFrameEvent(ev.back(),true);
    const auto& finalFb=r->GetVulkanPipelineState()->currentPass.framebuffer;
    check(!finalFb.attachments.empty(),"missing present target");
    const auto screen=finalFb.attachments[0].resource;
    bool exact=true;
    cout<<"variant,image,sample,bytes,changed,resolves,scissors,sha256,pixels,max_code_delta,outside\n";
    for(unsigned stage=0;stage<4;++stage){
        const unsigned n=stage==2?8:1;
        const unsigned point=stage==0?ev[actors]:stage==1?ev[total]:stage==2?ev[total+1]:ev.back();
        const auto texture=stage==2?hdr:stage==3?screen:dest;
        const char* names[]={"initial","filtered","scene","display"};
        std::vector<bytebuf> reference,wide;
        auto get=[&](int m,const char* variant,bool init){
            int edits=0;
            check(change(m,windows.size(),windows.data(),&edits)>=0,"bad reference state");
            r->SetFrameEvent(point,true);
            int modified=change(0,0,nullptr,&edits);
            cerr<<variant<<" "<<names[stage]<<" edits "<<modified<<"/"<<edits<<'\n';
            if(m)check(modified==(stage?2:1),"inactive resolve edits");
            if(m==2 || m==4)check(edits>0,"inactive scissor edits");
            uint64_t changed=0;
            for(unsigned i=0;i<n;++i) {
                auto pixels=r->GetTextureData(texture,Subresource(0,0,i));
                check(pixels.size()==2560*1440*4,"short sample");
                if(init)reference.push_back(pixels);
                uint64_t d=0;
                if(memcmp(pixels.data(),reference[i].data(),pixels.size()))
                    for(size_t j=0;j<pixels.size();++j)d+=pixels[j]!=reference[i][j];
                uint64_t count=0,outside=0;
                unsigned worst=0;
                if(m==1)wide.push_back(pixels);
                if (m==4)check(!memcmp(wide.at(i).data(),pixels.data(),pixels.size()),"skin scissor mismatch");
                if(d)for(size_t j=0;j<pixels.size();j+=4) {
                    uint32_t a,b;
                    std::memcpy(&a,reference[i].data()+j,4);
                    std::memcpy(&b,pixels.data()+j,4);
                    if (a==b)continue;
                    ++count;
                    auto area=windows[windows.size()-2+(stage?1:0)];
                    int x=(j/4)%2560,y=j/(4*2560);
                    if(unsigned(x-area.offset.x)>=area.extent.width || unsigned(y-area.offset.y)>=area.extent.height)
                        ++outside;
                    for(unsigned c=0;c<(stage==3?4u:3u);++c) {
                        auto mask=stage==3?255u:(c==2?1023u:2047u);
                        unsigned left=a&mask,right=b&mask;
                        worst=std::max(worst,std::max(left,right)-std::min(left,right));
                        a>>=stage==3?8:11;
                        b>>=stage==3?8:11;
                    }
                }
                if(stage<2 && m==1)check(!outside,"resolve differences outside scissor");
                cout<<variant<<','<<names[stage]<<','<<i<<','<<pixels.size()<<','<<d<<','<<modified<<','<<edits<<','
                    <<digest(pixels.data(),pixels.size()).data()<<','<<count<<','<<worst<<','<<outside<<'\n';
                changed+=d;
            }
            cout.flush();
            return changed;
        };
        if(full) {
            get(1,"fullResolve",true);
        }else{
            get(0,"bounded",true);
            if(get(1,"wideResolve",false))exact=false;
        }
        get(4,"wideSkin",false);
        // The preexisting six filter scissors discard unconsumed blur tails.
        // Compare their complete image separately from the downstream result.
        auto older=get(2,"wideAll",false);
        if(stage!=1 && older)exact=false;
        if(stage<2)check(get(3,"collapsed",false)>0,"no effect in this scene");
        check(!get(full?1:0,"restored",false),"unstable baseline");
    }
    dlclose(handle);
    return exact?0:3;
}
int main(int argc,char** argv) {
    if(argc<13 || argc>92) return 1;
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
    }
    RENDERDOC_ShutdownReplay();
    return rc;
}
