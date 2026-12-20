#pragma once
#include <spirv/unified1/spirv.hpp>
#include <spirv/unified1/GLSL.std.450.h>
#include <vector>
#include <cstdint>
#include <cstring>

namespace nier::reach {
using Word=uint32_t;
// Only for the upstream byte-exact allowlist of forward material programs.
// Extend the existing "incompatible light" continue with a predicate derived
// from the *same* attenuation expression. Preserve the loop-carried values,
// next t21 fetch and signs of all contributing lights.
inline bool filter(std::vector<Word>& v, unsigned variant=1) {
  using namespace spv;
  if (v.size()<6 || v[0]!=MagicNumber || v[3]>(1u<<20)) return false;
  std::vector<size_t> words;
  Word point=0,cZero=0,cOne=0,f32=0,glsl=0,boolean=0;
  size_t head=0;
  for(size_t p=5;p<v.size();) {
    auto t=v.data()+p;
    const Word k=t[0]>>16, op=t[0]&65535;
    if (!k || k>v.size()-p) return false;
    if(op==OpName && k==3 && !std::memcmp(t+2,"t20",4))point=t[1];
    if(op==OpExtInstImport && k==6 && !std::memcmp(t+2,"GLSL.std.450",13))glsl=t[1];
    if(op==OpTypeFloat && k==3 && t[2]==32)f32=t[1];
    if(op==OpTypeBool && k==2)boolean=t[1];
    if(op==OpConstant && k==4 && t[1]==f32) {
      if(!t[3])cZero=t[2];
      if(t[3]==0x3f800000u)cOne=t[2];
    }
    if(op==OpLoopMerge && k==4 && !head)head=words.size();
    words.push_back(p);
    p+=k;
  }
  if(!point || !head || !glsl || !cZero || !cOne || !boolean) return false;
  auto t=[&](size_t i){return v.data()+words[i];};
  auto op=[&](size_t i){return t(i)[0]&65535;};
  auto at=[&](size_t i,Word o,Word n){return i<words.size() && t(i)[0]==((n<<16)|o);};
  size_t s=head;
  for(;s+3<words.size() && s<head+48u;++s)
    if (at(s,OpLogicalAnd,5) && t(s)[1]==boolean && at(s+1,OpSelectionMerge,3) &&
        at(s+2,OpBranchConditional,4) && t(s+2)[1]==t(s)[2] && t(s+1)[1]==t(s+2)[3]) break;
  if(s+3>=words.size() || s==head+48u)return false;
  size_t body=s+3;
  while(body<words.size() && body<s+18u && !(at(body,OpLabel,2)&&t(body)[1]==t(s+1)[1])) ++body;
  if (body>=words.size() || body==s+18u || !at(body-1,OpBranch,2) || t(body-1)[1]!=t(head)[2])return false;
  ++body;
  // Validate a linear prefix with only point buffer reads and pure arithmetic.
  bool pos=false, other=false;
  for (size_t j=body;j+4<words.size() && j<body+56u;++j) {
    switch (op(j)) {
      case OpAccessChain:case OpRawAccessChainNV:
        if ((t(j)[0]>>16)<5 || t(j)[3]!=point) return false;
        other=pos;pos=true;
        break;
      case OpCompositeConstruct:case OpCompositeExtract:case OpLoad:
      case OpFSub:case OpFMul:case OpFDiv:case OpFunctionCall:case OpExtInst:
        break;
      default:return false;
    }
    if (!other || !at(j,OpExtInst,8) || t(j)[1]!=f32 || t(j)[3]!=glsl ||
        t(j)[4]!=GLSLstd450NClamp || t(j)[6]!=cZero || t(j)[7]!=cOne)continue;
    if (!at(j-1,OpFDiv,5) || t(j-1)[2]!=t(j)[5] ||
        !at(j+1,OpFSub,5) || t(j+1)[3]!=cOne || t(j+1)[4]!=t(j)[2] ||
        !at(j+2,OpFMul,5) || t(j+2)[3]!=t(j+1)[2] || t(j+2)[4]!=t(j+1)[2] ||
        !at(j+3,OpFOrdLessThan,5) || t(j+3)[4]!=cZero)return false;
    size_t stop=j+3;
    Word test=t(j+2)[2];
    if (variant==2 && j+7<words.size() && at(j+5,OpFunctionCall,6) && at(j+6,OpExtInst,8) &&
        t(j+6)[4]==GLSLstd450NClamp && t(j+6)[5]==t(j+5)[2] && at(j+7,OpFMul,5) &&
        ((t(j+7)[3]==test && t(j+7)[4]==t(j+6)[2])||(t(j+7)[4]==test && t(j+7)[3]==t(j+6)[2]))) {
      test=t(j+7)[2];
      stop=j+8;
    }
    // The branch target already walks the next index and preserves the RGB
    // and subtraction accumulators. No new edge or PHI operand is needed.
    Word fresh=v[3];
    std::vector<Word> seq(v.begin()+words[body],v.begin()+words[stop]);
    seq.insert(seq.end(),{ (5u<<16)|OpFOrdEqual, boolean, fresh, test, cZero,
                           (5u<<16)|OpLogicalOr, boolean, fresh+1, fresh, t(s)[2] });
    t(s+2)[1]=fresh+1;
    v[3]+=2;
    v.erase(v.begin()+words[body],v.begin()+words[stop]);
    v.insert(v.begin()+words[s+1],seq.begin(),seq.end());
    return true;
  }
  return false;
}
}
