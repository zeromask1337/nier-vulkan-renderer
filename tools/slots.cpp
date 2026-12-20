// Analyze one private Vulkan capture using RenderDoc's matching public API.
// Counters are useful for attribution. Replay duration is NOT live frame time.
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <set>
#include <iomanip>
#include <iostream>
#include <vector>
#include <map>
#include <array>
#include <filesystem>
#include <openssl/sha.h>
#include "renderdoc_replay.h"
REPLAY_PROGRAM_MARKER()
static uint64_t id(ResourceId x) {
    uint64_t v=0;
    static_assert(sizeof(v)==sizeof(x));
    memcpy(&v,&x,sizeof(v));return v;
}

static void readEvent(IReplayController* r, unsigned e, std::ostream& out) {
    r->SetFrameEvent(e, true);
    auto p=r->GetVulkanPipelineState();
    std::ofstream attrs("format.csv",std::ios::app);
    std::ofstream views("views.csv",std::ios::app);
    std::ofstream filters("filters.csv",std::ios::app);
    for(auto& t:p->vertexInput.attributes) attrs<<e<<','<<t.location<<','<<t.binding<<','<<t.format.Name().c_str()<<','<<t.byteOffset<<'\n';
    for(auto& a:r->GetDescriptorAccess()) {
        if(a.type==DescriptorType::Sampler && !a.staticallyUnused){
            auto sampler=r->GetSamplerDescriptors(a.descriptorStore,{DescriptorRange(a)});
            if (sampler.size()==1)
                attrs<<e<<",s,"<<a.arrayElement<<','<<int(sampler[0].addressU)<<','<<int(sampler[0].addressV)<<'\n';
            if (sampler.size()==1) {
                const auto& s=sampler[0];
                filters<<e<<','<<a.arrayElement<<','<<int(s.filter.minify)<<','<<int(s.filter.magnify)<<','
                       <<int(s.filter.mip)<<','<<s.minLOD<<','<<s.maxLOD<<','<<s.mipBias<<'\n';
            }
        }
        if (a.arrayElement || a.staticallyUnused || a.type==DescriptorType::Sampler) continue;
        auto& sh=a.stage==ShaderStage::Compute?p->computeShader:a.stage==ShaderStage::Pixel?p->fragmentShader:p->vertexShader;
        auto ref=sh.reflection;
        if(!ref || (a.stage!=ShaderStage::Compute && a.stage!=ShaderStage::Pixel && a.stage!=ShaderStage::Vertex)) continue;
        auto bounds=r->GetDescriptors(a.descriptorStore,{DescriptorRange(a)});
        if(bounds.size()!=1)continue;
        const auto& b=bounds[0];
        auto i=unsigned(a.index);
        std::string name;
        switch(a.type) {
            case DescriptorType::ConstantBuffer:
                if(i<ref->constantBlocks.size()) name=ref->constantBlocks[i].name.c_str();
                break;
            case DescriptorType::Buffer: case DescriptorType::TypedBuffer:
            case DescriptorType::Image: case DescriptorType::ImageSampler:
                if(i<ref->readOnlyResources.size()) name=ref->readOnlyResources[i].name.c_str();
                break;
            case DescriptorType::ReadWriteBuffer: case DescriptorType::ReadWriteTypedBuffer:
            case DescriptorType::ReadWriteImage:
                if(i<ref->readWriteResources.size()) name=ref->readWriteResources[i].name.c_str();
                break;
            default: continue;
        }
        if (a.type==DescriptorType::Image || a.type==DescriptorType::ReadWriteImage)
            for(const auto& t:r->GetTextures())
                if(t.resourceId==b.resource)
                    views<<e<<','<<name<<','<<t.width<<','<<t.height<<','<<t.mips<<','
                         <<int(b.firstMip)<<','<<int(b.numMips)<<','<<t.format.Name().c_str()<<'\n';
        out<<e<<','<<id(sh.resourceId)<<','<<int(a.stage)<<','<<int(a.type)<<','<<i<<','<<name<<','<<
            id(b.resource)<<','<<b.byteOffset<<','<<b.byteSize<<','<<b.elementByteSize<<'\n';
        if (std::getenv("NVR_PRIVATE_DESCRIPTORS") && b.byteSize && b.byteSize<=256ull*1024*1024 &&
            (a.type==DescriptorType::ConstantBuffer || a.type==DescriptorType::Buffer ||
            a.type==DescriptorType::TypedBuffer || a.type==DescriptorType::ReadWriteBuffer ||
            a.type==DescriptorType::ReadWriteTypedBuffer)) {
            std::string path="private/"+std::to_string(e)+"-"+std::to_string(int(a.stage))+"-"+
                    std::to_string(int(a.type))+"-"+std::to_string(i)+".dat";
            auto buf=r->GetBufferData(b.resource,b.byteOffset,b.byteSize);
            std::ofstream(path,std::ios::binary).write((const char*)buf.data(),buf.size());
        }
    }
    out.flush();
}
int main(int argc,char** argv) {
    if(argc<3) return 1;
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController* r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    if(result.OK()) { std::filesystem::create_directory("private");
        std::ofstream out("bindings.csv");
        out<<"event,shader,stage,type,index,name,resource,offset,size,stride\n";
        for(int i=2;i<argc;i++)readEvent(r,unsigned(strtoul(argv[i],nullptr,10)),out);
        r->Shutdown(); }
    RENDERDOC_ShutdownReplay();
    return result.OK()?0:2;
}
