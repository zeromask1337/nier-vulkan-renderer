// Test whether a sampled R11G11B10 color copy preserves packed pixels.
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
static ResourceId attachment(IReplayController* r,unsigned event,unsigned index) {
    r->SetFrameEvent(event,true);
    const auto& fb=r->GetVulkanPipelineState()->currentPass.framebuffer;
    check(index<fb.attachments.size(),"missing attachment");
    return fb.attachments[index].resource;
}
static int run(IReplayController* r,int argc,char** args) {
    check((argc==3 || (argc==4 && std::string(args[3])=="dual")),"expected one draw");
    const unsigned copy=std::stoul(args[2]);
    auto target=attachment(r,copy,0);
    const auto& p=*r->GetVulkanPipelineState();
    check(p.colorBlend.blends.size()==1,"color outputs");
    const auto& b=p.colorBlend.blends.front();
    cerr<<"blend "<<b.enabled<<" "<<unsigned(b.writeMask)<<" "<<int(b.colorBlend.source)<<" "<<int(b.colorBlend.destination)
        <<" depth "<<p.depthStencil.depthTestEnable<<" "<<p.depthStencil.depthWriteEnable<<" stencil "<<p.depthStencil.stencilTestEnable<<"\n";
    for(auto& a:r->GetDescriptorAccess()) {
        if(a.type!=DescriptorType::Sampler || a.staticallyUnused) continue;
        auto states=r->GetSamplerDescriptors(a.descriptorStore,{DescriptorRange(a)});
        check(states.size()==1,"sampler");
        const auto& s=states.front();
        cerr<<"sampler "<<int(s.filter.minify)<<" "<<int(s.filter.magnify)<<" "<<int(s.addressU)<<" "<<int(s.addressV)<<" "<<s.mipBias<<"\n";
    }
    ResourceId src;
    unsigned stamp=0;
    for(const auto& t:r->GetTextures()) {
        if(t.width!=2560 || t.height!=1440 || t.msSamp!=1 || t.format.Name()!="R11G11B10_FLOAT") continue;
        bool read=false;
        unsigned prev=0;
        for(auto& u:r->GetUsage(t.resourceId)) {
            if(u.eventId<copy && u.usage==ResourceUsage::ResolveDst) prev=u.eventId;
            if(u.eventId==copy && u.usage==ResourceUsage::PS_Resource) read=true;
        }
        if(!read)continue;
        check(prev&&!stamp,"unresolved or multiple sources");
        src=t.resourceId;
        stamp=prev;
    }
    check(stamp&&src!=target,"no unique scene input");
    auto original=r->GetTextureData(src,Subresource(0,0,0));
    auto projected=r->GetTextureData(target,Subresource(0,0,0));
    check(original.size()==size_t(2560)*1440*4 && original.size()==projected.size(),"size");
    uint64_t diff=0,shift=0,dualDiff=0;
    bytebuf direct;
    if(argc==4) {
        unsigned primary=0;
        for(auto& u:r->GetUsage(target))
            if(u.eventId<stamp && u.usage==ResourceUsage::ResolveDst) primary=u.eventId;
        check(primary && (stamp-primary)<128,"output not resolved before reference");
        ResourceId multi;
        for(const auto& t:r->GetTextures()) {
            if(t.width!=2560 || t.height!=1440 || (t.msSamp!=2 && t.msSamp!=4 && t.msSamp!=8) || t.format.Name()!="R11G11B10_FLOAT") continue;
            bool a=false,b=false;
            for(const auto& u:r->GetUsage(t.resourceId)) {
                if(u.usage!=ResourceUsage::ResolveSrc)continue;
                if(u.eventId==primary) cerr<<"sourceSamples "<<t.msSamp<<"\n";
                a |= u.eventId==primary;
                b |= u.eventId==stamp;
            }
            if(a && b)multi=t.resourceId;
        }
        check(multi!=ResourceId(),"unrelated input resolves");
        r->SetFrameEvent(stamp,true);
        direct=r->GetTextureData(target,Subresource(0,0,0));
        check(direct.size()==original.size(),"direct readback size");
        cerr<<"direct resolve "<<primary<<" reference "<<stamp<<" draw "<<copy<<"\n";
    }
    for(size_t j=0;j<original.size();j++) {
        if(!direct.empty())dualDiff+=direct[j]!=projected[j];
        diff+=original[j]!=projected[j];
        if(j>=4)shift+=original[j]!=projected[j-4];
    }
    cout<<"resolve,draw,bytes,changed,shifted,source,target,direct_changes,direct\n";
    cout<<stamp<<','<<copy<<','<<original.size()<<','<<diff<<','<<shift<<','
        <<digest(original.data(),original.size()).data()<<','<<digest(projected.data(),projected.size()).data()<<','<<dualDiff<<','
        <<(direct.empty()?"":digest(direct.data(),direct.size()).data())<<"\n";
    check(shift>10000,"uninformative comparison");
    return (diff || dualDiff)?3:0;
}
int main(int argc,char** argv) {
    if(argc<3 || argc>4) return 1;
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController* r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    int rc=2;
    if(result.OK()) {
        try{rc=run(r,argc,argv);}
        catch(const std::exception& e){std::cerr<<e.what()<<'\n';}
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return rc;
}
