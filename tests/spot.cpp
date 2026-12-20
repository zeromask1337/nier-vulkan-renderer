// Compare the intact draw stream to a replay with all recognized spotlight
// loops bypassed. Use only a frame whose spot buffers have been inspected.
// A real light frame serves as a rejection control. Removing point lights too
// is an independent sensitivity control, even on a frame with no spotlights.
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>
#include "renderdoc_replay.h"
#include "material.hpp"
#include "nier_program.h"

REPLAY_PROGRAM_MARKER()
using namespace nvr;
using std::cout;
using std::cerr;
static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
static ResourceId compile(IReplayController* r,const std::vector<uint32_t>& words) {
    bytebuf spv;
    spv.resize(words.size()*4u);
    std::memcpy(spv.data(),words.data(),spv.size());
    auto built=r->BuildTargetShader("main",ShaderEncoding::SPIRV,spv,{},ShaderStage::Pixel);
    if(built.first==ResourceId()) throw std::runtime_error(built.second.c_str());
    return built.first;
}
struct Record { ResourceId original,off,negative; };
static int run(IReplayController* r,unsigned scene,bool live) {
    std::vector<Record> pixels;
    std::vector<ResourceId> modules;
    for(auto& obj:r->GetResources())
        if(obj.type==ResourceType::Shader) modules.push_back(obj.resourceId);
    for(auto id:modules) {
        auto entries=r->GetShaderEntryPoints(id);
        if(entries.size()!=1)continue;
        auto& ep=entries.front();
        if(ep.stage!=ShaderStage::Pixel)continue;
        auto* ref=r->GetShader({},id,ep);
        if(!ref)continue;
        const auto& b=ref->rawBytes;
        check(b.size()%4u==0,"unaligned SPIR-V");
        std::vector<uint32_t> v(b.size()/4u);
        std::memcpy(v.data(),b.data(),b.size());
        if(dxvk::nier::scope::remove(v,2u)!=2)continue;
        auto off=compile(r,v);
        auto negative=dxvk::nier::scope::remove(v,1u)==1 ? compile(r,v) : off;
        pixels.push_back({id,off,negative});
    }
    check(!pixels.empty(),"no spotlight programs");
    r->SetFrameEvent(scene,true);
    const auto& fb=r->GetVulkanPipelineState()->currentPass.framebuffer;
    check(!fb.attachments.empty(),"missing attachments");
    auto color=fb.attachments[0].resource;
    TextureDescription desc{};
    for(auto& t:r->GetTextures())if(t.resourceId==color)desc=t;
    check(desc.width==2560 && desc.height==1440 && desc.msSamp==8,"unexpected scene");
    const auto samples=desc.msSamp;
    std::vector<bytebuf> base;
    cout<<"variant,resource,sample,bytes,changed,sha256\n";
    auto frames=[&](const char* label,bool first){
        uint64_t diff=0;
        r->SetFrameEvent(scene,true);
        for(unsigned i=0;i<samples;++i){
            auto b=r->GetTextureData(color,Subresource(0,0,i));
            check(b.size()==size_t{2560}*1440*4,"short color sample");
            if(first)base.push_back(b);
            uint64_t delta=0;
            if(std::memcmp(b.data(),base[i].data(),b.size()))
                for(size_t j=0;j<b.size();++j)delta+=b[j]!=base[i][j];
            diff+=delta;
            cout<<label<<",scene,"<<i<<','<<b.size()<<','<<delta<<','<<digest(b.data(),b.size()).data()<<'\n';
            cout.flush();
        }
        return diff;
    };
    frames("reference",true);
    for(auto& x:pixels)r->ReplaceResource(x.original,x.off);
    uint64_t changed=frames("spotOff",false);
    for(auto& x:pixels)r->RemoveReplacement(x.original);
    for(auto& x:pixels)r->ReplaceResource(x.original,x.negative);
    uint64_t control=frames("noLights",false);
    for(auto& x:pixels)r->RemoveReplacement(x.original);
    check(!frames("restored",false),"unstable baseline");
    for(auto& x:pixels){
        r->FreeTargetResource(x.off);
        if(x.off!=x.negative)r->FreeTargetResource(x.negative);
    }
    cerr<<"programs "<<pixels.size()<<" changed "<<changed<<" control "<<control<<'\n';
    check((changed!=0)==live,"unexpected spotlight result");
    check(control>0,"control failed to exercise any light");
    return 0;
}
int main(int argc,char** argv) {
    if(argc!=4 || (std::string(argv[3])!="live" && std::string(argv[3])!="empty"))return 1;
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController* r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    int rc=2;
    if(result.OK()) {
        try{rc=run(r,std::stoul(argv[2]),std::string(argv[3])=="live");}
        catch(const std::exception& e){std::cerr<<e.what()<<'\n';}
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return rc;
}
