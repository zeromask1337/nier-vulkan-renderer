// Check zero-opacity clipping, with a second shader clipping every quad as a negative control.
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

#include "sample_check.hpp"
static int run(IReplayController* r,unsigned scene) {
    r->SetFrameEvent(scene,true);
    auto& p=*r->GetVulkanPipelineState();
    auto src=p.vertexShader.resourceId;
    auto ref=p.vertexShader.reflection;
    auto ps=p.fragmentShader.reflection;
    check(ref && ps && Particles::known(digest(ps->rawBytes.data(),ps->rawBytes.size()).data(),Particles::fragment),"unexpected fragment shader");
    const auto& b=ref->rawBytes;
    std::vector<uint32_t> v(b.size()/4);
    check(v.size()*4==b.size(),"bad alignment");
    memcpy(v.data(),b.data(),b.size());
    auto q=Particles::clip(v);
    check(!q.empty(),"unsupported vertex shader");
    auto create=[&]{
        bytebuf spv; spv.resize(q.size()*4); memcpy(spv.data(),q.data(),spv.size());
        return compile(r,spv,ShaderStage::Vertex);
    };
    auto positive=create();
    unsigned changedSelect=0;
    for(unsigned i=5;i<q.size();i+=q[i]>>16)
        if((q[i]&0xffff)==169 && q[i+2]==q[3]-1){
            q[i+5]=q[i+4];
            changedSelect++;
        }
    check(changedSelect==1,"missing clip");
    auto negative=create();
    return sampleCheck(r,scene,src,positive,negative);
}
int main(int argc,char** argv) {
    if(argc!=3) return 1;
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController* r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    int rc=2;
    if(result.OK()) {
        try{rc=run(r,std::stoul(argv[2]));}
        catch(const std::exception& e){std::cerr<<e.what()<<'\n';}
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return rc;
}
