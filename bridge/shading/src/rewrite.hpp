#pragma once
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nier {
using Word = uint32_t;
enum class Kind { skip, solid, discard };

// Hash complete DXVK modules, including the interface. An unrecognized module is left alone.
inline uint64_t fingerprint(const Word *words, size_t count) {
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < count; ++i) h = (h ^ words[i]) * 1099511628211ull;
    return h;
}

inline bool known(uint64_t hash) {
    static constexpr uint64_t tested[] = {
#include "shaders.inc"
    };
    return std::find(std::begin(tested), std::end(tested), hash) != std::end(tested);
}

// Only ordinary, directly decorated inputs are supported. Keep sample-dependent
// loads, sample masks, depth writes and multisampled textures on the original path.
inline Kind convert(const Word *p, size_t count, std::vector<Word>& out) {
    using namespace spv;
    out.clear();
    if (!p || count < 6 || p[0] != MagicNumber) return Kind::skip;
    Word position = 0, entries = 0;
    bool discard = false;
    std::vector<Word> inputs, sampled;
    for (size_t i = 5; i < count;) {
        const Word *a = p+i;
        const unsigned n = a[0] >> WordCountShift;
        if (!n || n > count-i) return Kind::skip;
        switch (a[0] & OpCodeMask) {
        case OpEntryPoint:
            if (n < 4 || a[1] != ExecutionModelFragment || entries++) return Kind::skip;
            break;
        case OpTypeImage:
            if (n < 9 || a[6]) return Kind::skip;
            break;
        case OpDecorate:
            if (n < 3) return Kind::skip;
            if (a[2] == DecorationBuiltIn) {
                if (n != 4) return Kind::skip;
                if (a[3] == BuiltInFragCoord) position = a[1];
                else if (a[3] != BuiltInFrontFacing) return Kind::skip;
            }
            if (a[2] == DecorationSample) {
                if (n != 3) return Kind::skip;
                sampled.push_back(a[1]);
            }
            if (a[2] == DecorationCentroid) return Kind::skip;
            break;
        case OpMemberDecorate:
            if (n < 4 || a[3] == DecorationSample || a[3] == DecorationBuiltIn) return Kind::skip;
            break;
        case OpDecorationGroup: case OpGroupDecorate: case OpGroupMemberDecorate:
            return Kind::skip;
        case OpVariable:
            if (n < 4) return Kind::skip;
            if (a[3] == StorageClassInput) inputs.push_back(a[2]);
            break;
        case OpKill: case OpTerminateInvocation: case OpDemoteToHelperInvocation:
            discard = true;
            break;
        case OpExtInst:
            // InterpolateAtSample is GLSL.std.450 opcode 77.
            if (n < 5 || a[4] == 77) return Kind::skip;
            break;
        }
        i += n;
    }
    if (!entries || sampled.size()<2 || (position &&
        std::find(sampled.begin(), sampled.end(), position) == sampled.end())) return Kind::skip;
    for (Word id : sampled)
        if (std::find(inputs.begin(),inputs.end(),id) == inputs.end()) return Kind::skip;
    out.reserve(count);
    out.assign(p,p+5);
    for (size_t i = 5; i < count;) {
        const Word n = p[i] >> WordCountShift;
        const bool atSample = (p[i] & OpCodeMask) == OpDecorate && p[i+2] == DecorationSample;
        // FragCoord uses the normal pixel location. Interpolate other attributes
        // inside the primitive at partially covered edges to avoid extrapolation.
        if (!atSample || p[i+1] != position) {
            out.insert(out.end(),p+i,p+i+n);
            if (atSample) out.back() = DecorationCentroid;
        }
        i += n;
    }
    return discard ? Kind::discard : Kind::solid;
}
}
