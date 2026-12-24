#pragma once
#include "material.hpp"
#include <spirv/unified1/spirv.hpp>
#include <spirv/unified1/GLSL.std.450.h>
#include <algorithm>
#include <span>
#include <utility>
#include <vector>

namespace nvr::ao {
using W=uint32_t;
using Code=std::vector<W>;
using Input=std::span<const W>;
inline constexpr std::string_view smoothId="1a8b62f77edaf12a8d7b06967415d558245a4da247d71d9b5c593cf325872e1a";
inline constexpr std::string_view upsampleId="31c2b4b694a5b7e0ca458d66c5289c3574fe57820fb7a54b9ef748bd53bbe4c6";

// The two exact modules use different layouts and ID spaces. Ordinals below
// correspond to spirv-dis --raw-id (five header lines). Only the live module
// supplies the texture, coordinate, conversion and accumulation instructions.
struct Edit {
    Input src;
    std::array<size_t,333> at{};
    Code dst;
    W next{};
    explicit Edit(Input words):src(words) {}
    bool index(bool smooth) {
        if(src.size_bytes()!=(smooth?6404:4768) || src[0]!=spv::MagicNumber ||
           src[3]!=(smooth?264u:199u)) return false;
        next=src[3];
        size_t i=6;
        unsigned taps=0;
        for(size_t p=5;p<src.size();) {
            W n=src[p]>>16;
            if(!n || n>src.size()-p || i>=at.size()-1) return false;
            if((src[p]&65535)==spv::OpImageSampleImplicitLod) ++taps;
            at[i++]=p;
            p+=n;
        }
        at[i]=src.size();
        return i==(smooth?332u:268u) && taps==(smooth?8u:5u);
    }
    bool is(size_t line,spv::Op op,std::initializer_list<W> args) const {
        const W* a=src.data()+at[line];
        return a[0]==((W(args.size()+1)<<16)|op) && std::equal(args.begin(),args.end(),a+1);
    }
    void emit(spv::Op op,std::initializer_list<W> args) {
        dst.push_back((W(args.size()+1)<<16)|op);
        dst.insert(dst.end(),args);
    }
    W value(spv::Op op,W type,std::initializer_list<W> args) {
        const W id=next++;
        dst.insert(dst.end(),{(W(args.size()+3)<<16)|op,type,id});
        dst.insert(dst.end(),args);
        return id;
    }
    // Range 1..5 denotes the header, followed by one ordinal per instruction.
    void copy(size_t first,size_t last) {
        dst.insert(dst.end(),src.data()+at[first],src.data()+at[last+1]);
    }
    // Substitute just the selected weight operand in an original multiply,
    // Fma or divide. Keep the original result IDs and operand order.
    void weighted(size_t line,size_t operand,W id) {
        const size_t p=dst.size();
        copy(line,line);
        dst[p+operand]=id;
    }
    bool smoothingPattern() const {
        using namespace spv;
        return is(45,OpDecorate,{16,DecorationDescriptorSet,1}) &&
            is(46,OpDecorate,{16,DecorationBinding,0}) &&
            is(84,OpConstant,{7,29,0x3f800000}) && is(85,OpConstant,{7,30,0}) &&
            is(142,OpImageSampleImplicitLod,{11,81,80,78}) &&
            is(147,OpCompositeConstruct,{6,86,83,84}) &&
            is(148,OpFunctionCall,{7,87,46,86,27}) &&
            is(149,OpAccessChain,{90,91,13,22,22}) && is(150,OpLoad,{7,89,91}) &&
            is(151,OpFOrdLessThan,{93,92,89,87}) && is(164,OpLabel,{94}) &&
            is(165,OpExtInst,{7,101,57,GLSLstd450NMax,85,28}) &&
            is(189,OpAccessChain,{90,128,13,23,24}) && is(193,OpAccessChain,{90,132,13,22,21}) &&
            is(212,OpAccessChain,{90,151,13,23,23}) && is(235,OpAccessChain,{90,174,13,23,22}) &&
            is(256,OpAccessChain,{90,195,13,23,21}) &&
            is(194,OpLoad,{7,131,132}) && is(195,OpFNegate,{7,133,131}) &&
            is(196,OpExtInst,{7,134,57,GLSLstd450FAbs,130}) &&
            is(197,OpExtInst,{7,135,57,GLSLstd450Fma,133,134,29}) &&
            is(200,OpFMul,{7,138,137,121}) &&
            is(201,OpExtInst,{7,139,57,GLSLstd450Fma,82,101,138}) &&
            is(319,OpExtInst,{7,257,57,GLSLstd450Fma,245,256,240}) &&
            is(321,OpFDiv,{7,259,257,258});
    }
    bool upsamplePattern() const {
        using namespace spv;
        if(!is(48,OpDecorate,{16,DecorationDescriptorSet,1}) ||
           !is(49,OpDecorate,{16,DecorationBinding,0}) ||
           !is(89,OpConstant,{7,29,0x03aa2425}) || !is(90,OpConstant,{7,30,0x3f800000}) ||
           !is(159,OpCompositeExtract,{7,93,92,0}) || !is(195,OpLoad,{14,129,16}) ||
           !is(196,OpInBoundsAccessChain,{74,130,77,22}) ||
           !is(264,OpFDiv,{7,198,197,196})) return false;
        // The four chains must use the same depth, dp2, epsilon and numerator.
        for(auto [line,id]:std::array<std::pair<W,W>,4>{{{209,143},{224,158},{240,174},{256,190}}}) {
            if(!is(line,OpFunctionCall,{7,id,45,id-1,28}) ||
               !is(line+1,OpFSub,{7,id+1,93,id}) ||
               !is(line+2,OpExtInst,{7,id+2,56,GLSLstd450FAbs,id+1}) ||
               !is(line+3,OpFAdd,{7,id+3,id+2,29}) ||
               !is(line+4,OpFDiv,{7,id+4,30,id+3})) return false;
        }
        return true;
    }

