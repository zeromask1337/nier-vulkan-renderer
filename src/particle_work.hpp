#pragma once
#include "material.hpp"
#include <spirv/unified1/spirv.hpp>
#include <cstdlib>
#include <initializer_list>
#include <span>
#include <vector>

namespace nvr::particle_work {
using W=uint32_t;
using Code=std::vector<W>;
using Input=std::span<const W>;
inline constexpr std::string_view sprite="d23ca03f9f9143285a93bf264faf783569be79efb144c5c84eb8e302172dd92f";
inline constexpr std::string_view fog="f45ef52a6e697af7e7995679d9e68213d573dbdd154d401f8b27cea62b94f18f";
enum Mode : unsigned { off=0, alpha=1, grid=2, both=3 };
inline Mode mode() {
    const char* value=std::getenv("NIER_PARTICLE_WORK");
    const std::string_view opt=value?value:"";
    return opt=="alpha"?alpha:opt=="grid"?grid:opt=="both"?both:off;
}

// Only these complete post-link modules have the IDs used below. The layer
// never assumes that t12 and t19 alias, or that a different shader with the
// same bindings has the same alpha and derivative dependencies.
inline bool rewrite(Input src,Mode option,Code& out) {
    using namespace spv;
    if(option==off || option>both || src.size()<6 || src[0]!=MagicNumber)return false;
    const auto sha=digest(src.data(),src.size_bytes());
    const bool simple=sprite==sha.data();
    if(!simple && (fog!=sha.data() || !(option&grid)))return false;
    if(src[3]!=(simple?387u:438u))return false;
    // Collect only the boundaries needed to move the original instructions.
    std::array<size_t,438> at{};
    for(size_t p=5;p<src.size();) {
        const W n=src[p]>>16;
        if(!n || n>src.size()-p)return false;
        switch(src[p]&65535) {
        case OpLabel: at[src[p+1]]=p;break;
        case OpImageQueryLevels: case OpSelect: case OpFSub: case OpFDiv:
        case OpExtInst: case OpCompositeConstruct: case OpAccessChain: case OpFMul:
            at[src[p+2]]=p;break;
        }
        p+=n;
    }
    Code dst;
    dst.reserve(src.size()+110);
    auto copy=[&](size_t begin,size_t end){dst.insert(dst.end(),src.begin()+begin,src.begin()+end);};
    auto emit=[&](Op op,std::initializer_list<W> args){
        dst.push_back((W(args.size()+1)<<16)|W(op));
        dst.insert(dst.end(),args);
    };
    size_t cursor=0;
    W next=src[3],head=simple?98:114;
    if(option&grid) {
        // The unquantized UV is the false operand of each original select.
        // Both comparisons (abs(step), abs(step*aspect) >= 2^-23) are false
        // for either sign of zero, including an unordered product. Inspect
        // bits so a flushed subnormal never qualifies for the shortcut.
        const W boolean=simple?89:105,zero=simple?37:48,one=simple?38:49;
        auto snap=[&](W query,W step,W x){
            const W bits=next++,magnitude=next++,skip=next++,slow=next++,join=next++;
            const W u=next++,v=next++;
            copy(cursor,at[query]);
            emit(OpBitcast,{7,bits,step});
            emit(OpShiftLeftLogical,{7,magnitude,bits,one});
            emit(OpIEqual,{boolean,skip,magnitude,zero});
            emit(OpSelectionMerge,{join,SelectionControlDontFlattenMask});
            emit(OpBranchConditional,{skip,join,slow});
            emit(OpLabel,{slow});
            // In the two-texture module the t2 subtractions are interleaved
            // with t0. They belong to the second slow path alone.
            if(query==157) {
                copy(at[157],at[176]);
                copy(at[178],at[x]);
            } else {
                if(query==208)copy(at[176],at[178]);
                copy(at[query],at[x]);
            }
            auto a=src.data()+at[x],b=src.data()+at[x+1];
            emit(OpSelect,{5,u,a[3],a[4],a[5]});
            emit(OpSelect,{5,v,b[3],b[4],b[5]});
            emit(OpBranch,{join});
            emit(OpLabel,{join});
            emit(OpPhi,{5,x,a[5],head,u,slow});
            emit(OpPhi,{5,x+1,b[5],head,v,slow});
            head=join;
            cursor=at[x+1]+6;
            // Original implicit-LOD samples run after the join for every lane.
        };
        if(simple){snap(157,154,186);snap(208,155,232);}
        else snap(161,159,188);
    }
    if(simple && (option&alpha)) {
        // Both implicit samples and the t13 soft-depth fade precede this
        // decision. Keep the original FMA, tint.w and ordered <= comparison.
        // No subsequent derivative, helper query, storage or depth write.
        // The fog module still needs helpers for its t12 and t8 samples.
        copy(cursor,at[320]);
        copy(at[323],at[324]);
        copy(at[338],at[340]);
        copy(at[343],at[346]+2);
        emit(OpKill,{});
        copy(at[345],at[345]+2);
        copy(at[320],at[323]);
        copy(at[324],at[338]);
        copy(at[340],at[343]);
        cursor=at[345]+2;
    }
    copy(cursor,src.size());
    dst[3]=next;
    out.swap(dst);
    return true;
}
}
