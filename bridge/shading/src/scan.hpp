// Exact input hash only. Emit only a workgroup prelude and
// substitute the original length result. The game supplies its shader at run time.
#pragma once
#include <spirv/unified1/spirv.hpp>
#include <openssl/sha.h>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace scan {
using W=uint32_t;
using Code=std::vector<W>;
constexpr const char *normal="2ffe48ef18902d8b95c8ef63a4a79159d706fc71da0145e876e997fe86bfe5d9";
inline std::string hash(const W *code,size_t words) {
    unsigned char sha[32]; char hex[65];
    SHA256(reinterpret_cast<const unsigned char*>(code),words*4,sha);
    for(int i=0;i<32;++i) std::snprintf(hex+2*i,3,"%02x",sha[i]);
    return hex;
}
inline Code transform(const W *code,size_t words) {
    using namespace spv;
    if(!code || words!=1837) return {};
    auto sha=hash(code,words);
    if(sha!=normal) return {};
    Code dst(code,code+5);
    W next=dst[3];
    // IDs from the audited input. Nothing is matched by name alone.
    constexpr W U=5,F=7,buf=25,one=34,zero=37,two=38,three=43,fzero=44;
    constexpr W inputPtr=94,B=108,oldLength=126,storageFloatPtr=175;
    W local=next++, sharedPtr=next++, upper=next++, sem=next++, lanes=next++;
    W lane=next++, length=next++, first=next++, init=next++, ready=next++;
    W valid=next++, read=next++, join=next++, ptr=next++, flag=next++;
    W enabled=next++, plus=next++, candidate=next++, previous=next++;
    W end=next++, large=next++;
    dst[3]=next;
    auto emit=[&](Op op,std::initializer_list<W> args) {
        dst.push_back((W(args.size()+1)<<16)|W(op));
        dst.insert(dst.end(),args);
    };
    unsigned edits=0;
    for(size_t off=5;off<words;) {
        const W *p=code+off;
        W wc=p[0]>>16; Op op=Op(p[0]&65535);
        if(!wc || wc>words-off) return {};
        off+=wc;
        if(op==OpEntryPoint) {
            dst.push_back(*p+(2u<<16));
            dst.insert(dst.end(),p+1,p+wc);
            dst.push_back(local);dst.push_back(upper);
            edits|=1;continue;
        }
        if(op==OpDecorate && !(edits&2)) {
            emit(OpDecorate,{local,DecorationBuiltIn,BuiltInLocalInvocationIndex});
            edits|=2;
        }
        if(op==OpFunction && !(edits&4)) {
            emit(OpTypePointer,{sharedPtr,StorageClassWorkgroup,U});
            emit(OpVariable,{inputPtr,local,StorageClassInput});
            emit(OpVariable,{sharedPtr,upper,StorageClassWorkgroup});
            emit(OpConstant,{U,sem,MemorySemanticsAcquireReleaseMask | MemorySemanticsWorkgroupMemoryMask |
                                   MemorySemanticsMakeAvailableMask | MemorySemanticsMakeVisibleMask});
            emit(OpConstant,{U,lanes,576});
            edits|=4;
        }
        if(op==OpArrayLength && wc==5 && p[2]==oldLength && p[3]==buf) {
            // %126 now comes from the prelude, before the original early exits.
            edits|=8;
            continue;
        }
        dst.insert(dst.end(),p,p+wc);
        if(op!=OpLabel || p[1]!=93) continue;
        edits|=16;
        // Every invocation reaches both barriers, including partial edge groups.
        emit(OpLoad,{U,lane,local});
        emit(OpArrayLength,{U,length,buf,0});
        emit(OpIEqual,{B,first,lane,zero});
        emit(OpSelectionMerge,{ready,SelectionControlMaskNone});
        emit(OpBranchConditional,{first,init,ready});
        emit(OpLabel,{init});
        emit(OpStore,{upper,zero});
        emit(OpBranch,{ready});
        emit(OpLabel,{ready});
        emit(OpControlBarrier,{two,two,sem});
        emit(OpULessThan,{B,valid,lane,length});
        emit(OpSelectionMerge,{join,SelectionControlMaskNone});
        emit(OpBranchConditional,{valid,read,join});
        emit(OpLabel,{read});
        emit(OpAccessChain,{storageFloatPtr,ptr,buf,zero,lane,zero,three});
        emit(OpLoad,{F,flag,ptr,MemoryAccessAlignedMask,4});
        // Complement of FOrdEqual(flag, 0), preserving signed zeros and NaNs.
        emit(OpFUnordNotEqual,{B,enabled,flag,fzero});
        emit(OpIAdd,{U,plus,lane,one});
        emit(OpSelect,{U,candidate,enabled,plus,zero});
        emit(OpAtomicUMax,{U,previous,upper,two,zero,candidate});
        emit(OpBranch,{join});
        emit(OpLabel,{join});
        emit(OpControlBarrier,{two,two,sem});
        emit(OpLoad,{U,end,upper});
        // A larger descriptor than the workgroup can scan gets the old bound.
        emit(OpUGreaterThan,{B,large,length,lanes});
        emit(OpSelect,{U,oldLength,large,length,end});
    }
    return edits==31 ? dst : Code{};
}
}
