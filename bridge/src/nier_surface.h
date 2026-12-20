#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>
#include <spirv/unified1/spirv.hpp>

// Profiles contain only exact +0 and +1 bit patterns in the immutable
// constant buffer. A negative entry makes no assertion about that word.
namespace dxvk::nier::surface {
  using W = uint32_t;
  using Pattern = std::array<int8_t, 16>;
  inline constexpr Pattern patterns[] = {
    {{-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1}},
    {{ 1, 0, 0, 0,-1,-1,-1,-1, 1, 1, 0, 0, 0, 0, 0,-1}},
    {{ 1, 0, 1, 0, 0, 0, 0,-1,-1,-1,-1,-1,-1,-1,-1,-1}},
    {{ 1, 0, 0, 1,-1,-1,-1,-1, 1, 1, 0, 0, 0, 0, 0,-1}},
  };

  inline unsigned classify(const void* ptr, size_t bytes) {
    if (!ptr || bytes < 64) return 0;
    W data[16];
    std::memcpy(data, ptr, sizeof(data));
    for (unsigned i=1; i<std::size(patterns); ++i) {
      bool match=true;
      for (size_t j=0; j<16; ++j) {
        auto word=patterns[i][j];
        if (word>=0 && data[j]!=(word ? 0x3f800000u : 0u)) {
          match=false;
          break;
        }
      }
      if (match) return i;
    }
    return 0;
  }

  // Parse the small subset of the generated module needed to prove an exact
  // substitution. Only direct scalar and vector loads with literal indices
  // into cb1 can be folded. Never rely on member order or an inferred offset.
  inline unsigned simplify(std::vector<W>& c, unsigned profile, bool aliased) {
    using namespace spv;
    if (profile>=std::size(patterns) || c.size()<6 || c[0]!=MagicNumber ||
        !c[3] || c[3]>(1u<<20)) return 0;
    const auto& pattern=patterns[profile];
    std::map<W,W> literal, fields, variables, pointers, floats, offsets;
    std::map<W,std::vector<W>> structs;
    std::map<std::pair<W,W>,W> memberOffsets;
    W cb=0, cubeA=0, cubeB=0, function=0, floatType=0;
    W scalar[2]={};
    for (size_t p=5;p<c.size();) {
      auto t=c.data()+p;
      W k=t[0]>>16, op=t[0]&65535;
      if (!k || k>c.size()-p) return 0;
      if (op==OpName && k==3) {
        if (!std::memcmp(t+2,"cb1",4)) cb=t[1];
        if (!std::memcmp(t+2,"t12",4)) cubeA=t[1];
        if (!std::memcmp(t+2,"t19",4)) cubeB=t[1];
      }
      if (op==OpTypeFloat && k==3 && t[2]==32) {
        if (floatType) return 0;
        floatType=t[1];
        floats[t[1]]=1;
      }
      if (op==OpTypeVector && k==4 && t[2]==floatType && t[3]>=2 && t[3]<=4)
        floats[t[1]]=t[3];
      if (op==OpTypeStruct && k>=2) structs[t[1]]={t+2,t+k};
      if (op==OpMemberDecorate && k==5 && t[3]==DecorationOffset && !(t[4]%4))
        memberOffsets[{t[1],t[2]}]=t[4]/4;
      if (op==OpTypePointer && k==4 && t[2]==StorageClassUniform) pointers[t[1]]=t[3];
      if (op==OpVariable && k>=4) variables[t[2]]=t[1];
      if (op==OpConstant && k==4) {
        if (t[1]==floatType && (t[3]==0 || t[3]==0x3f800000u))
          scalar[t[3]!=0]=t[2];
        if (t[3]<=128) literal[t[2]]=t[3];
      }
      if (!function && op==OpFunction) function=W(p);
      p+=k;
    }
    if (!function || !floatType) return 0;
    auto structId=pointers[variables[cb]];
    if (cb && structId) {
      const auto& list=structs[structId];
      for (W i=0;i<list.size();++i)
        if (floats.count(list[i]) && memberOffsets.count({structId,i})) fields[i]=list[i];
    }
    bool same=aliased && cubeA && cubeB && cubeA!=cubeB && variables[cubeA] && variables[cubeA]==variables[cubeB];
    std::vector<W> added;
    W id=c[3];
    for (unsigned i=0;i<2;++i) {
      if (!scalar[i]) {
        scalar[i]=id++;
        added.insert(added.end(),{(4u<<16)|W(OpConstant),floatType,scalar[i],i?0x3f800000u:0u});
      }
    }
    std::map<W,W> images;
    struct Sample {W slot,sampler,type;};
    std::map<W,Sample> samples;
    W first=0, firstType=0, firstSampler=0, firstImageType=0, firstCoord=0;
    unsigned folded=0, reused=0;
    for (size_t p=function;p<c.size();) {
      auto t=c.data()+p;
      W k=t[0]>>16, op=t[0]&65535;
      if (op==OpLabel) {
        first=0;
        samples.clear();
      }
      if (profile && (op==OpAccessChain || op==OpInBoundsAccessChain) &&
          (k==5 || k==6) && t[3]==cb && literal.count(t[4])) {
        W member=literal[t[4]];
        W mt=fields[member];
        W pt=pointers[t[1]];
        W offset=memberOffsets[{structId,member}];
        if (mt && pt && offset<16) {
          if (k==5 && pt==mt) offsets[t[2]]=offset;
          if (k==6 && pt==floatType && floats[mt]>1 && literal.count(t[5]) &&
              literal[t[5]]<floats[mt]) offsets[t[2]]=offset+literal[t[5]];
        }
      }
      if (op==OpLoad && k==4) {
        if (same && (t[3]==cubeA || t[3]==cubeB)) images[t[2]]=t[3];
        if (profile && offsets.count(t[3]) && floats.count(t[1])) {
          W off=offsets[t[3]], n=floats[t[1]];
          // Keep the final color branch dynamic. Folding CB1[12] changes
          // blue-channel rounding on the Maxwell driver in a measured frame.
          bool known=off+n<=pattern.size() && (off>12u || off+n<=12u);
          for (W i=0;known && i<n;++i) known=pattern[off+i]>=0;
          if (known) {
            W value=scalar[pattern[off]];
            if (n>1) {
              value=id++;
              added.insert(added.end(),{((3+n)<<16)|W(OpConstantComposite),t[1],value});
              for (W i=0;i<n;++i) added.push_back(scalar[pattern[off+i]]);
            }
            t[0]=(4u<<16)|W(OpCopyObject);
            t[3]=value;
            ++folded;
          }
        }
      }
      if (same && op==OpSampledImage && k==5 && images.count(t[3]))
        samples[t[2]]={images[t[3]],t[4],t[1]};
      if (same && op==OpImageSampleImplicitLod && k==5 && samples.count(t[3])) {
        auto s=samples[t[3]];
        if (s.slot==cubeA) {
          first=t[2]; firstType=t[1]; firstCoord=t[4]; firstSampler=s.sampler; firstImageType=s.type;
        } else if (first && s.slot==cubeB && firstCoord==t[4] && firstType==t[1] &&
                   firstSampler==s.sampler && firstImageType==s.type) {
          t[0]=(4u<<16)|W(OpCopyObject);
          t[3]=first;
          t[4]=(1u<<16)|W(OpNop);
          ++reused;
        }
      }
      p+=k;
    }
    if (folded && !added.empty()) {
      c.insert(c.begin()+function,added.begin(),added.end());
      c[3]=id;
    }
    return folded | (reused<<16);
  }
}
