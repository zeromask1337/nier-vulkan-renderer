#pragma once
#include "ao.hpp"
#include "contour.hpp"
#include <charconv>
#include <bit>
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
inline unsigned aoMode(const char* key) noexcept {
    const char* s=std::getenv(key);
    if(!s)return 3;
    return s[0]>='0' && s[0]<='3' && !s[1] ? unsigned(s[0]-'0') : 0;
}

// Only the scheduled, SHA-pinned 11-tap module has these IDs. Reuse its
// vacant IDs in assembler order so reference output is byte reproducible.
inline bool reduce(Code& c,unsigned mode) {
    using namespace spv;
    if(!mode || mode>3 || digest(c.data(),c.size()*4).data()!=depthResult)return false;
    const bool eight=mode==1,ign=mode==3;
    const W count=eight?3:4, end=eight?613:558, base=eight?50:49;
    Code out(c.begin(),c.begin()+5);
    out[2]=0x70000;
    auto emit=[&](Op op,std::initializer_list<W> args){
        out.push_back(((args.size()+1)<<16)|op);
        out.insert(out.end(),args);
    };
    W last=base,scaled=0;
    for(size_t p=5;p<c.size();){
        auto a=c.data()+p;
        W n=*a>>16,op=*a&65535,id=n>=3?a[2]:0;
        p+=n;
        if(op==OpFunction && id==83){
            if(!ign)emit(OpConstant,{72,136,count});
            emit(OpConstant,{7,141,eight?0x40400000u:0x40800000u});
            if(ign){
                emit(OpConstant,{7,170,std::bit_cast<W>(0.06711056f)});
                emit(OpConstant,{7,171,std::bit_cast<W>(0.00583715f)});
                emit(OpConstant,{7,172,std::bit_cast<W>(52.9829189f)});
            }else{
                emit(OpConstant,{72,142,3});
                emit(OpConstant,{72,169,1});
            }
            for(W j=1;j<count;j++)emit(OpConstant,{72,(ign?181u:169u)+j,j});
        }
        if(op==OpSampledImage && id==279){
            W idx=0,next=0;
            if(ign){
                emit(OpConvertSToF,{7,185,180});
                emit(OpConvertSToF,{7,186,181});
                emit(OpFMul,{7,187,186,171});
                emit(OpExtInst,{7,188,95,GLSLstd450Fma,185,170,187});
                emit(OpExtInst,{7,189,95,GLSLstd450Fract,188});
                emit(OpFMul,{7,190,189,172});
                emit(OpExtInst,{7,191,95,GLSLstd450Fract,190});
                emit(OpFMul,{7,192,191,141});
                emit(OpConvertFToS,{72,193,192});
                idx=193;next=242;
            }else{
                W shift=eight?172:182,y=eight?182:183;
                emit(OpShiftRightLogical,{72,shift,181,169});
                emit(OpIMul,{72,y,181,142});
                emit(OpIAdd,{72,y+1,180,y});
                emit(OpIAdd,{72,y+2,y+1,shift});
                emit(OpSMod,{72,y+3,y+2,136});
                idx=y+3;next=idx+1;
            }
            for(W j=1;j<count;++j){
                emit(OpIEqual,{104,next,idx,(ign?181u:169u)+j});
                emit(OpSelect,{7,next+1,next,base+j,last});
                last=next+1;next+=2;
            }
            scaled=next;
        }
        // Unused constants from the original shader and pure tap producers.
        if((op==OpConstant || op==OpConstantComposite) &&
           (id==32 || (id>=40 && id<=42) || (id>=53 && id<=71 && id!=57 && id!=59)))continue;
        if(eight && (id==565 || id==566 || id==560 || id==561) && scaled)continue;
        if(id>end && id<=675 && n>=4 && scaled)continue;
        size_t at=out.size();
        if(op==OpExtInst && id==end){
            emit(OpFMul,{7,scaled,a[5],141});
            at=out.size();
        }
        out.insert(out.end(),a,a+n);
        if(op==OpFMul && a[3]==229 && a[4]==base)out[at+4]=last;
        if(op==OpExtInst && n==8 && a[5]==230 && a[6]==base)out[at+6]=last;
        if(op==OpExtInst && id==end)out[at+5]=scaled;
        if(op==OpFDiv && id==678)out[at+3]=end;
    }
    c.swap(out);
    return true;
}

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
        if(bit==depthBit)if(auto taps=aoMode("NIER_AO_TAPS")){
            if(!reduce(dst,taps))return false;
            dst[1]=0x10500;
        }
        out.swap(dst);
        return true;
    } catch(...) {return false;}
}
}
