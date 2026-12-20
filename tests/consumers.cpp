// Identify all full-size depth and R32 attachments, then audit the first draw
// of each group. A usage entry says which resource was bound, not which pixels
// were modified. Never infer that a copy can be deleted from masks alone.
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <iostream>
#include <vector>
#include <map>
#include "renderdoc_replay.h"
REPLAY_PROGRAM_MARKER()
static uint64_t id(ResourceId x) {
    uint64_t v=0;
    static_assert(sizeof(v)==sizeof(x));
    memcpy(&v,&x,sizeof(v));return v;
}
struct Range {
    uint32_t first,last,count;
    uint64_t target;
    ResourceUsage usage;
    bool draw;
};
static std::map<unsigned,const ActionDescription*> actions;
static void flatten(const rdcarray<ActionDescription>& aa) {
    for(auto& a:aa) { actions[a.eventId]=&a;flatten(a.children); }
}
static const char* usageName(ResourceUsage u) {
#define USE(x) case ResourceUsage::x: return #x;
    switch(u) {
        USE(ColorTarget) USE(DepthStencilTarget) USE(CopySrc) USE(CopyDst)
        USE(ResolveSrc) USE(ResolveDst) USE(PS_Resource) USE(CS_Resource)
        USE(Barrier) USE(Discard) USE(Clear) USE(Copy) USE(Resolve)
        default:return "other";
    }
#undef USE
}
static void audit(IReplayController* r) {
    flatten(r->GetRootActions());
    using std::cout;
    cout<<"texture,format,samples,usage,code,first,last,count,color_target,depth_test,depth_write,compare,stencil_test,front_mask,back_mask,front_pass,back_pass,first_indices,first_instances\n";
    for(auto& t:r->GetTextures()) {
        auto name=t.format.Name();
        if(t.width!=2560 || t.height!=1440 || (name!="R32_FLOAT" && t.format.type!=ResourceFormatType::D24S8)) continue;
        std::vector<Range> groups;
        for(auto& use:r->GetUsage(t.resourceId)) {
            auto* act=actions[use.eventId];
            bool draw=act && (act->flags & ActionFlags::Drawcall);
            uint64_t target=draw?id(act->outputs[0]):0;
            if(!groups.empty() && groups.back().target==target && groups.back().usage==use.usage &&
                    groups.back().draw==draw) {
                groups.back().last=use.eventId; ++groups.back().count;
            } else groups.push_back({use.eventId,use.eventId,1,target,use.usage,draw});
        }
        for(auto& g:groups) {
            cout<<id(t.resourceId)<<','<<name.c_str()<<','<<t.msSamp<<','<<usageName(g.usage)<<','
                <<int(g.usage)<<','<<g.first<<','<<g.last<<','<<g.count<<','<<g.target;
            if(g.draw) {
                r->SetFrameEvent(g.first,true);
                auto& z=r->GetVulkanPipelineState()->depthStencil;
                auto& a=*actions[g.first];
                cout<<','<<z.depthTestEnable<<','<<z.depthWriteEnable<<','<<int(z.depthFunction)<<','
                    <<z.stencilTestEnable<<','<<z.frontFace.writeMask<<','<<z.backFace.writeMask<<','
                    <<int(z.frontFace.passOperation)<<','<<int(z.backFace.passOperation)<<','
                    <<a.numIndices<<','<<a.numInstances;
            } else cout<<",,,,,,,,,,";
            cout<<std::endl;
        }
    }
}
int main(int argc,char** argv) {
    if(argc!=2) return 1;
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController* r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    if(result.OK()) { audit(r); r->Shutdown(); }
    RENDERDOC_ShutdownReplay();
    return result.OK()?0:2;
}
