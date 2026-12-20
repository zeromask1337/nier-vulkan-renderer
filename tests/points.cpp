// Compare both terminated light lists and all samples of the main HDR buffer.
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
struct Record { ResourceId original,edited; };
static int run(IReplayController* r, const char* path,unsigned dispatch,unsigned scene,const char* control) {
    Record writer{};

    std::vector<ResourceId> modules;
    for (auto& obj:r->GetResources())
        if(obj.type==ResourceType::Shader) modules.push_back(obj.resourceId);
    for(auto id:modules) {
        auto entries=r->GetShaderEntryPoints(id);
        if(entries.size()!=1)continue;
        auto& ep=entries.front();
        if(ep.stage!=ShaderStage::Pixel && ep.stage!=ShaderStage::Compute)continue;
        auto* ref=r->GetShader({},id,ep);
        if(!ref)continue;
        auto& b=ref->rawBytes;
        if(ep.stage==ShaderStage::Compute) {
            if(std::string_view(digest(b.data(),b.size()).data())=="401781ef8fad87e9c887394072a83bd1c15eff0cf0e9cc78a3b952f41c77b680") {
                check(writer.original==ResourceId(),"ambiguous compute module");
                writer={id,compile(r,readFile(path),ShaderStage::Compute)};
            }
        }
    }
    check(writer.original!=ResourceId(),"missing list program");
    auto negative=compile(r,readFile(control),ShaderStage::Compute);
    r->SetFrameEvent(dispatch,true);
    check(r->GetVulkanPipelineState()->computeShader.resourceId==writer.original,"wrong dispatch");
    constexpr unsigned n=2560u*1440u;
    Descriptor target{};
    uint32_t stride=0;
    for (auto& a:r->GetDescriptorAccess()) {
        if(a.stage!=ShaderStage::Compute) continue;
        auto b=r->GetDescriptors(a.descriptorStore,{DescriptorRange(a)});
        if(b.size()!=1)continue;
        if(a.type==DescriptorType::ReadWriteTypedBuffer)target=b[0];
        if(a.type==DescriptorType::ReadWriteBuffer && b[0].byteSize%48==0 && b[0].byteSize<=500*48)
            stride=2+b[0].byteSize/48;
    }
    constexpr auto count=80u*48u;
    check(target.resource!=ResourceId() && stride>2 && target.byteSize>=count*stride*4u,"wrong light bindings");
    auto records=[&](){
        r->SetFrameEvent(dispatch,true);
        auto b=r->GetBufferData(target.resource,target.byteOffset,count*stride*4u);
        check(b.size()==count*stride*4u,"short lists");
        for(unsigned j=0;j<count;++j) {
            unsigned k=0;
            uint32_t term=65535;
            for(;k<stride;++k) {
                uint32_t value=0;
                memcpy(&value,b.data()+(j*stride+k)*4u,4);
                if(value==term){
                    if(term==65534)break;
                    term=65534;
                }else check(value<stride-2,"invalid light index");
            }
            check(k<stride,"missing terminator");
            ++k;
            if(k<stride) memset(b.data()+(j*stride+k)*4u,0,(stride-k)*4u);
        }
        return b;
    };
    auto ref=records();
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
    compare("reference","lists",0,ref,ref);
    frames("reference",true,false);
    r->ReplaceResource(writer.original,writer.edited);
    auto changed=compare("optimized","lists",0,records(),ref);
    changed+=frames("optimized",false,false);
    r->RemoveReplacement(writer.original);
    r->ReplaceResource(writer.original,negative);
    check(compare("empty","lists",0,records(),ref)>0,"no list sensitivity");
    check(frames("empty",false,true)>0,"no HDR sensitivity");
    r->RemoveReplacement(writer.original);
    check(!compare("restored","lists",0,records(),ref),"unstable light lists");
    check(!frames("restored",false,false),"unstable scene");
    r->FreeTargetResource(negative);
    r->FreeTargetResource(writer.edited);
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
        try{rc=run(r,argv[2],std::stoul(argv[3]),std::stoul(argv[4]),argv[5]);}
        catch(const std::exception& e){std::cerr<<e.what()<<'\n';}
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return rc;
}
