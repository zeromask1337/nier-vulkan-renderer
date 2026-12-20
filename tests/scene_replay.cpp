// Compare an FSR input on a private RenderDoc capture to the same event
// with the early-out light variants restored. Only digests and counts leave memory.
#include <cstdint>
#include <cstring>
#include <iostream>
#include <algorithm>
#include <map>
#include <vector>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <utility>
#include "renderdoc_replay.h"
#include "material.hpp"
#include "nier_program.h"
#include "nier_surface.h"
#include "packing.hpp"
#include "reach.hpp"
#include "tile_words.inc"
#include "point_words.inc"

REPLAY_PROGRAM_MARKER()
using namespace nvr;
using std::string;
using std::cerr;
using std::cout;
using Words = std::vector<uint32_t>;

static void check(bool ok, const char* msg) { if (!ok) throw std::runtime_error(msg); }
static bytebuf readFile(const std::filesystem::path& path) {
    std::ifstream f(path,std::ios::binary|std::ios::ate);
    auto n=f.tellg(); check(n>0 && n<1000000 && n%4==0,"missing SPIR-V");
    bytebuf spv; spv.resize(size_t(n)); f.seekg(0);
    check(bool(f.read((char*)spv.data(),n)),"short read");
    return spv;
}
static ResourceId compile(IReplayController* r,const bytebuf& spv,ShaderStage stage=ShaderStage::Pixel) {
    auto built=r->BuildTargetShader("main",ShaderEncoding::SPIRV,spv,{},stage);
    if(built.first==ResourceId()) throw std::runtime_error(built.second.c_str());
    return built.first;
}
static string sha(const bytebuf& b) { return digest(b.data(),b.size()).data(); }
static bytebuf bytes(const Words& w) {
    bytebuf b; b.resize(w.size()*4); std::memcpy(b.data(),w.data(),b.size()); return b;
}
static Words transform(Words v,unsigned profile) {
    if(profile) dxvk::nier::surface::simplify(v,profile,true);
    return v;
}
struct Sources {
    bool attenuation=false, standard=false;
    std::map<string,bytebuf> originals;
    void put(const Words& before, const Words& after) {
        auto id=sha(bytes(after));
        auto data=bytes(before);
        auto [it,ok]=originals.emplace(id,data);
        check(ok || it->second==data,"ambiguous lighting reference");
    }
    void add(const bytebuf& raw) {
        if(raw.size()<24 || raw.size()%4)return;
        Words v(raw.size()/4);
        std::memcpy(v.data(),raw.data(),raw.size());
        if(v[0]!=spv::MagicNumber || v[3]>(1u<<20))return;
        if(attenuation) {
            // Only already-packed paired readers have these three constants.
            // Debug captures can also retain the original layout. In that case
            // require the production packer to recognize the original reader,
            // then compare only the attenuation change on its unmodified data.
            auto has=[&](uint32_t val){return std::find(v.begin(),v.end(),val)!=v.end();};
            if(!probes::namesProbe(v.data(),v.size()))return;
            Words packed;
            if(standard) {
                if(probes::readers(v.data(),v.size(),packed)!=probes::Match::compact)return;
            }else if(!has(0x3dffffffu) || !has(0x1ffffffu) || !has(0x3e000000u))return;
            auto mod=v;
            if(nier::reach::filter(mod,2))put(mod,v);
            return;
        }
        // The shipping pre-FSR-specialization control already skips empty
        // spotlight lists in some draws. Compare the point-list change while
        // preserving the other light and all material/probe layout choices.
        Words changed=v;
        if(dxvk::nier::scope::remove(changed,1)!=1)return;
        for(unsigned spot=0;spot<=2;spot+=2) {
            Words baseline=v, test=changed;
            if(spot && (dxvk::nier::scope::remove(baseline,2)!=2 ||
                        dxvk::nier::scope::remove(test,2)!=2))continue;
            for(unsigned profile=0;profile<=3;profile++) {
                Words old=transform(baseline,profile), fast=transform(test,profile);
                put(old,fast);
                Words a,b;
                if(probes::readers(old.data(),old.size(),a)==probes::Match::compact &&
                   probes::readers(fast.data(),fast.size(),b)==probes::Match::compact)
                    put(a,b);
            }
        }
    }
};
static const ActionDescription* drawAt(const rdcarray<ActionDescription>& actions, uint32_t event) {
    for (auto& action:actions) {
        if (action.eventId==event) return &action;
        if (auto* sub=drawAt(action.children,event)) return sub;
    }
    return nullptr;
}
struct Target {
    ResourceId id;
    uint32_t event=0,draws=0;
};
static Target scene(IReplayController* r, unsigned width, unsigned height) {
    Target best{};
    for(auto& t:r->GetTextures()) {
        if(t.width!=width || t.height!=height || t.msSamp!=1 ||
           t.format.type!=ResourceFormatType::R11G11B10)continue;
        Target dest{t.resourceId};
        for(auto& use:r->GetUsage(t.resourceId)) {
            if(use.usage!=ResourceUsage::ColorTarget)continue;
            auto* act=drawAt(r->GetRootActions(),use.eventId);
            if(!act || !(act->flags&ActionFlags::Drawcall))continue;
            if(act->depthOut!=ResourceId()) {
                dest.event=use.eventId; ++dest.draws;
            }
        }
        if(dest.draws>best.draws)best=dest;
    }
    check(best.draws>30,"no main scene target");
    return best;
}
// RenderDoc hides VK_NV_raw_access_chains. Rebuild the compact probe path
// for its equivalent structured-buffer SPIR-V and switch the point list
// writer too. These exact source hashes are replay-only, never shipped as
// additional player matches. Keep the two writers identical across A/B.
struct CompactReplay {
    struct Reader {
        ResourceId original,compact,attenuated;
    };
    std::vector<Reader> readers;
    std::vector<std::pair<ResourceId,ResourceId>> writers;
    bool tile=false,point=false;
    void writer(IReplayController* r,ResourceId id,const bytebuf& raw) {
        const auto h=sha(raw);
        auto add=[&](auto& program,const char* hash,bool& active) {
            auto data=bytes(Words(std::begin(program),std::end(program)));
            check(sha(data)==hash,"different compact writer");
            writers.emplace_back(id,compile(r,data,ShaderStage::Compute));
            active=true;
        };
        if(h=="20c974837aa9f5e3d298aa983c6c00d268b4bde87bb2bff18131e32a9ea9a5b2")
            add(tileWords,tileHash,tile);
        if(h=="401781ef8fad87e9c887394072a83bd1c15eff0cf0e9cc78a3b952f41c77b680")
            add(pointWords,pointHash,point);
    }
    void reader(IReplayController* r,ResourceId id,const bytebuf& raw) {
        check(raw.size()%4==0,"invalid shader");
        Words code(raw.size()/4),compact;
        std::memcpy(code.data(),raw.data(),raw.size());
        auto m=probes::readers(code.data(),code.size(),compact);
        if(m==probes::Match::none)return;
        check(m==probes::Match::compact,"unexpected probe reader");
        Reader entry{id,compile(r,bytes(compact)),{}};
        if(nier::reach::filter(compact,2))
            entry.attenuated=compile(r,bytes(compact));
        readers.push_back(entry);
    }
    void install(IReplayController* r,std::vector<std::pair<ResourceId,ResourceId>>& pairs) {
        check(tile && point && !readers.empty(),"incomplete compact replay group");
        for(auto& [id,shader]:writers)r->ReplaceResource(id,shader);
        for(auto& e:readers) {
            r->ReplaceResource(e.original,e.compact);
            if(e.attenuated!=ResourceId())pairs.emplace_back(e.original,e.attenuated);
        }
        cerr<<"Reconstructed "<<writers.size()<<" writers and "<<readers.size()<<" readers\n";
    }
    void restore(IReplayController* r) {
        for(auto& e:readers)if(e.attenuated!=ResourceId())
            r->ReplaceResource(e.original,e.compact);
    }
    void clear(IReplayController* r) {
        for(auto& e:readers){
            r->RemoveReplacement(e.original);
            r->FreeTargetResource(e.compact);
        }
        for(auto& [id,shader]:writers){
            r->RemoveReplacement(id);
            r->FreeTargetResource(shader);
        }
    }
};
static int run(IReplayController* r,const std::filesystem::path& input,
               unsigned w, unsigned h, const std::filesystem::path& marker, bool attenuation, bool raw, bool reconstruct) {
    CompactReplay packed;
    auto output=scene(r,w,h);
    Sources sources;
    sources.attenuation=attenuation;sources.standard=raw;
    std::vector<std::pair<ResourceId,bytebuf>> pixels;
    std::vector<ResourceId> shaders;
    for(auto& obj:r->GetResources())
        if(obj.type==ResourceType::Shader)shaders.push_back(obj.resourceId);
    for(auto id:shaders) {
        auto entries=r->GetShaderEntryPoints(id);
        if(entries.size()!=1)continue;
        if(reconstruct && entries.front().stage==ShaderStage::Compute) {
            auto* ref=r->GetShader({},id,entries.front());
            if(ref)packed.writer(r,id,ref->rawBytes);
        }
        if(entries.front().stage!=ShaderStage::Pixel)continue;
        auto* ref=r->GetShader({},id,entries.front());
        if(!ref)continue;
        pixels.emplace_back(id,ref->rawBytes);
        if(reconstruct)packed.reader(r,id,ref->rawBytes);
        else sources.add(ref->rawBytes);
    }
    if(!reconstruct)for(const auto& item:std::filesystem::directory_iterator(input)) {
        if(item.path().extension()==".spv")sources.add(readFile(item.path()));
    }
    std::vector<std::pair<ResourceId,ResourceId>> pairs;
    if(reconstruct)packed.install(r,pairs);
    for(auto& [id,data]:pixels) {
        auto it=sources.originals.find(sha(data));
        if(it!=sources.originals.end())pairs.emplace_back(id,compile(r,it->second));
    }
    cerr<<"Main scene "<<output.event<<" draws "<<output.draws<<" matched "
        <<pairs.size()<<"/"<<pixels.size()<<" variants\n";
    check(!pairs.empty(),"No point-light variants were matched");
    auto negative=compile(r,readFile(marker));
    auto frame=[&]{
        r->SetFrameEvent(output.event,true);
        auto b=r->GetTextureData(output.id,Subresource(0,0,0));
        check(b.size()==size_t(w)*h*4,"short color image");return b;
    };
    auto base=frame();
    cout<<"variant,width,height,event,draws,replacements,bytes,changed,pixels,sha256\n";
    auto compare=[&](const char* stage,const bytebuf& buf) {
        uint64_t count=0,pixel=0;
        for(size_t i=0;i<buf.size();++i)count+=buf[i]!=base[i];
        for(size_t i=0;i<buf.size();i+=4)pixel+=std::memcmp(buf.data()+i,base.data()+i,4)!=0;
        cout<<stage<<','<<w<<','<<h<<','<<output.event<<','<<output.draws<<','<<pairs.size()
            <<','<<buf.size()<<','<<count<<','<<pixel<<','<<sha(buf)<<'\n'<<std::flush;
        return count;
    };
    compare(reconstruct?"reconstructed":raw?"standard":attenuation?"paired":"specialized",base);
    for(auto& [shader,edited]:pairs)r->ReplaceResource(shader,edited);
    auto diff=compare(attenuation?"attenuated":"restoredLights",frame());
    for(auto& [shader,edited]:pairs)r->RemoveReplacement(shader);
    for(auto& [shader,edited]:pairs)r->ReplaceResource(shader,negative);
    auto seen=compare("marker",frame());
    for(auto& [shader,edited]:pairs)r->RemoveReplacement(shader);
    if(reconstruct)packed.restore(r);
    check(!compare("repeated",frame()),"unstable replay");
    check(seen>0,"negative control had no visible effect");
    if(reconstruct)packed.clear(r);
    for(auto& [shader,edited]:pairs)r->FreeTargetResource(edited);
    r->FreeTargetResource(negative);
    return diff ? 3 : 0;
}
int main(int argc,char** argv) {
    if(argc!=6 && (argc!=7 || (std::strcmp(argv[6],"attenuation") && std::strcmp(argv[6],"attenuation-standard") &&
                       std::strcmp(argv[6],"attenuation-rebuild")))) {
        cerr<<"scene_replay private.rdc local-reference-dir width height marker.spv [attenuation|attenuation-standard|attenuation-rebuild]\n";
        return 1;
    }
    RENDERDOC_InitialiseReplay(GlobalEnvironment(),{});
    auto cap=RENDERDOC_OpenCaptureFile();
    ResultDetails result=cap->OpenFile(argv[1],"rdc",nullptr);
    IReplayController* r=nullptr;
    if(result.OK()) rdctie(result,r)=cap->OpenCapture(ReplayOptions(),nullptr);
    cap->Shutdown();
    int rc=2;
    if(result.OK()) {
        try{rc=run(r,argv[2],std::stoul(argv[3]),std::stoul(argv[4]),argv[5],argc==7,argc==7 && !std::strcmp(argv[6],"attenuation-standard"),
                   argc==7 && !std::strcmp(argv[6],"attenuation-rebuild"));}
        catch(const std::exception& e){std::cerr<<e.what()<<'\n';}
        r->Shutdown();
    }
    RENDERDOC_ShutdownReplay();
    return rc;
}
