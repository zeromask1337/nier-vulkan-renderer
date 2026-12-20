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
using E=ActionDescription;
using C=GPUCounter;
using U=ResourceUsage;
using F=ActionFlags;
static std::map<unsigned,const E*> actions;
static std::set<unsigned> rejected;
static void flatten(const rdcarray<E>& aa, bool marked=false) {
    for(auto& a:aa) {
        actions[a.eventId]=&a;
        bool inside=marked || std::strstr(a.customName.c_str(),"NVR test rejected draw")!=nullptr;
        if(inside && (a.flags&F::Drawcall))rejected.insert(a.eventId);
        flatten(a.children,inside);
    }
}
static const char* usageName(U u) {
#define USE(x) case U::x: return #x;
    switch(u) {
        USE(ColorTarget) USE(DepthStencilTarget) USE(CopySrc) USE(CopyDst)
        USE(ResolveSrc) USE(ResolveDst) USE(PS_Resource) USE(CS_Resource)
        USE(Barrier) USE(Discard) USE(Clear) USE(Copy) USE(Resolve)
        USE(VS_Resource) USE(CS_RWResource) USE(PS_RWResource)
        default:return "other";
    }
#undef USE
}
static void tree(const SDObject& obj,std::ostream& out, int depth=0) {
    out<<std::string(depth,' ')<<obj.name.c_str()<<" "<<obj.type.name.c_str()<<" "<<obj.AsUInt64()<<"\n";
    if(depth<7) for(unsigned j=0;j<std::min<size_t>(16U,obj.NumChildren());++j) tree(*obj.GetChild(j),out,depth+1);
}
static void fast(IReplayController* r) {
    const auto& file=r->GetStructuredFile();
    std::ofstream trace("commands.csv"),graph("resources.csv"),debug("fields.txt");
    std::set<std::string> seen;
    trace<<"event,cmd,arg1,arg2,arg3,arg4,arg5,arg6,arg7,arg8\n";
    for(auto [eid,act]:actions) for(auto& ev:act->events) {
        if(ev.chunkIndex>=file.chunks.size())continue;
        const auto& c=*file.chunks[ev.chunkIndex];
        std::string name=c.name.c_str();
        if(name.find("vkCmd")==std::string::npos)continue;
        if(seen.insert(name).second)tree(c,debug);
        trace<<ev.eventId<<','<<name;
        for(unsigned j=0;j<8;++j) {
            trace<<',';
            if(j<c.NumChildren()) {
                auto p=c.GetChild(j);
                trace<<(p->NumChildren() ? p->GetChild(0)->AsUInt64() : p->AsUInt64());
            }
        }
        trace<<'\n';
    }
    for(auto& obj:r->GetResources()) {
        if(obj.type!=ResourceType::PipelineState && obj.type!=ResourceType::Shader)continue;
        graph<<id(obj.resourceId)<<','<<int(obj.type);
        for(auto parent:obj.parentResources)graph<<','<<id(parent);
        graph<<'\n';
        if(obj.type==ResourceType::PipelineState)
            for(auto ix:obj.initialisationChunks) {
                if(ix>=file.chunks.size())continue;
                auto& c=*file.chunks[ix];
                if(seen.insert(c.name.c_str()).second)tree(c,debug);
            }
    }
}
static void audit(IReplayController* r,bool descriptors) {
    flatten(r->GetRootActions());
    std::ofstream test("rejected.csv");test<<"event\n";for(auto e:rejected)test<<e<<'\n';test.close();
    std::ofstream tex("images.csv");
    tex<<"texture,width,height,format,samples,usage,code,event\n";
    for(auto& t:r->GetTextures()) {
        auto name=t.format.Name();
        for(auto& use:r->GetUsage(t.resourceId)) {
            tex<<id(t.resourceId)<<','<<t.width<<','<<t.height<<','<<name.c_str()<<','<<t.msSamp
               <<','<<usageName(use.usage)<<','<<int(use.usage)<<','<<use.eventId<<'\n';
        }
    }
    tex.close();
    std::ofstream cnt("counters.csv");
    cnt<<"event,kind,target,depth,count,instances,first,base,src,dst,time_us,primitives,raster_in,raster_out,samples,vs,ps,cs\n";
    std::map<uint32_t,std::map<uint32_t,double>> stats;
    auto values=r->FetchCounters({C::EventGPUDuration,C::IAPrimitives,C::RasterizerInvocations,
                         C::RasterizedPrimitives,C::SamplesPassed,C::VSInvocations,C::PSInvocations,C::CSInvocations});
    for(auto& row:values)
        stats[row.eventId][uint32_t(row.counter)]=uint32_t(row.counter)==uint32_t(C::EventGPUDuration) ? row.value.d*1e6 : double(row.value.u64);
    cnt<<std::setprecision(11);
    for(auto [e,a]:actions) {
        auto kind=(a->flags&F::Drawcall)?"draw":(a->flags&F::Dispatch)?"compute":(a->flags&F::Copy)?"copy":
            (a->flags&F::Resolve)?"resolve":(a->flags&F::Clear)?"clear":"other";
        if(!stats.count(e)&&!strcmp(kind,"other"))continue;
        cnt<<e<<','<<kind<<','<<id(a->outputs[0])<<','<<id(a->depthOut)<<','<<a->numIndices<<','<<a->numInstances
           <<','<<a->indexOffset<<','<<a->baseVertex<<','<<id(a->copySource)<<','<<id(a->copyDestination);
        for(auto counter:{C::EventGPUDuration,C::IAPrimitives,C::RasterizerInvocations,C::RasterizedPrimitives,
                    C::SamplesPassed,C::VSInvocations,C::PSInvocations,C::CSInvocations}) {
            auto& m=stats[e];
            cnt<<',';
            if(m.count(uint32_t(counter)))cnt<<m.at(uint32_t(counter));
        }
        cnt<<'\n';
    }
    cnt.close();
    std::cerr<<actions.size()<<" actions, "<<values.size()<<" counters\n";
    if(!descriptors)return;
    std::ofstream sh("stages.csv");sh<<"shader,bytes,sha256\n";
    bool extract=std::getenv("NVR_PRIVATE_SPV");
    if (extract) std::filesystem::create_directory("private");
    for(auto& obj:r->GetResources()) {
        if(obj.type!=ResourceType::Shader)continue;
        auto rid=obj.resourceId;
        auto ep=r->GetShaderEntryPoints(rid);
        if(ep.size()!=1)continue;
        auto* ref=r->GetShader({},rid,ep.front());
        if(!ref)continue;
        auto& b=ref->rawBytes;
        unsigned char digest[32];
        SHA256(b.data(),b.size(),digest);
        sh<<std::dec<<id(rid)<<','<<b.size()<<',';
        for(auto c:digest)sh<<std::hex<<std::setw(2)<<std::setfill('0')<<unsigned(c);
        sh<<'\n';
        if (extract)
            std::ofstream("private/"+std::to_string(id(rid))+".spv",std::ios::binary).write((const char*)b.data(),b.size());
    }
    sh.close();
    fast(r);
    if (!std::getenv("NVR_SLOW_REPLAY")) return;
    std::ofstream out("bindings.csv");
    out<<"event,vs,fs,cs,ib,ioffset,istride,vb,voffset,vstride,depth_test,depth_write,compare,stencil,wmask,blend,source,dest,alpha_coverage,sample_shading,samples,view_w,view_h,cull\n";
    unsigned steps=0;
    for(auto [e,a]:actions) {
        if(!(a->flags&F::Drawcall) && !(a->flags&F::Dispatch))continue;
        r->SetFrameEvent(e,false);
        const auto& p=*r->GetVulkanPipelineState();
        auto& ib=p.inputAssembly.indexBuffer;
        auto& vs=p.vertexInput.vertexBuffers;
        auto& z=p.depthStencil;
        out<<e<<','<<id(p.vertexShader.resourceId)<<','<<id(p.fragmentShader.resourceId)<<','<<id(p.computeShader.resourceId)
           <<','<<id(ib.resourceId)<<','<<ib.byteOffset<<','<<ib.byteStride;
        if(!vs.empty())
            out<<','<<id(vs[0].resourceId)<<','<<vs[0].byteOffset<<','<<vs[0].byteStride;
        else out<<",0,0,0";
        out<<','<<z.depthTestEnable<<','<<z.depthWriteEnable<<','<<int(z.depthFunction)<<','<<z.stencilTestEnable;
        if(!p.colorBlend.blends.empty()) {
            auto& b=p.colorBlend.blends.front();
            out<<','<<unsigned(b.writeMask)<<','<<b.enabled<<','<<unsigned(b.colorBlend.source)<<','<<unsigned(b.colorBlend.destination);
        } else out<<",0,0,0,0";
        out<<','<<p.colorBlend.alphaToCoverageEnable<<','<<p.multisample.sampleShadingEnable<<','<<p.multisample.rasterSamples;
        if(!p.viewportScissor.viewportScissors.empty()) {
            auto& v=p.viewportScissor.viewportScissors.front().vp;
            out<<','<<v.width<<','<<v.height;
        } else out<<",0,0";
        out<<','<<unsigned(p.rasterizer.cullMode)<<'\n';
        if(!(++steps%100)) {out.flush();std::cerr<<"Read draw "<<steps<<" event "<<e<<'\n';}
    }
}
int main(int argc,char** argv) {
    if(argc!=2 && argc!=3) return 1;
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController* r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    if(result.OK()) { audit(r,argc==2); r->Shutdown(); }
    else std::cerr << "RenderDoc failed to open the capture with code " << unsigned(result.code) << "\n";
    RENDERDOC_ShutdownReplay();
    return result.OK()?0:2;
}
