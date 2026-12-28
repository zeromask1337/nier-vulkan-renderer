#pragma once
#include "particles.hpp"
#include "particle_half_shader.hpp"
#include "post_common.hpp"
#include <algorithm>
#include <string>

namespace particle_cases {
namespace work=nvr::particle_work;
using W=uint32_t;
inline void options() {
    unsetenv("NIER_PARTICLE_WORK");
    assert(work::mode()==work::off);
    for(auto invalid:{"","alpha0","Alpha","grid ","1","0","bothx"}){
        setenv("NIER_PARTICLE_WORK",invalid,1);
        assert(work::mode()==work::off);
    }
    for(auto name:{"alpha","grid","both"}){
        setenv("NIER_PARTICLE_WORK",name,1);
        auto opt=work::mode();
        assert(opt==(std::string_view(name)=="alpha"?work::alpha:
                     std::string_view(name)=="grid"?work::grid:work::both));
        Code out{42};
        for(W bound:{387u,438u}){
            Code fake{spv::MagicNumber,0x10600,0,bound,0,0};
            assert(!work::rewrite(fake,opt,out) && out==Code{42});
            assert(!nvr::particle_half::rewrite(fake,out) && out==Code{42});
        }
    }
    unsetenv("NIER_PARTICLE_WORK");
}

// Inspect the rewritten modules in addition to the suite's Vulkan validation.
// The original implicit LOD operands, depth fetch and ordered alpha test must
// survive unchanged. The fog material needs helper lanes after its discard.
inline void check(const Code& words,bool simple,bool kill,unsigned grids) {
    using namespace spv;
    unsigned phis=0,samples=0,depth=0,demotes=0,kills=0,tests=0;
    for(size_t p=5;p<words.size();){
        const W* a=words.data()+p;
        const W n=a[0]>>16;
        assert(n && n<=words.size()-p);
        switch(a[0]&65535){
        case OpPhi:
            assert(n==7 && a[1]==5 && !demotes && !kills);
            if(simple){
                assert(a[2]==(phis<2?186:230)+phis && a[3]==143+phis);
            }else assert(a[2]==188+phis && a[3]==150+phis);
            ++phis;break;
        case OpImageSampleImplicitLod:
            assert(!kills && n==5);
            assert(phis==2*std::min(grids,samples+1));
            if(simple)assert(a[2]==(samples?241:202) && a[4]==(samples?239:199));
            else {
                constexpr W sample[]={204,383,425},uv[]={201,380,423};
                assert(samples<3 && a[2]==sample[samples] && a[4]==uv[samples]);
                assert(demotes==(samples?1u:0u));
            }
            ++samples;break;
        case OpImageFetch:
            assert(!kills && !demotes && a[2]==(simple?286:239) && a[4]==(simple?285:238));
            ++depth;break;
        case OpFOrdLessThanEqual:
            assert(depth==1 && a[2]==(simple?344:305) && a[3]==(simple?343:304) && a[4]==(simple?53:63));
            ++tests;break;
        case OpKill:assert(tests==1 && samples==2);++kills;break;
        case OpDemoteToHelperInvocation:assert(tests==1);++demotes;break;
        case OpExtInst:
            if(simple && a[2]>=320 && a[2]<=322)assert(kills==unsigned(kill));
            break;
        }
        p+=n;
    }
    assert(phis==2*grids && samples==(simple?2u:3u) && depth==1 && tests==1);
    assert(kills==unsigned(kill) && demotes==unsigned(!kill));
}

// Undo the two coordinate scales and the linear depth reject and compare
// every remaining word with the original full-grid program.
inline void halfReplay(const Code& src,const fs::path& out){
    constexpr W mul=(5u<<16)|spv::OpFMul;
    Code rejected{42};
    for(bool snap:{false,true}){
        if(snap)setenv("NIER_PARTICLE_WORK","grid",1);
        else unsetenv("NIER_PARTICLE_WORK");
        Code base=src,half;
        if(snap)assert(work::rewrite(src,work::grid,base));
        assert(nvr::particle_half::rewrite(src,half));
        // Sprite alpha rejection must not change the half-resolution fog code.
        setenv("NIER_PARTICLE_WORK",snap?"both":"alpha",1);
        Code combined;
        assert(nvr::particle_half::rewrite(src,combined) && combined==half);
        assert(!nvr::particle_half::rewrite(half,rejected) && rejected==Code{42});
        check(half,false,false,snap?1:0);
        assert(half.size()==base.size()+20 && half[3]==base[3]+4);
        const W x=base[3],y=x+1;
        const std::array<W,20> xy{mul,5,x,117,64,mul,5,y,119,64,
                                  mul,5,126,x,124,mul,5,127,y,125};
        const auto start=std::search(half.begin(),half.end(),xy.begin(),xy.end());
        assert(start!=half.end());
        Code restored=half;
        auto p=restored.begin()+(start-half.begin());
        p=restored.erase(p,p+10);
        p[3]=117;p[8]=119;restored[3]=base[3];
        const std::array<W,17> test{
            (5u<<16)|spv::OpFUnordLessThan,105,x+2,251,53,
            (5u<<16)|spv::OpLogicalOr,105,x+3,305,x+2,
            (3u<<16)|spv::OpSelectionMerge,306,0,
            (4u<<16)|spv::OpBranchConditional,x+3,307,306};
        auto at=std::search(restored.begin(),restored.end(),test.begin(),test.end());
        assert(at!=restored.end());
        at=restored.erase(at,at+10);
        at[4]=305;
        assert(restored==base);
        const char* name=snap?"particle-half-grid.spv":"particle-half.spv";
        save(out/name,half);
        std::printf("Particle %s SHA-256 %s\n",name,nvr::digest(half.data(),half.size()*4).data());
    }
    unsetenv("NIER_PARTICLE_WORK");
}

inline void replay(const Code& src,std::string_view id,const fs::path& out){
    const bool simple=id==work::sprite;
    assert((simple || id==work::fog) && nvr::digest(src.data(),src.size()*4).data()==id);
    Code rejected{42};
    if(simple)assert(!nvr::particle_half::rewrite(src,rejected) && rejected==Code{42});
    else halfReplay(src,out);
    assert(!work::rewrite(src,work::off,rejected));
    for(size_t p:{size_t(2),src.size()-1}){
        Code altered=src;
        altered[p]^=1;
        assert(!work::rewrite(altered,work::both,rejected) && rejected==Code{42});
        assert(!nvr::particle_half::rewrite(altered,rejected) && rejected==Code{42});
    }
    std::string hashes[4];
    for(auto opt:{work::alpha,work::grid,work::both}){
        Code words;
        const bool changed=work::rewrite(src,opt,words);
        assert(changed==(simple || opt!=work::alpha));
        if(!changed){assert(words.empty());continue;}
        check(words,simple,simple && (opt&work::alpha),(opt&work::grid)?(simple?2:1):0);
        assert(!nvr::particle_half::rewrite(words,rejected) && rejected==Code{42});
        hashes[opt]=nvr::digest(words.data(),words.size()*4).data();
        assert(hashes[opt]!=id && !work::rewrite(words,opt,rejected));
        std::string name=std::string("work-")+(simple?"sprite-":"fog-")+
                         (opt==work::alpha?"alpha":opt==work::grid?"grid":"both");
        save(out/(name+".spv"),words);
        std::printf("Particle %s SHA-256 %s\n",name.c_str(),hashes[opt].c_str());
    }
    assert((hashes[work::grid]!=hashes[work::both])==simple);
    if(simple)assert(hashes[work::alpha]!=hashes[work::both] && hashes[work::alpha]!=hashes[work::grid]);
}
}
