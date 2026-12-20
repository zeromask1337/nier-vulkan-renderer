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
static bytebuf readFile(const char* path) {
    std::ifstream f(path,std::ios::binary|std::ios::ate);
    auto n=f.tellg(); check(n>0 && n<1000000,"missing SPIR-V");
    bytebuf spv; spv.resize(size_t(n)); f.seekg(0);
    check(bool(f.read((char*)spv.data(),n)),"short read");
    return spv;
}
static ResourceId compile(IReplayController* r,const bytebuf& spv,ShaderStage stage){
    auto built=r->BuildTargetShader("main",ShaderEncoding::SPIRV,spv,{},stage);
    if(built.first==ResourceId()) throw std::runtime_error(built.second.c_str());
    return built.first;
}
static int run(IReplayController* r,char** args) {
    auto scene=unsigned(std::stoul(args[2]));
    r->SetFrameEvent(scene,true);
    auto& sh=r->GetVulkanPipelineState()->fragmentShader;
    auto id=sh.resourceId;
    check(sh.reflection!=nullptr,"no material");
    auto& b=sh.reflection->rawBytes;
    check(std::string_view(digest(b.data(),b.size()).data())==args[3],"wrong material");
    auto replace=compile(r,readFile(args[4]),ShaderStage::Pixel);
    auto negative=compile(r,readFile(args[5]),ShaderStage::Pixel);
    const auto& fb=r->GetVulkanPipelineState()->currentPass.framebuffer;
    check(!fb.attachments.empty(),"missing attachments");
    auto color=fb.attachments[0].resource;
    TextureDescription desc{};
    for(auto& t:r->GetTextures())if(t.resourceId==color)desc=t;
    const bool mono=desc.format.Name()=="R8_UNORM";
    check(((desc.width==2560 && desc.height==1440) ||
           (desc.width==1280 && desc.height==720 && mono)) &&
          desc.msSamp>=1 && desc.msSamp<=8,"unexpected scene");
    const size_t bytes=size_t(desc.width)*desc.height*(mono?1:4);
    unsigned samples=desc.msSamp;
    std::vector<bytebuf> base;
    cout<<"variant,resource,sample,bytes,changed,sha256\n";
    auto compare=[](const char* variant,const char* name,unsigned i,const bytebuf& buf,const bytebuf& reference) {
        check(buf.size() && buf.size()==reference.size(),"inconsistent byte count");
        uint64_t diff=0;
        if(memcmp(buf.data(),reference.data(),buf.size()))
            for(size_t j=0;j<buf.size();j++) diff+=buf[j]!=reference[j];
        cout<<variant<<','<<name<<','<<i<<','<<buf.size()<<','<<diff<<','<<digest(buf.data(),buf.size()).data()<<'\n';
        cout.flush();
        return diff;
    };
    auto frames=[&](const char* mode,bool init,bool first){
        uint64_t diff=0;
        r->SetFrameEvent(scene,true);
        for(unsigned i=0;i<(first?1:samples);i++){
            auto b=r->GetTextureData(color,Subresource(0,0,i));
            check(b.size()==bytes,"short color sample");
            if(init)base.push_back(b);
            diff+=compare(mode,"scene",i,b,base[i]);
        }
        return diff;
    };
    frames("reference",true,false);
    r->ReplaceResource(id,negative);
    check(frames("negative",false,true)>0,"sensitivity check failed");
    r->ReplaceResource(id,replace);
    auto changed=frames("new",false,false);
    r->RemoveReplacement(id);
    check(!frames("restored",false,true),"unstable baseline");
    r->FreeTargetResource(negative);
    r->FreeTargetResource(replace);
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
