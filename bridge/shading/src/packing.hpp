#pragma once
#include "normal.hpp"
namespace probes {
// Each compact record holds the two nonnegative weights in [1/2,1] and
// two seven-bit indices. For larger scenes the writer stores an uncompressed
// pair in the second half of the same original 32-byte-per-pixel allocation.
// Both reader loads are replaced together, only within a single basic block.
bool shrink(std::vector<uint32_t>& v) {
    using namespace spv;
    W name=0,elem=0,array=0,floatT=0,uintT=0,f2=0,u2=0,one=0,zero=0,eight=0;
    W raw=0,typed=0,boolT=0,blockLabel=0,labels[2]={},oneU=0;
    W next=v[3];
    std::unordered_map<W,size_t> def;
    size_t functions=0,global=0,access[2]={},loads[2]={};
    for(size_t p=5;p<v.size();){
        auto t=&v[p];
        W k=t[0]>>16,op=t[0]&65535;
        if(!k || k>v.size()-p)return false;
        if(op==OpName && k==3 && !std::memcmp(t+2,"t25",4))name=t[1];
        if(op>=OpTypeVoid && op<=OpTypeForwardPointer && k>=2)def[t[1]]=p;
        if(op==OpTypeInt && k==4 && t[2]==32&&!t[3])uintT=t[1];
        if(op==OpLabel && k==2)blockLabel=t[1];
        if(op==OpTypeBool && k==2)boolT=t[1];
        if(op==OpTypeFloat && k==3 && t[2]==32)floatT=t[1];
        if(op==OpTypeVector && k==4 && t[3]==2){
            if(t[2]==uintT)u2=t[1];
            if(t[2]==floatT)f2=t[1];
        }
        if(op==OpConstant && k==4){
            if(t[1]==uintT && t[3]==1)oneU=t[2];
            if(t[1]==uintT && t[3]==0)zero=t[2];
            if(t[1]==uintT && t[3]==8)eight=t[2];
            if(t[1]==floatT && t[3]==0x3f800000)one=t[2];
        }
        if(op==OpVariable && k==4 && t[2]==name && t[3]==StorageClassStorageBuffer)global=p;
        if(op==OpFunction && !functions)functions=p;
        if((op==OpRawAccessChainNV||op==OpAccessChain) && k>=4 && t[3]==name) {
            W i=raw+typed;
            if(i>=2 || k<7 || p+k>=v.size())return false;
            labels[i]=blockLabel;
            if(op==OpRawAccessChainNV)++raw;else ++typed;
            access[i]=p;loads[i]=p+k;
            const W* read=t+k;
            if(p+k+4>v.size() || (read[0]&65535)!=OpLoad || (read[0]>>16)<4 || read[1]!=f2 || read[3]!=t[2])return false;
        }
        p+=k;
    }
    if(!name||!functions||!global||!floatT||!uintT||!f2||!zero||!one||raw+typed!=2)return false;
    auto firstOffset=v[access[0]+6],secondOffset=v[access[1]+6];
    if(firstOffset!=zero && secondOffset==zero){std::swap(access[0],access[1]);std::swap(loads[0],loads[1]);}
    if(v[access[0]+6]!=zero || v[access[1]+6]==zero)return false;
    if(!labels[0] || labels[0]!=labels[1] || !oneU || !boolT || (raw && typed))return false;
    const W* a=&v[access[0]];
    const W* b=&v[access[1]];
    if(a[5]!=b[5]||a[1]!=b[1])return false;
    if(typed) {
        size_t pointer=def.at(v.at(global+1));
        size_t block=def.at(v.at(pointer+3));
        array=v.at(block+2);
        elem=v.at(def.at(array)+2);
    }else if(!eight)return false;
    std::vector<W> edit(v.begin(),v.begin()+5);
    auto emit=[&](Op op,std::initializer_list<W> args){
        edit.push_back(((args.size()+1u)<<16)|op);
        edit.insert(edit.end(),args);
    };
    W shifts=next++,masks=next++,bases=next++,escape=next++;
    W merge=next++;
    auto first=std::min(access[0],access[1]);
    // Never redirect loop branches from a header to a new block.
    for(size_t p=first;p<v.size()&&(v[p]&65535)!=OpLabel;p+=v[p]>>16)
        if((v[p]&65535)==OpLoopMerge)return false;
    for(size_t p=5;p<v.size();) {
        auto t=&v[p];W k=t[0]>>16,op=t[0]&65535;
        if(p==functions){
            if(!u2) {u2=next++;emit(OpTypeVector,{u2,uintT,2});}
            auto splat=[&](W id,W n){W c=next++;emit(OpConstant,{uintT,c,n});emit(OpConstantComposite,{u2,id,c,c});};
            emit(OpConstant,{uintT,escape,0x3dffffffu});
            splat(shifts,25u);splat(masks,0x1ffffffu);splat(bases,0x3e000000u);
        }
        if(typed && op==OpTypeStruct && t[1]==elem){
            emit(OpTypeStruct,{elem,f2});
        }else if(typed && op==OpMemberDecorate && t[1]==elem && t[2]==1){
        }else if(p==first){
            // Reuse the original pointer and memory operands, including the
            // NV raw access robustness mode and any alignment decoration.
            auto fetch=[&](W offset){
                auto pos=edit.size();
                edit.insert(edit.end(),a,a+(a[0]>>16));
                W ptr=next++;
                edit[pos+2]=ptr;
                if(raw)edit[pos+4]=eight;
                edit[pos+5]=offset;edit[pos+6]=zero;
                const W* read=&v[loads[0]];
                pos=edit.size();
                edit.insert(edit.end(),read,read+(read[0]>>16));
                W value=next++;
                edit[pos+2]=value;edit[pos+3]=ptr;
                return value;
            };
            W f=fetch(a[5]),u=next++,key=next++,isSpill=next++;
            emit(OpBitcast,{u2,u,f});
            emit(OpCompositeExtract,{uintT,key,u,0});
            emit(OpIEqual,{boolT,isSpill,key,escape});
            W slow=next++,fast=next++;
            emit(OpSelectionMerge,{merge,SelectionControlDontFlattenMask});
            emit(OpBranchConditional,{isSpill,slow,fast});
            emit(OpLabel,{slow});
            W address=next++,tailAddress=next++;
            emit(OpCompositeExtract,{uintT,address,u,1});
            emit(OpIAdd,{uintT,tailAddress,address,oneU});
            W wideId=fetch(address),wideWeight=fetch(tailAddress);
            emit(OpBranch,{merge});
            emit(OpLabel,{fast});
            W ids=next++,xy=next++,lower=next++,bits=next++,w=next++,x=next++,y=next++,tail=next++,zw=next++;
            emit(OpShiftRightLogical,{u2,ids,u,shifts});
            emit(OpConvertUToF,{f2,xy,ids});
            emit(OpBitwiseAnd,{u2,lower,u,masks});
            emit(OpBitwiseOr,{u2,bits,lower,bases});
            emit(OpBitcast,{f2,w,bits});
            emit(OpCompositeExtract,{floatT,x,w,0});
            emit(OpCompositeExtract,{floatT,y,w,1});
            emit(OpFSub,{floatT,tail,one,y});
            emit(OpCompositeConstruct,{f2,zw,x,tail});
            emit(OpBranch,{merge});
            emit(OpLabel,{merge});
            emit(OpPhi,{f2,v[loads[0]+2],wideId,slow,xy,fast});
            emit(OpPhi,{f2,v[loads[1]+2],wideWeight,slow,zw,fast});
        }else if(p!=loads[0] && p!=loads[1] && p!=access[0] && p!=access[1]){
            size_t pos=edit.size();edit.insert(edit.end(),t,t+k);
            if(typed && op==OpDecorate && k==4 && t[1]==array && t[2]==DecorationArrayStride)edit.back()=8;
            if(op==OpPhi)for(size_t i=4;i<k;i+=2)
                if(edit[pos+i]==labels[0])edit[pos+i]=merge;
        }
        p+=k;
    }
    edit[3]=next;
    v.swap(edit);return true;
}
Match readers(const W *code,size_t n,std::vector<W>& result,bool coarse=false) {
    auto m=normalReaders(code,n,result,coarse);
    if(m==Match::compact && !shrink(result))return Match::incompatible;
    return m;
}
}
