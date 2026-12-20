// Run on a private RenderDoc 1.46 reference capture. Only counts and digests leave memory.
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <filesystem>
#include <stdexcept>
#include <vector>
#include "renderdoc_replay.h"
#include "material.hpp"
#include "shaders.hpp"
REPLAY_PROGRAM_MARKER()
using namespace nvr;
using std::cerr;
using std::cout;
using std::string;
static void check(bool ok, const char* msg) { if (!ok) throw std::runtime_error(msg); }

static const ActionDescription* drawAt(const rdcarray<ActionDescription>& actions, uint32_t event) {
    for (auto& action:actions) {
        if (action.eventId==event) return &action;
        if (auto* sub=drawAt(action.children,event)) return sub;
    }
    return nullptr;
}

struct Pass {
    uint32_t event=0;
    ResourceId color,depth;
    unsigned draws=0;
};
static Pass findPass(IReplayController* r) {
    Pass pass;
    for (auto& t:r->GetTextures()) {
        if (t.width!=2560 || t.height!=1440 || t.msSamp!=8 || t.format.Name()!="R32_FLOAT") continue;
        for (auto& use:r->GetUsage(t.resourceId)) {
            if (use.usage!=ResourceUsage::ColorTarget) continue;
            auto* action=drawAt(r->GetRootActions(),use.eventId);
            if (!action || !(action->flags & ActionFlags::Drawcall) || action->depthOut==ResourceId()) continue;
            check(!pass.event || (pass.color==t.resourceId && pass.depth==action->depthOut),"ambiguous depth attachments");
            pass={use.eventId,t.resourceId,action->depthOut,pass.draws+1};
        }
    }
    check(pass.draws>20,"no valid depth pass");
    cerr<<"Depth pass has "<<pass.draws<<" draws, ends at "<<pass.event<<'\n';
    r->SetFrameEvent(pass.event,true);
    return pass;
}
struct Material { ResourceId original; unsigned slot; };
static std::vector<Material> discover(IReplayController* r,bool reverse) {
    const std::array<std::array<char,65>,4> compiled{
        digest(shaders::rigid,sizeof(shaders::rigid)), digest(shaders::instanced,sizeof(shaders::instanced)),
        digest(shaders::skinned,sizeof(shaders::skinned)), digest(shaders::depth,sizeof(shaders::depth))};
    std::vector<Material> materials;
    size_t shaders=0;
    for (auto& resource:r->GetResources()) {
        if (resource.type!=ResourceType::Shader) continue;
        ++shaders;
        auto id=resource.resourceId;
        auto entries=r->GetShaderEntryPoints(id);
        if (entries.size()!=1) continue;
        auto* ref=r->GetShader({},id,entries.front());
        if (!ref) continue;
        const auto& bytes=ref->rawBytes;
        auto hash=digest(bytes.data(),bytes.size());
        for (unsigned i=0;i<4;i++) {
            if(reverse ? compiled[i]!=hash : (i==3 ? fragmentId : vertexIds[i]) != hash.data()) continue;
            materials.push_back({id,i});
            cerr<<"Found "<<(i==3?"fragment":names[i])<<"\n";
        }
    }
    cerr<<"Identified "<<materials.size()<<" of "<<shaders<<" shaders\n";
    for(unsigned i=0;i<4;++i)
        check(std::any_of(materials.begin(),materials.end(),[i](auto& m){return m.slot==i;}),"missing shader");
    return materials;
}
static ResourceId compile(IReplayController* r, std::filesystem::path file, bool vertex,
                          std::string_view expected={}) {
    std::ifstream f(file,std::ios::binary|std::ios::ate);
    auto n=f.tellg(); check(n>0 && n<1000000,"missing SPIR-V");
    bytebuf spv; spv.resize(size_t(n)); f.seekg(0);
    check(bool(f.read((char*)spv.data(),n)),"short read");
    check(expected.empty() || digest(spv.data(),spv.size()).data()==expected,"wrong reference module");
    auto built=r->BuildTargetShader("main",ShaderEncoding::SPIRV,spv,{},vertex ? ShaderStage::Vertex : ShaderStage::Pixel);
    if(built.first==ResourceId()) throw std::runtime_error(built.second.c_str());
    return built.first;
}
static int run(IReplayController* r,const char* originalDirectory) {
    auto pass=findPass(r);
    auto matches=discover(r,originalDirectory!=nullptr);
    std::array<ResourceId,5> shaders;
    for (unsigned i=0;i<5;i++) {
        if(originalDirectory && i<4) {
            auto hash=i==3 ? fragmentId : vertexIds[i];
            shaders[i]=compile(r,std::filesystem::path(originalDirectory)/(string(hash)+".spv"),i<3,hash);
        } else {
            shaders[i]=compile(r,string(i<3?names[i]:(i==3?"depth":"negative"))+".spv",i<3);
        }
    }
    std::array<bytebuf,16> reference;
    cout<<"event,draws,variant,attachment,sample,bytes,changed_bytes,sha256\n";
    auto sample=[&](const char* variant, bool first, bool both) {
        uint64_t changed=0;
        r->SetFrameEvent(pass.event,true);
        for(unsigned i=0;i<(both?16:1);i++) {
            auto bytes=r->GetTextureData(i<8?pass.color:pass.depth,Subresource(0,0,i%8));
            check(bytes.size()>=2560*1440*4,"short attachment");
            auto& base=reference[i];
            if (first) base=bytes;
            check(base.size()==bytes.size(),"changed attachment size");
            size_t diff=0;
            if(memcmp(base.data(),bytes.data(),bytes.size()))
                for(size_t j=0;j<bytes.size();++j) diff+=base[j]!=bytes[j];
            cout<<pass.event<<','<<pass.draws<<','<<variant<<','<<(i<8?"color":"depthStencil")<<','
                <<i%8<<','<<bytes.size()<<','<<diff<<','<<digest(bytes.data(),bytes.size()).data()<<'\n';
            changed+=diff;
        }
        cout.flush();
        cerr<<variant<<" changed "<<changed<<" bytes\n";
        return changed;
    };
    sample(originalDirectory?"installed":"reference",true,true);
    for(auto m:matches) if(m.slot==3) r->ReplaceResource(m.original,shaders[4]);
    check(sample("negative",false,false)>0,"negative control had no effect");
    for(auto m:matches) if(m.slot==3) r->RemoveReplacement(m.original);
    for(auto m:matches) r->ReplaceResource(m.original,shaders[m.slot]);
    auto changed=sample(originalDirectory?"bridge":"native",false,true);
    for(auto m:matches) r->RemoveReplacement(m.original);
    for(auto shader:shaders) r->FreeTargetResource(shader);
    check(!sample("restored",false,true),"unstable reference replay");
    return changed ? 3 : 0;
}
int main(int argc,char** argv) {
    if(argc!=2 && argc!=3) return 1;
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController *r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    int status=2;
    if(result.OK()) {
        try { status=run(r,argc==3?argv[2]:nullptr); }
        catch(const std::exception& e) { cerr<<e.what()<<'\n'; }
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return status;
}
