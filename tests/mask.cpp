// Compare the output of one captured fragment material with its replacement.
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
static int run(IReplayController* r,char** args) {
    const unsigned direct=std::stoul(args[2]);
    const unsigned normal=std::stoul(args[3]);
    const unsigned scene=std::stoul(args[4]);
    const unsigned before=std::stoul(args[5]);
    const auto depth=attachment(r,before,1);
    const size_t n=size_t(2560)*1440*4;
    std::vector<bytebuf> z(8);
    for(unsigned i=0;i<8;i++){
        z[i]=r->GetTextureData(depth,Subresource(0,0,i));
        check(z[i].size()==n,"depth length");
        for(size_t j=3;j<n;j+=4){
            check(!z[i][j],"non-zero initial stencil");
            z[i][j]=1;
        }
    }
    auto col=attachment(r,direct,0);
    auto single=r->GetTextureData(col,Subresource(0,0,0));
    check(single.size()==n,"mask length");
    bool varying=false;
    for(size_t j=4;j<n;j+=4) if(memcmp(single.data()+j,single.data(),4)){varying=true;break;}
    check(varying,"uniform shadow mask");
    cout<<"variant,sample,bytes,changed,sha256\n";
    auto compare=[](const char* variant,unsigned i,const bytebuf& buf,const bytebuf& reference) {
        check(buf.size() && buf.size()==reference.size(),"inconsistent byte count");
        uint64_t diff=0;
        if(memcmp(buf.data(),reference.data(),buf.size()))
            for(size_t j=0;j<buf.size();j++) diff+=buf[j]!=reference[j];
        cout<<variant<<','<<i<<','<<buf.size()<<','<<diff<<','<<digest(buf.data(),buf.size()).data()<<'\n';
        cout.flush();
        return diff;
    };
    uint64_t changed=0;
    compare("direct",0,single,single);
    if(normal){
        auto msaa=attachment(r,normal,0);
        check(msaa!=col,"expected a second color attachment");
        for(unsigned i=0;i<8;i++)
            changed+=compare("msaa",i,r->GetTextureData(msaa,Subresource(0,0,i)),single);
    }
    check(attachment(r,scene,1)==depth,"different scene depth attachment");
    for(unsigned i=0;i<8;i++)
        changed+=compare("stencil",i,r->GetTextureData(depth,Subresource(0,0,i)),z[i]);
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
