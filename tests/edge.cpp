// Verify multisampled shadow values, per-sample stencil, depth and the diagonal repair.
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
static int run(IReplayController* r,int argc,char** args) {
    const unsigned direct=std::stoul(args[2]);
    const unsigned normal=std::stoul(args[3]);
    const unsigned scene=std::stoul(args[4]);
    const unsigned before=std::stoul(args[5]);
    r->SetFrameEvent(normal,true);
    auto state=r->GetVulkanPipelineState();
    check(!state->depthStencil.depthTestEnable,"unexpected mask depth test");
    const auto fs=state->fragmentShader.reflection;
    check(fs,"missing reference fragment program");
    auto hash=digest(fs->rawBytes.data(),fs->rawBytes.size());
    bool projected=!strcmp(hash.data(),"40b17179e6dffc32fe0c438ecc2b08c017c4424dc35cf7353438a338e2731501");
    check(state->depthStencil.stencilTestEnable==!projected,"unexpected mask stencil test");
    const auto depth=attachment(r,before,1);
    const size_t n=size_t(2560)*1440*4;
    std::vector<bytebuf> z(8);
    for(unsigned i=0;i<8;i++){
        z[i]=r->GetTextureData(depth,Subresource(0,0,i));
        check(z[i].size()==n,"depth length");
        for(size_t j=3;j<n;j+=4){
            check(!z[i][j],"non-zero initial stencil");
            if(!projected) z[i][j]=1;
        }
    }
    auto col=attachment(r,direct,0);
    auto single=r->GetTextureData(col,Subresource(0,0,0));
    check(single.size()==n,"mask length");
    bool varying=false;
    for(size_t j=4;j<n;j+=4) if(memcmp(single.data()+j,single.data(),4)){varying=true;break;}
    // The underground projector may legitimately return zero everywhere.
    // Require a visible replacement at the direct draw for such a capture.
    uint64_t controlChanges=0;
    if(!varying) {
        check(projected,"uniform shadow mask");
        auto file=std::getenv("NVR_EDGE_CONTROL");
        check(file,"uniform mask requires a visible control");
        std::ifstream input(file,std::ios::binary|std::ios::ate);
        auto len=input.tellg();
        check(len>0 && len<1000000,"invalid control");
        bytebuf words;
        words.resize(size_t(len));
        input.seekg(0);
        check(bool(input.read((char*)words.data(),len)),"control read failed");
        auto replace=r->GetVulkanPipelineState()->fragmentShader.resourceId;
        auto built=r->BuildTargetShader("main",ShaderEncoding::SPIRV,words,{},ShaderStage::Pixel);
        check(built.first!=ResourceId(),"control compile failed");
        r->ReplaceResource(replace,built.first);
        check(attachment(r,direct,0)==col,"control color attachment");
        auto pixels=r->GetTextureData(col,Subresource(0,0,0));
        check(pixels.size()==single.size(),"short control");
        for(size_t j=0;j<n;++j)controlChanges+=pixels[j]!=single[j];
        r->RemoveReplacement(replace);
        r->FreeTargetResource(built.first);
        check(controlChanges,"no visible control");
        check(attachment(r,direct,0)==col,"restored color attachment");
        auto restored=r->GetTextureData(col,Subresource(0,0,0));
        check(restored.size()==n && !memcmp(single.data(),restored.data(),n),"restore failed");
        cerr<<"uniform projected shadow, control changed "<<controlChanges<<" bytes\n";
    }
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
    const int pieces=argc-6;
    unsigned right=0;
    for(int j=0;j<pieces;j++){
        auto image=attachment(r,std::stoul(args[6+j]),0);
        check(image!=col,"wrong multisampled output");
        const auto& rects=r->GetVulkanPipelineState()->viewportScissor.viewportScissors;
        check(rects.size()==1,"unexpected viewport count");
        const auto& a=rects[0].scissor;
        check(a.x==int(right) && a.width>0 && a.height>0 && a.y>=0,"disjoint slices required");
        unsigned top=(1440u-(1440u*(j+1)+pieces-1)/pieces);
        unsigned bottom=1440u-1440u*j/pieces;
        check(unsigned(a.y)<=top && unsigned(a.y+a.height)>=bottom && a.y+a.height<=1440,"diagonal not covered");
        right+=a.width;
    }
    check(right==2560,"lost horizontal coverage");
    auto multi=attachment(r,normal,0);
    check(multi!=col,"wrong reference");
    unsigned end=0;
    for(const auto& use:r->GetUsage(multi))
        if(use.usage==ResourceUsage::ResolveSrc && use.eventId>normal && use.eventId<scene) {
            check(!end,"ambiguous full resolve");
            end=use.eventId;
        }
    check(end,"full reference resolve missing");
    bool target=false;
    for(const auto& use:r->GetUsage(col))
        target|=use.usage==ResourceUsage::ResolveDst && use.eventId==end;
    check(target,"reference did not overwrite the optimized image");
    auto corrected=r->GetTextureData(col,Subresource(0,0,0));
    check(attachment(r,scene,1)==depth,"different scene depth attachment");
    auto expected=r->GetTextureData(col,Subresource(0,0,0));
    uint64_t changed=0;
    compare("direct",0,single,expected);
    changed+=compare("corrected",0,corrected,expected);
    compare("reference",0,expected,expected);
    for(unsigned i=0;i<8;i++)
        changed+=compare("stencil",i,r->GetTextureData(depth,Subresource(0,0,i)),z[i]);
    return changed?3:0;
}
int main(int argc,char** argv) {
    if(argc<8 || argc>86) return 1;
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
