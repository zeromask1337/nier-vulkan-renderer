#pragma once
#include "particle_work.hpp"
#include <algorithm>
#include <array>

namespace nvr::particle_half {
// The caller halves the viewport and leaves cb12 and all views unchanged.
// In the linked fog shader %117/%119 are FragCoord.xy and %64 is FP32 2.
// A half-grid center (i+.5,j+.5) covers the full-grid center (2i+1,2j+1).
// Apply that mapping before cb12 so both the t0 UV blend and the existing
// screen UV (2 * coord * cb12.xy) see the same point. Keep FragCoord.w,
// t13's mip-0 depth fetch, the alpha demote and all implicit samples intact.
// The original %251 is decoded linear scene distance minus 1/FragCoord.w.
// Reject behind-surface and unordered depths through the same demote path,
// even if a material adds a positive offset after the original soft fade.
inline bool rewrite(std::span<const uint32_t> src,std::vector<uint32_t>& out) noexcept try {
    using W=uint32_t;
    if(src.size()<6 || src[0]!=spv::MagicNumber || src[3]!=438 ||
       digest(src.data(),src.size_bytes()).data()!=particle_work::fog)return false;

    // Both editors accept only the original full SHA. If requested, apply
    // snapping first so its own ID allocation and hash check stay independent.
    std::vector<W> grid;
    if(particle_work::mode()&particle_work::grid){
        if(!particle_work::rewrite(src,particle_work::grid,grid))return false;
        src=grid;
    }
    constexpr W mul=(5u<<16)|spv::OpFMul;
    constexpr std::array<W,10> xy{mul,5,126,117,124, mul,5,127,119,125};
    for(size_t p=5;p<src.size();){
        const W n=src[p]>>16;
        if(!n || n>src.size()-p)return false;
        if(src[p]==mul && src.size()-p>=xy.size() &&
           std::equal(xy.begin(),xy.end(),src.begin()+p)){
            const W x=src[3],y=x+1,behind=x+2,reject=x+3;
            std::vector<W> words;
            words.reserve(src.size()+20);
            words.insert(words.end(),src.begin(),src.begin()+p);
            words[3]=reject+1;
            words.insert(words.end(),{
                mul,5,x,117,64, mul,5,y,119,64,
                mul,5,126,x,124, mul,5,127,y,125});
            constexpr std::array<W,12> branch{
                (5u<<16)|spv::OpFOrdLessThanEqual,105,305,304,63,
                (3u<<16)|spv::OpSelectionMerge,306,0,
                (4u<<16)|spv::OpBranchConditional,305,307,306};
            auto tail=src.begin()+p+xy.size();
            auto cut=std::search(tail,src.end(),branch.begin(),branch.end());
            if(cut==src.end())return false;
            words.insert(words.end(),tail,cut+5);
            words.insert(words.end(),{
                (5u<<16)|spv::OpFUnordLessThan,105,behind,251,53,
                (5u<<16)|spv::OpLogicalOr,105,reject,305,behind});
            words.insert(words.end(),cut+5,cut+9);
            words.push_back(reject);
            words.insert(words.end(),cut+10,src.end());
            out.swap(words);
            return true;
        }
        p+=n;
    }
    return false;
} catch(...) {
    return false;
}
}
