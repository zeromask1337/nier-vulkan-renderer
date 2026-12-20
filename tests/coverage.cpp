#define NVR_REPLAY
#include "particles.hpp"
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
static ResourceId compile(IReplayController* r,const bytebuf& spv,ShaderStage stage){
    auto built=r->BuildTargetShader("main",ShaderEncoding::SPIRV,spv,{},stage);
    if(built.first==ResourceId()) throw std::runtime_error(built.second.c_str());
    return built.first;
}

// Compare the entire shadow depth atlas after all cutout casters have drawn.
// The negative control treats every texel as opaque.
static int run(IReplayController* r,int count,char** args) {
    std::map<ResourceId,unsigned> jobs;
    const unsigned last=std::stoul(args[0]);
    unsigned event=0;
    for(int i=1;i<count;i++){
        event=std::stoul(args[i]);
        check(event<=last,"invalid event order");
        r->SetFrameEvent(event,true);
        auto& p=*r->GetVulkanPipelineState();
        auto src=p.fragmentShader.resourceId;
        auto ps=p.fragmentShader.reflection;
        check(ps && src!=ResourceId(),"missing module");
        const auto id=digest(ps->rawBytes.data(),ps->rawBytes.size());
        std::string_view key(id.data());
        if(key=="da9a75f911df0312df4fd96b98193bcd981d7b4edffad5f6cb80085a7ea98077")jobs[src]=1;
        else if(key=="8315bb9ae1e13d7afc88157c063e1d90a784bcb5b3b9c5e6d0b0ea0e38ab2d53") jobs[src]=0;
        else throw std::runtime_error("unknown fragment module");
    }
    check(!jobs.empty(),"missing atlas coverage modules");
    auto read=[&]{
        r->SetFrameEvent(last,true);
        const auto& fb=r->GetVulkanPipelineState()->currentPass.framebuffer;
        check(fb.attachments.size()==1,"unexpected color or missing depth attachment");
        auto z=fb.attachments[0].resource;
        auto image=r->GetTextureData(z,{0,0,0});
        check(image.size()==2048*2048*4,"atlas length");
        return image;
    };
    auto ref=read();
    auto load=[&](const std::string& path){
        std::ifstream f(path,std::ios::binary|std::ios::ate);
        check(bool(f) && f.tellg()>0,"shader not found");
        bytebuf bytes;
        bytes.resize(f.tellg());
        f.seekg(0);
        f.read(reinterpret_cast<char*>(bytes.data()),bytes.size());
        check(bool(f),"truncated shader");
        return compile(r,bytes,ShaderStage::Pixel);
    };
    const ResourceId shaders[]={load("cutout.spv"),load("cutout_skin.spv"),load("opaque.spv")};
    auto changed=[&](bool negative){
        for(auto& [id,slot]:jobs)r->ReplaceResource(id,shaders[negative?2:slot]);
        auto actual=read();
        size_t delta=0;
        for(size_t j=0;j<ref.size();j++)delta+=ref[j]!=actual[j];
        for(auto& [id,slot]:jobs)r->RemoveReplacement(id);
        return delta;
    };
    size_t normal=changed(false),control=changed(true);
    for(auto shader:shaders)r->FreeTargetResource(shader);
    cout<<"event,programs,bytes,different,negative\n"<<last<<","<<jobs.size()<<","<<ref.size()<<","<<normal<<","<<control<<"\n";
    check(!normal && control,"coverage check failed");
    return 0;
}
int main(int argc,char** argv) {
    if(argc<4) return 1;
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController* r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    int rc=2;
    if(result.OK()) {
        try{rc=run(r,argc-2,argv+2);}
        catch(const std::exception& e){std::cerr<<e.what()<<'\n';}
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return rc;
}