    void smooth() {
        using namespace spv;
        constexpr W u=5,f=7,boolean=93,one=29,zero=30;
        copy(1,115);
        W eight=value(OpConstant,f,{0x41000000});
        W magnitude=value(OpConstant,u,{0x7fffffffu});
        W infinity=value(OpConstant,u,{0x7f800000});
        copy(116,146);
        copy(149,150); // threshold = cb8[1].y
        W bits=value(OpBitcast,u,{89});
        // Unsigned comparison excludes negative values, -0, Inf and NaNs.
        W eligible=value(OpULessThan,boolean,{bits,infinity});
        W check=next++,checked=next++;
        emit(OpSelectionMerge,{checked,SelectionControlMaskNone});
        emit(OpBranchConditional,{eligible,check,checked});
        emit(OpLabel,{check});
        // Only read the remaining uniforms where the long path is guaranteed.
        auto read=[&](W member,W lane){
            W ptr=value(OpAccessChain,90,{13,member,lane});
            return value(OpLoad,f,{ptr});
        };
        // R8 identity gives every tap +0 in G/B and 1 in A. The
        // sharpness FMA is (-scale)*abs(+0 - +0) + 1, exactly 1 for
        // either sign of every finite scale. Preserve NaN/Inf behavior.
        W sharp=value(OpBitcast,u,{read(22,21)});
        W absBits=value(OpBitwiseAnd,u,{sharp,magnitude});
        W match=value(OpULessThan,boolean,{absBits,infinity});
        for(W lane=21;lane<=24;++lane)
            match=value(OpLogicalAnd,boolean,{match,value(OpFOrdEqual,boolean,{read(23,lane),one})});
        emit(OpBranch,{checked});
        emit(OpLabel,{checked});
        W fast=value(OpPhi,boolean,{eligible,60,match,check});
        W decode=next++,decoded=next++;
        emit(OpSelectionMerge,{decoded,SelectionControlDontFlattenMask});
        emit(OpBranchConditional,{fast,decoded,decode});
        emit(OpLabel,{decode});
        copy(147,147);
        W center=value(OpFunctionCall,f,{46,86,27});
        emit(OpBranch,{decoded});
        emit(OpLabel,{decoded});
        emit(OpPhi,{f,87,zero,checked,center,decode});
        copy(151,164); // original ordered far test, stores and early return

        // Share every UV and implicit sample, in order. Separate only the
        // depth/alpha and denominator work from the ordered red accumulation.
        copy(166,183); copy(203,206); copy(222,229); copy(245,250);
        copy(266,271); copy(285,290); copy(304,307);
        W slow=next++,merge=next++;
        emit(OpSelectionMerge,{merge,SelectionControlDontFlattenMask});
        emit(OpBranchConditional,{fast,merge,slow});
        emit(OpLabel,{slow});
        copy(165,165);
        copy(184,199); copy(202,202); copy(207,219); copy(221,221);
        copy(230,242); copy(244,244); copy(251,263); copy(265,265);
        copy(272,282); copy(284,284); copy(291,301); copy(303,303);
        copy(308,318); copy(320,320);
        emit(OpBranch,{merge});
        emit(OpLabel,{merge});
        auto weight=[&](W original){return value(OpPhi,f,{one,94,original,slow});};
        W w0=weight(101),wm4=weight(137),wm3=weight(157),wm2=weight(180),wm1=weight(201);
        W wp1=weight(220),wp2=weight(239),wp3=weight(256);
        W den=value(OpPhi,f,{eight,94,258,slow});
        weighted(200,3,wm4); weighted(201,6,w0); weighted(220,6,wm3);
        weighted(243,6,wm2); weighted(264,6,wm1); weighted(283,6,wp1);
        weighted(302,6,wp2); weighted(319,6,wp3); weighted(321,4,den);
        copy(322,331);
    }
    void upsample() {
        using namespace spv;
        // The identity R8 input supplies +0 in both depth lanes. For
        // normalized depth all four reciprocal weights are finite, equal
        // and positive. The four parity products add to exactly 16.
        copy(1,119);
        W inv16=value(OpConstant,7,{0x3d800000});
        W limit=value(OpConstant,5,{0x3f800000});
        // Keep the five implicit samples, original UVs and far return.
        copy(120,204); copy(207,207); copy(215,218); copy(221,222);
        copy(233,236); copy(248,251); copy(254,254);
        W bits=value(OpBitcast,5,{93});
        W normal=value(OpULessThanEqual,62,{bits,limit});
        W quick=next++,slow=next++,merge=next++;
        emit(OpSelectionMerge,{merge,SelectionControlDontFlattenMask});
        emit(OpBranchConditional,{normal,quick,slow});
        emit(OpLabel,{quick});
        W sum=value(OpFMul,7,{152,155});
        sum=value(OpExtInst,7,{56,GLSLstd450Fma,141,138,sum});
        sum=value(OpExtInst,7,{56,GLSLstd450Fma,156,170,sum});
        sum=value(OpExtInst,7,{56,GLSLstd450Fma,188,185,sum});
        W result=value(OpFMul,7,{sum,inv16});
        emit(OpBranch,{merge});
        emit(OpLabel,{slow});
        copy(205,206); copy(208,214); copy(219,220); copy(223,232);
        copy(237,247); copy(252,253); copy(255,264);
        emit(OpBranch,{merge});
        emit(OpLabel,{merge});
        W red=value(OpPhi,7,{result,quick,198,slow});
        emit(OpStore,{20,red});
        copy(266,267);
    }
};
inline bool rewrite(Input src,bool smooth,Code& out) noexcept {
    try {
        Edit edit(src);
        if(!edit.index(smooth) || digest(src.data(),src.size_bytes()).data()!=(smooth?smoothId:upsampleId) ||
           !(smooth?edit.smoothingPattern():edit.upsamplePattern())) return false;
        if(smooth) edit.smooth(); else edit.upsample();
        if(!smooth)edit.dst[1]=0x00010500;
        edit.dst[3]=edit.next;
        out.swap(edit.dst);
        return true;
    } catch(...) {return false;}
}
}
