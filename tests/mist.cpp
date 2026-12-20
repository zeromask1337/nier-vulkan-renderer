// Compare the mist draw group before and after each optional change.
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


static int run(IReplayController* r,unsigned scene,const char* file,const char* marker) {
    r->SetFrameEvent(scene,true);
    auto& p=*r->GetVulkanPipelineState();
    auto src=p.vertexShader.resourceId;
    auto ref=p.vertexShader.reflection;
    auto ps=p.fragmentShader.reflection;
    check(ref && ps,"missing reflections");
    check(std::string_view(digest(ps->rawBytes.data(),ps->rawBytes.size()).data())==
      "b0d332b66612f1ec6448ad40f72d75ddbbb74564737b522d1bd9c44f0ff25155","unexpected mist shader");
    const auto pixel=p.fragmentShader.resourceId;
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
    auto pixelShader=[&](const char* path) {
        std::ifstream input(path,std::ios::binary|std::ios::ate);
        auto n=input.tellg();
        check(n>0 && n%4==0 && n<131072,"bad shader");
        input.seekg(0);
        bytebuf data;data.resize(size_t(n));
        check(bool(input.read((char*)data.data(),n)),"short shader");
        return compile(r,data,ShaderStage::Pixel);
    };
    auto shader=pixelShader(file);
    auto markerShader=pixelShader(marker);
    unsigned changedSelect=0;
    for(unsigned i=5;i<q.size();i+=q[i]>>16)
        if((q[i]&0xffff)==169 && q[i+2]==q[3]-1){
            q[i+5]=q[i+4];
            changedSelect++;
        }
    check(changedSelect==1,"missing clip");
    auto negative=create();
    constexpr unsigned n=2560*1440;
    r->SetFrameEvent(scene,true);
    const auto& fb=r->GetVulkanPipelineState()->currentPass.framebuffer;
    check(!fb.attachments.empty(),"missing attachments");
    auto color=fb.attachments[0].resource;
    TextureDescription desc{};
    for(auto& t:r->GetTextures())if(t.resourceId==color)desc=t;
    check(desc.width==2560 && desc.height==1440 && desc.msSamp>=1 && desc.msSamp<=8,"unexpected scene");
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
            check(b.size()==n*4,"short color sample");
            if(init)base.push_back(b);
            diff+=compare(mode,"scene",i,b,base[i]);
        }
        return diff;
    };

    frames("reference",true,false);
    r->ReplaceResource(src,positive);
    auto changed=frames("clip",false,false);
    r->ReplaceResource(pixel,shader);
    changed+=frames("clipShade",false,false);
    r->RemoveReplacement(pixel);
    r->FreeTargetResource(shader);
    r->RemoveReplacement(src);
    r->ReplaceResource(src,negative);
    frames("empty",false,true);
    r->RemoveReplacement(src);
    // When every instance is transparent, clipping them all is an identity.
    // Paint the original geometry to verify that this output can still change.
    r->ReplaceResource(pixel,markerShader);
    auto sensitive=frames("marker",false,true);
    r->RemoveReplacement(pixel);
    r->FreeTargetResource(markerShader);
    check(!frames("restored",false,false),"unstable frame");
    r->FreeTargetResource(negative);
    r->FreeTargetResource(positive);
    check(sensitive>0,"no mist fragments covered the measured sample");
    return changed?3:0;
}
int main(int argc,char** argv) {
    if(argc!=5) return 1;
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController* r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    int rc=2;
    if(result.OK()) {
        try{rc=run(r,std::stoul(argv[2]),argv[3],argv[4]);}
        catch(const std::exception& e){std::cerr<<e.what()<<'\n';}
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return rc;
}
