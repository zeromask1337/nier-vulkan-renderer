// Compare the output of eight sample planes, stencil and resolved shadow color.
// No reference assets or bytecode are required outside the local capture.
#include <cstdint>
#include <cstring>
#include <iostream>
#include <algorithm>
#include <vector>
#include <stdexcept>
#include <fstream>
#include <string>
#include <map>
#include "renderdoc_replay.h"
#include "material.hpp"
REPLAY_PROGRAM_MARKER()
using namespace nvr;
using std::cerr;
using std::cout;
using std::string;
static void check(bool ok, const char* msg) { if (!ok) throw std::runtime_error(msg); }
static ResourceId attachment(IReplayController* r,unsigned event,unsigned index) {
    r->SetFrameEvent(event,true);
    const auto& fb=r->GetVulkanPipelineState()->currentPass.framebuffer;
    check(index<fb.attachments.size(),"missing attachment");
    return fb.attachments[index].resource;
}
static ResourceId resolve(IReplayController* r,ResourceId source,unsigned draw,unsigned last) {
    unsigned event=0;
    for (const auto& use:r->GetUsage(source))
        if (use.eventId>=draw && use.eventId<last && use.usage==ResourceUsage::ResolveSrc) {
            check(!event,"multiple resolves of the same mask");
            event=use.eventId;
        }
    check(event,"mask not resolved");
    for (const auto& t:r->GetTextures()) {
        if (t.width!=2560 || t.height!=1440 || t.msSamp!=1) continue;
        for (const auto& use:r->GetUsage(t.resourceId))
            if (use.eventId==event && use.usage==ResourceUsage::ResolveDst)
                return t.resourceId;
    }
    throw std::runtime_error("missing resolve target");
}
static int run(IReplayController* r,char** args) {
    const unsigned direct=std::stoul(args[2]);
    const unsigned normal=std::stoul(args[3]);
    const unsigned scene=std::stoul(args[4]);
    const unsigned before=std::stoul(args[5]);
    const auto depth=attachment(r,before,1);
    const size_t n=size_t(2560)*1440;
    std::vector<bytebuf> z(8),mask(8);
    auto inspect=[&](ResourceId image,unsigned sample,size_t count) {
        auto buffer=r->GetTextureData(image,Subresource(0,0,sample));
        check(buffer.size()==count,"wrong format or empty readback");
        return buffer;
    };
    for(unsigned i=0;i<8;i++){
        z[i]=inspect(depth,i,4*n);
        for(size_t j=3;j<4*n;j+=4){
            check(!z[i][j],"non-zero initial stencil");
            z[i][j]=1;
        }
    }
    uint64_t changed=0;
    cout<<"variant,sample,bytes,changed,sha256\n";
    auto compare=[&](const char* variant,unsigned i,const bytebuf& buf,const bytebuf& ref,bool replicate=false){
        check(buf.size()==ref.size()*(replicate?4:1),"mismatched size");
        uint64_t diff=0;
        for(size_t j=0;j<buf.size();j++) diff+=buf[j]!=ref[replicate?j>>2:j];
        cout<<variant<<','<<i<<','<<buf.size()<<','<<diff<<','<<digest(buf.data(),buf.size()).data()<<'\n';
        cout.flush(); changed+=diff;
    };
    const auto narrow=attachment(r,direct,0);
    for(unsigned i=0;i<8;i++) {
        compare("stencil",i,inspect(depth,i,n*4),z[i]);
        mask[i]=inspect(narrow,i,n);
        check(std::any_of(mask[i].begin(),mask[i].end(),[&](uint8_t b){return b!=mask[i][0];}),"uniform shadow");
    }
    auto wide=attachment(r,normal,0);
    for(unsigned i=0;i<8;i++){
        compare("standard_stencil",i,inspect(depth,i,n*4),z[i]);
        compare("msaa",i,inspect(wide,i,n*4),mask[i],true);
    }
    const auto a=resolve(r,narrow,direct,scene), b=resolve(r,wide,normal,scene);
    check(a!=b,"overlapping resolves");
    check(attachment(r,scene,1)==depth,"different scene depth attachment");
    compare("resolved",0,inspect(b,0,n*4),inspect(a,0,n),true);
    return changed?3:0;
}
int main(int argc,char** argv) {
    if(argc!=6) return 1;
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
