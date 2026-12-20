#pragma once
#include "material.hpp"
#include "contour_words.hpp"
#include <spirv/unified1/spirv.hpp>
#include <span>
#include <vector>

namespace nvr::contour {
inline constexpr std::string_view vertex="be38395902948be31526041cdcbf40a668250fc8749e576b868478f763c5dbbd";
inline constexpr std::string_view fragment="91e538ddbc11b9a87620eb9428d31760f5b0a6941378a996a0b98c95197c2342";

// Only this exact ABI exposes the scene at %110, a clamped, linear sampler
// at %100 and primary UV at %103. Keep the existing primary sample and
// give its RGB consumers a new value. The module stays local to this process.
inline bool apply(std::span<const uint32_t> src, std::vector<uint32_t>& out) noexcept {
    if(src.size()<6 || src[0]!=spv::MagicNumber || src[3]!=264 ||
       fragment!=digest(src.data(),src.size_bytes()).data())
        return false;
    size_t function=0,sample=0;
    for(size_t p=5;p<src.size();) {
        const auto n=src[p]>>16,op=src[p]&0xffffu;
        if(!n || n>src.size()-p)return false;
        if(op==spv::OpFunction && !function)function=p;
        if(op==spv::OpImageSampleImplicitLod && n==5 && src[p+1]==4 && src[p+2]==117 &&
           src[p+3]==116 && src[p+4]==103) {
            if(!function || sample)return false;
            sample=p;
        }
        p+=n;
    }
    if(!sample || sample+5>=src.size() || function>=sample)return false;
    try {
        std::vector<uint32_t> words;
        words.reserve(src.size()+std::size(definitions)+std::size(instructions));
        words.insert(words.end(),src.begin(),src.begin()+function);
        words[3]=bound;
        words.insert(words.end(),std::begin(definitions),std::end(definitions));
        words.insert(words.end(),src.begin()+function,src.begin()+sample+5);
        words[words.size()-3]=300;
        words.insert(words.end(),std::begin(instructions),std::end(instructions));
        words.insert(words.end(),src.begin()+sample+5,src.end());
        out.swap(words);
        return true;
    } catch(...) {
        return false;
    }
}
}
