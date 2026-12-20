// Check a fragment program against the sample planes of its full-size target.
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

#include "sample_check.hpp"
static int run(IReplayController* r,unsigned event,const char* hash,const char* candidate,const char* control) {
    r->SetFrameEvent(event,true);
    auto& shader=r->GetVulkanPipelineState()->fragmentShader;
    auto ref=shader.reflection;
    check(ref && !strcmp(digest(ref->rawBytes.data(),ref->rawBytes.size()).data(),hash),"unexpected shader");
    auto src=shader.resourceId;
    auto positive=compile(r,readFile(candidate),ShaderStage::Pixel);
    auto negative=compile(r,readFile(control),ShaderStage::Pixel);
    return sampleCheck(r,event,src,positive,negative);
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
        try{rc=run(r,std::stoul(argv[2]),argv[3],argv[4],argv[5]);}
        catch(const std::exception& e){std::cerr<<e.what()<<'\n';}
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return rc;
}
