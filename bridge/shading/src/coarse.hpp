#pragma once
#include "packing.hpp"
#include "r26.hpp"

namespace probes {
// Input is exclusively the compact block emitted by shrink(), after the
// optional reach and SHA-pinned material edits. Keep sparse IDs sparse.
inline bool coarsen(std::vector<W>& v,unsigned mode) {
    using namespace spv;
    if(!mode || mode>3 || v.size()<6 || v[0]!=MagicNumber || !v[3] || v[3]>~0u-32)return false;
    using Inst=const W*;
    std::vector<Inst> rows;
    std::unordered_map<W,size_t> defs;
    W name=0,cb=0,coord=0,glsl=0,uintT=0,one=0;
    size_t functions=0,site=0,count=0;
    bool binding=false;
    for(size_t p=5;p<v.size();){
        Inst t=&v[p];
        W k=t[0]>>16,op=t[0]&65535;
        if(!k || k>v.size()-p)return false;
        if(op==OpName && k==3 && !memcmp(t+2,"t25",4))name=t[1];
        if(op==OpName && k==4 && !memcmp(t+2,"cb12",5))cb=t[1];
        if(op==OpDecorate && k==4 && t[1]==name && t[2]==DecorationBinding)binding=true;
        if(op==OpDecorate && k==4 && t[2]==DecorationBuiltIn && t[3]==BuiltInFragCoord)coord=t[1];
        if(op==OpExtInstImport && k==6 && !memcmp(t+2,"GLSL.std.450",13))glsl=t[1];
        if(op==OpTypeInt && k==4 && t[2]==32 && !t[3])uintT=t[1];
        if(op==OpConstant && k==4 && t[1]==uintT && t[3]==1)one=t[2];
        if(op==OpFunction && !functions)functions=rows.size();
        if((op==OpRawAccessChainNV || op==OpAccessChain) && k>=7 && t[3]==name){
            if(!count++)site=rows.size();
        }
        switch(op){
        case OpTypePointer: if(k==4)defs[t[1]]=rows.size();break;
        case OpConstant: case OpVariable: case OpLoad: case OpAccessChain:
        case OpIAdd: case OpIMul: case OpFunctionCall: case OpFunction:
        case OpFOrdGreaterThan: case OpExtInst: case OpConvertFToU: case OpSelect:
            if(k>=3)defs[t[2]]=rows.size();
            break;
        }
        rows.push_back(t);p+=k;
    }
    if(!name || !binding || !cb || !coord || !glsl || !one || !uintT || !functions ||
       count!=3 || site<=functions || site+19>=rows.size())return false;
    auto is=[](Inst t,Op op,W n){return t && t[0]==((n<<16)|op);};
    auto get=[&](W id,Op op,W n)->Inst{
        auto i=defs.find(id);
        return i!=defs.end() && is(rows[i->second],op,n)?rows[i->second]:nullptr;
    };
    auto literal=[&](W id,W bits){
        auto t=get(id,OpConstant,4);return t && t[3]==bits;
    };
    // Prove U(f) = f > 4294967040 ? UINT_MAX : uint(NMax(f,0)).
    auto source=[&](W id)->Inst{
        W arg=0,param=0;
        Inst sel=get(id,OpSelect,6);
        if(auto call=get(id,OpFunctionCall,5)){
            if(call[1]!=uintT || !get(call[3],OpFunction,5))return nullptr;
            size_t j=defs.at(call[3]);
            if(j+8>=rows.size() || !is(rows[j+1],OpFunctionParameter,3) ||
               !is(rows[j+2],OpLabel,2) || !is(rows[j+6],OpSelect,6) ||
               !is(rows[j+7],OpReturnValue,2) || !is(rows[j+8],OpFunctionEnd,1) ||
               rows[j+7][1]!=rows[j+6][2])return nullptr;
            arg=call[4];param=rows[j+1][2];sel=rows[j+6];
        }
        if(!sel || sel[1]!=uintT || !literal(sel[4],~0u))return nullptr;
        auto cmp=get(sel[3],OpFOrdGreaterThan,5),cvt=get(sel[5],OpConvertFToU,4);
        if(!cmp || !cvt || !literal(cmp[4],0x4f7fffff) || (param && cmp[3]!=param))return nullptr;
        auto mx=get(cvt[3],OpExtInst,7);
        if(!mx || mx[3]!=glsl || mx[4]!=GLSLstd450NMax || mx[5]!=cmp[3] || !literal(mx[6],0))return nullptr;
        auto load=get(arg?arg:cmp[3],OpLoad,4);
        if(!load)return nullptr;
        if(auto a=get(load[3],OpAccessChain,5))return a;
        return get(load[3],OpAccessChain,6);
    };
    auto t=rows.data()+site;
    auto add=get(t[0][5],OpIAdd,5);
    if(!add || add[1]!=uintT)return false;
    W x=add[3],product=add[4];
    if(!get(product,OpIMul,5))std::swap(x,product);
    auto mul=get(product,OpIMul,5);
    if(!mul || mul[1]!=uintT)return false;
    W y=mul[3],width=mul[4];
    auto a=source(x),b=source(y),c=source(width);
    if(b && b[3]==cb){std::swap(b,c);std::swap(y,width);}
    auto pixel=[&](Inst p,W lane){
        return is(p,OpAccessChain,5) && p[3]==coord && literal(p[4],lane);
    };
    if(!pixel(a,0) || !pixel(b,1) || !is(c,OpAccessChain,6) || c[3]!=cb ||
       !literal(c[4],1) || !literal(c[5],0))return false;
    auto var=get(cb,OpVariable,4);
    auto ptr=var?get(var[1],OpTypePointer,4):nullptr;
    if(!ptr || ptr[2]!=StorageClassUniform ||
       !std::any_of(rows.begin(),rows.begin()+functions,[&](Inst p){
           return is(p,OpMemberDecorate,5) && p[1]==ptr[3] && p[2]==1 && p[3]==DecorationOffset && p[4]==8;
       }))return false;

    // The spill branch is untouched. Insert a nested selection on the
    // non-spill edge, retaining the old fast label as its merge so that
    // the outer Phi predecessors and all other index users remain valid.
    if((t[1][0]&65535)!=OpLoad || (t[1][0]>>16)<4 || t[1][3]!=t[0][2] ||
       !is(t[2],OpBitcast,4) || t[2][3]!=t[1][2] ||
       !is(t[3],OpCompositeExtract,5) || t[3][3]!=t[2][2] || t[3][4] ||
       !is(t[4],OpIEqual,5) || t[4][3]!=t[3][2] || !literal(t[4][4],0x3dffffff) ||
       !is(t[5],OpSelectionMerge,3) || !is(t[6],OpBranchConditional,4) ||
       t[6][1]!=t[4][2] || !is(t[15],OpLabel,2) || t[6][3]!=t[15][1] ||
       !is(t[16],OpShiftRightLogical,5) || t[16][3]!=t[2][2] ||
       !is(t[18],OpBitwiseAnd,5) || t[18][3]!=t[2][2])return false;
    W next=v[3],edge=next,mask=0,shift=0,check=0,fetch=0,decoded=0;
    std::vector<W> out(v.begin(),v.begin()+5);
    auto emit=[&](Op op,std::initializer_list<W> args){
        out.push_back(((args.size()+1)<<16)|op);out.insert(out.end(),args);
    };
    auto binary=[&](Op op,W l,W r){
        W id=next++;emit(op,{uintT,id,l,r});return id;
    };
    auto copy=[&](Inst p){
        auto pos=out.size();out.insert(out.end(),p,p+(p[0]>>16));return pos;
    };
    for(size_t j=0;j<rows.size();++j){
        if(mode>1 && j==functions){
            edge=next++;mask=next++;check=next++;fetch=next++;decoded=next++;
            emit(OpConstant,{uintT,edge,0x3cffffff});
            emit(OpConstant,{uintT,mask,0x0fffffff});
            if(mode==2){shift=next++;emit(OpConstant,{uintT,shift,28});}
        }
        if(j==site){
            W col=binary(OpShiftRightLogical,x,one),row=binary(OpShiftRightLogical,y,one);
            W pitch=binary(OpShiftRightLogical,binary(OpIAdd,width,one),one);
            W index=binary(OpIAdd,col,binary(OpIMul,row,pitch));
            auto pos=copy(t[0]);out[pos+5]=index;
        }else if(mode>1 && j==site+6){
            auto pos=copy(t[6]);out[pos+3]=check;
        }else if(mode>1 && j==site+15){
            W test=next++,word=next++,u2=t[2][1],fast=t[15][1];
            emit(OpLabel,{check});
            emit(OpIEqual,{t[4][1],test,t[3][2],edge});
            emit(OpSelectionMerge,{fast,SelectionControlDontFlattenMask});
            emit(OpBranchConditional,{test,fetch,fast});
            emit(OpLabel,{fetch});
            emit(OpCompositeExtract,{uintT,word,t[2][2],1});
            W dx=binary(OpBitwiseAnd,x,one),dy=binary(OpBitwiseAnd,y,one);
            W lane=binary(OpIAdd,dx,binary(OpShiftLeftLogical,dy,one));
            W selector=lane;
            if(mode==2){
                W bits=binary(OpShiftRightLogical,word,binary(OpIAdd,shift,lane));
                selector=binary(OpBitwiseAnd,bits,one);
            }
            W index=binary(OpIAdd,binary(OpBitwiseAnd,word,mask),selector);
            W pointer=next++,value=next++,bits=next++;
            auto pos=copy(t[0]);out[pos+2]=pointer;out[pos+5]=index;
            pos=copy(t[1]);out[pos+2]=value;out[pos+3]=pointer;
            emit(OpBitcast,{u2,bits,value});
            emit(OpBranch,{fast});
            emit(OpLabel,{fast});
            emit(OpPhi,{u2,decoded,t[2][2],check,bits,fetch});
        }else{
            auto pos=copy(rows[j]);
            if(mode>1 && (j==site+16 || j==site+18))out[pos+3]=decoded;
        }
    }
    out[3]=next;
    if(out[1]==0x10600)nier::r26::spirv15(out);
    v.swap(out);
    return true;
}
}
