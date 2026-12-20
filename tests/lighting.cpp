// Replay a spatially specialized capture against the corresponding
// original fragment programs from a local reference capture.
#include <filesystem>
#include <map>
#include "nier_program.h"
#ifdef NVR_CHECK_SURFACES
#include "nier_surface.h"
#endif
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
struct Record { ResourceId original,edited; };
static int run(IReplayController* r, const char* path,unsigned dispatch,unsigned scene) {
    std::map<string,bytebuf> originals;
    for(const auto& item: std::filesystem::directory_iterator(path)) {
        if(item.path().extension()!=".spv") continue;
        auto raw=readFile(item.path().c_str());
        if(raw.size()%4) continue;
        for(unsigned bits=1;bits<4;++bits) {
            std::vector<uint32_t> v(raw.size()/4);
            memcpy(v.data(),raw.data(),raw.size());
#ifdef NVR_CHECK_SURFACES
            if(!dxvk::nier::surface::simplify(v,bits,true)) continue;
#else
            if(dxvk::nier::scope::remove(v,bits)!=int(bits)) continue;
#endif
            const auto signature=string(digest(v.data(),v.size()*4).data());
            auto [it,ok]=originals.emplace(signature,raw);
            check(ok || it->second==raw,"ambiguous restoration");
        }
    }
    std::vector<Record> pixels;
    std::vector<ResourceId> modules;
    for (auto& obj:r->GetResources())
        if(obj.type==ResourceType::Shader) modules.push_back(obj.resourceId);
    for(auto id:modules) {
        auto entries=r->GetShaderEntryPoints(id);
        if(entries.size()!=1)continue;
        auto& ep=entries.front();
        if(ep.stage!=ShaderStage::Pixel)continue;
        auto* ref=r->GetShader({},id,ep);
        if(!ref)continue;
        auto& b=ref->rawBytes;
        auto code=originals.find(digest(b.data(),b.size()).data());
        if(code!=originals.end())
            pixels.push_back({id,compile(r,code->second,ShaderStage::Pixel)});
    }
    cerr<<pixels.size()<<" matches\n";
    check(dispatch && dispatch==pixels.size(),"unexpected number of lighting variants");
    constexpr unsigned n=2560u*1440u;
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
    frames("specialized",true,false);
    uint64_t changed=0;
    for(auto& q:pixels)r->ReplaceResource(q.original,q.edited);
#ifdef NVR_CHECK_SURFACES
    changed+=frames("fullMaterial",false,false);
#else
    changed+=frames("allLights",false,false);
#endif
    for(auto& q:pixels)r->RemoveReplacement(q.original);

    check(!frames("restored",false,false),"unstable baseline");
    for(auto& q:pixels)r->FreeTargetResource(q.edited);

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
        try{rc=run(r,argv[2],std::stoul(argv[3]),std::stoul(argv[4]));}
        catch(const std::exception& e){std::cerr<<e.what()<<'\n';}
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return rc;
}
