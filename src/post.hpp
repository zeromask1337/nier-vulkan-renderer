#pragma once
#include "ao.hpp"
#include "contour.hpp"
#include <charconv>
#include <cstdlib>

namespace nvr::post {
using ao::Code;
using ao::Input;
using ao::W;

inline constexpr unsigned lutBit=1, smoothBit=2, depthBit=8;
// The upsample slot is internal. NIER_POST_OPT still controls only 1, 2 and 8.
inline constexpr unsigned upsampleBit=4;
inline bool fastEnabled(const char* key) noexcept {
    const char* value=std::getenv(key);
    return !value || std::string_view(value)=="1";
}
inline constexpr unsigned enabled=lutBit | smoothBit | depthBit;
inline unsigned mode() noexcept {
    const char* s=std::getenv("NIER_POST_OPT");
    if(!s)return enabled;
    const auto end=s+std::char_traits<char>::length(s);
    unsigned bits=0;
    auto parsed=std::from_chars(s,end,bits);
    return parsed.ec==std::errc{} && parsed.ptr==end && bits<=15 ? bits&enabled : 0;
}
inline constexpr std::string_view depthId="ec66121ba2e038f26530e4d08b5092e183341cebb3cd4eacd422746101a65439";
inline constexpr std::string_view lutResult=contour::reusedFragment;
inline constexpr std::string_view depthResult="3840c96c2e5566c0c561feb452609cc9fe13c838154e03f1550e15af9f15188a";

// Reuse only the two LUT results. Drop the now unused t3/s3 loads and
// sampled-image objects. Keep the slice interpolation and final mix intact.
inline bool lut(Input src,Code& dst) {
    using namespace spv;
    if(src.size_bytes()!=6476 || src[3]!=264 ||
       digest(src.data(),src.size_bytes()).data()!=contour::fragment)return false;
    dst.assign(src.begin(),src.begin()+5);
    unsigned matched=0,dead=0;
    for(size_t p=5;p<src.size();) {
        const W n=src[p]>>16;
        if(!n || n>src.size()-p)return false;
        const W* a=src.data()+p;
        p+=n;
        const W op=a[0]&65535;
        if(op==OpImageSampleImplicitLod) {
            if(n!=5 || a[1]!=4)return false;
            switch(a[2]) {
            case 199: if(a[3]!=198 || a[4]!=197)return false; matched|=1;break;
            case 205: if(a[3]!=204 || a[4]!=203)return false; matched|=2;break;
            case 222: case 227: {
                const bool first=a[2]==222;
                if(matched!=(first?3u:7u) || a[3]!=(first?221u:226u) ||
                   a[4]!=(first?197u:203u))return false;
                dst.insert(dst.end(),{(4u<<16)|OpCopyObject,4,a[2],first?199u:205u});
                matched|=first?4:8;
                continue;
            }
            }
        }
        if(matched==3 || matched==7) {
            if(n>=3 && ((a[2]>=215 && a[2]<=221) || a[2]==226)) {
                if(op!=OpLoad && op!=OpInBoundsAccessChain && op!=OpUConvert &&
                   op!=OpAccessChain && op!=OpSampledImage)return false;
                ++dead;
                continue;
            }
        }
        dst.insert(dst.end(),a,a+n);
    }
    return matched==15 && dead==8 && digest(dst.data(),dst.size()*4).data()==lutResult;
}

// R13 has two returns and no loops or phis. All result instructions in
// main are pure. After the LOD substitution, backwards liveness from the
// red stores and control flow removes the other stores and their producers.
inline bool depth(Input src,Code& dst) {
    using namespace spv;
    constexpr W bound=705,zero=34;
    if(src.size_bytes()!=17200 || src[3]!=bound ||
       digest(src.data(),src.size_bytes()).data()!=depthId)return false;
    Code words(src.begin(),src.end());
    struct Instruction {
        size_t pos;
        W id;
        bool live;
    };
    std::vector<Instruction> body;
    std::array<size_t,bound> defs{};
    std::array<W,11> samples{};
    unsigned taps=0,stores=0;
    size_t entry=0;
    for(size_t p=5;p<words.size();) {
        W* a=words.data()+p;
        const W n=a[0]>>16,op=a[0]&65535;
        if(!n || n>words.size()-p)return false;
        if(op==OpFunction && n==5 && a[2]==1)entry=p+n;
        else if(entry) {
            W id=0;
            switch(op) {
            case OpStore: {
                if(n!=3 || a[1]>=bound || !defs[a[1]])return false;
                auto* ptr=words.data()+defs[a[1]];
                if(ptr[0]!=((5u<<16)|OpAccessChain) || ptr[3]!=26)return false;
                ++stores;
                if(ptr[4]!=28){p+=n;continue;}
                break;
            }
            case OpLabel: case OpSelectionMerge: case OpBranchConditional:
            case OpReturn: case OpFunctionEnd: break;
            default:
                if(n<3 || !a[2] || a[2]>=bound || defs[a[2]])return false;
                id=a[2];
                defs[id]=p;
                if(op==OpImageSampleExplicitLod) {
                    if(taps>=samples.size() || n!=7 || a[1]!=6 || a[3]!=id-1 ||
                       a[4]!=id-2 || a[5]!=ImageOperandsLodMask)return false;
                    const W lod=defs.at(a[6]);
                    if(!lod || words[lod]!=((6u<<16)|OpExtInst) ||
                       words[lod+4]!=GLSLstd450Trunc)return false;
                    a[6]=zero;
                    samples[taps++]=id;
                }
            }
            body.push_back({p,id,false});
        }
        p+=n;
    }
    if(!entry || stores!=8 || taps!=samples.size())return false;
    std::array<bool,bound> used{};
    unsigned dead=0;
    for(auto i=body.rbegin();i!=body.rend();++i) {
        const W* a=words.data()+i->pos;
        if(i->id && !used[i->id]){++dead;continue;}
        i->live=true;
        // All literals here are below the first main result ID.
        for(W j=i->id?3:1;j<a[0]>>16;++j)
            if(a[j]<bound)used[a[j]]=true;
    }
    if(dead!=92)return false; // 70 LOD definitions and 22 non-red definitions
    dst.assign(words.begin(),words.begin()+entry);
    auto append=[&](size_t p) {
        const W* a=words.data()+p;
        dst.insert(dst.end(),a,a+(a[0]>>16));
    };
    // Topologically schedule just the straight-line tap region in block
    // %165. Visit dependencies in operand order, prefetching groups of
    // three, then emitting the original ordered reduction endpoints.
    constexpr W ends[]={308,340,371,402,465,496,527,558,613,644,675};
    std::array<size_t,bound> pool{};
    auto visit=[&](auto& self,W id)->void {
        if(id>=bound || !pool[id])return;
        const auto p=std::exchange(pool[id],0);
        const W* a=words.data()+p;
        for(W j=3;j<a[0]>>16;++j)self(self,a[j]);
        append(p);
    };
    for(auto& inst:body) {
        if(!inst.live)continue;
        if(inst.pos<defs[232] || inst.pos>defs[675]){append(inst.pos);continue;}
        if(!inst.id)return false;
        pool[inst.id]=inst.pos;
        if(inst.id==675) {
            for(unsigned i=0;i<taps;++i) {
                if(i%3==0)
                    for(unsigned j=i;j<std::min(i+3,taps);++j)visit(visit,samples[j]);
                visit(visit,ends[i]);
            }
            for(auto p:pool)if(p)return false;
        }
    }
    return digest(dst.data(),dst.size()*4).data()==depthResult;
}

inline bool rewrite(Input src,unsigned bit,Code& out) noexcept {
    try {
        if(bit==smoothBit || bit==upsampleBit)return ao::rewrite(src,bit==smoothBit,out);
        Code dst;
        if(!(bit==lutBit?lut(src,dst):bit==depthBit && depth(src,dst)))return false;
        out.swap(dst);
        return true;
    } catch(...) {return false;}
}
}
