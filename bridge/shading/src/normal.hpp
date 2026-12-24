#pragma once
#include <spirv/unified1/spirv.hpp>
#include <vector>
#include <unordered_map>
#include <cstdint>
#include <cstring>
#include <algorithm>
namespace probes {
using W = uint32_t;
// Verify every such module against the disassembler/validator in test builds.
enum class Match { none, incompatible, compact };
inline bool namesProbe(const W* code,size_t n) {
    if (!code || n<8 || code[0]!=spv::MagicNumber) return false;
    for (size_t p=5;p<n;) {
        const auto count=code[p]>>16, op=code[p]&65535;
        if (!count || count>n-p || op==spv::OpFunction) break;
        if (op==spv::OpName && count==3 && !std::memcmp(code+p+2,"t25",4)) return true;
        p+=count;
    }
    return false;
}
Match normalReaders(const W *code,size_t n,std::vector<W>& result,bool coarse=false) {
    using namespace spv;
    if(!code || n<8 || code[0]!=MagicNumber || !code[3] || (!coarse && code[3]>65536))return Match::none;
    W name=0;
    for(size_t p=5;p<n;){
        W k=code[p]>>16, op=code[p]&0xffff;
        if(!k || k>n-p) return Match::incompatible;
        if(op==OpName && k==3 && !std::memcmp(&code[p+2],"t25",4)){
            if(name)return Match::incompatible;
            name=code[p+1];
        }
        if(op==OpFunction) break;
        p+=k;
    }
    if(!name)return Match::none;
    auto bad=Match::incompatible;
    if(name>=code[3] || code[3]>~0u-64)return bad;
    std::unordered_map<W,size_t> def;
    W u32=0,one=0,eight=0,sixteen=0,index=0,vec=0,raw=0,structAccess=0;
    bool descriptor=false,readonly=false,entry=false;
    size_t read[2]={},declaration=0,functions=0;
    auto type=[&](W id,Op op,W count) -> const W* {
        auto it=def.find(id);
        if(it==def.end())return nullptr;
        auto t=&code[it->second];
        return (t[0]==((count<<16)|op))?t:nullptr;
    };
    auto value=[&](W x) -> W {
        auto t=type(x,OpConstant,4);
        return (t && u32 && t[1]==u32) ? t[3] : ~0u;
    };
    for(size_t p=5;p<n;){
        auto t=&code[p];
        W k=t[0]>>16, op=t[0]&0xffff;
        if(!k || k>n-p) return bad;
        if(op==OpFunction && !functions)functions=p;
        if((op>=OpTypeVoid && op<=OpTypeForwardPointer) || op==OpConstant){
            W j=op==OpConstant?2:1;
            if(k<=j || t[j]>=code[3])return bad;
            def[t[j]]=p;
        }
        if(op==OpTypeInt && k==4 && t[2]==32u && t[3]==0)u32=t[1];
        if(op==OpConstant && k==4 && t[1]==u32){
            if(t[3]==1)one=t[2];
            if(t[3]==8)eight=t[2];
            if(t[3]==16)sixteen=t[2];
        }
        if(op==OpVariable && k==4 && t[2]==name && t[3]==StorageClassStorageBuffer)declaration=p;
        if(op==OpDecorate && k>=3 && t[1]==name){
            if(t[2]==DecorationDescriptorSet && k==4 && (coarse || t[3]==1))descriptor=true;
            if(t[2]==DecorationNonWritable)readonly=true;
        }
        if(op==OpEntryPoint && k>=3 && t[1]==ExecutionModelFragment)entry=true;
        if(op==OpArrayLength && k>=4 && t[3]==name)return bad;
        if((op==OpRawAccessChainNV||op==OpAccessChain) && k>=4 && t[3]==name){
            auto ptr=type(t[1],OpTypePointer,4);
            if(!ptr || ptr[2]!=StorageClassStorageBuffer)return bad;
            auto v=type(ptr[3],OpTypeVector,4);
            if(!v || v[3]!=2 || !type(v[2],OpTypeFloat,3) || type(v[2],OpTypeFloat,3)[2]!=32)return bad;
            if(k<7 || (index && index!=t[5]) || (vec && vec!=v[1]))return bad;
            vec=v[1];index=t[5];
            W pos=0;
            if(op==OpRawAccessChainNV) {
                if(k!=8||t[7]!=RawAccessChainOperandsRobustnessPerElementNVMask||value(t[4])!=32)return bad;
                pos=value(t[6]);
                if(pos!=0 && pos!=16)return bad;
                pos/=16;
                ++raw;
            }else{
                if(k!=7||value(t[4])!=0)return bad;
                pos=value(t[6]);
                if(pos!=0 && pos!=2)return bad;
                pos/=2;
                ++structAccess;
            }
            if(read[pos])return bad;
            read[pos]=p;
        }
        p+=k;
    }
    if(!read[0]||!read[1]||!entry||!readonly||!descriptor||!declaration||!u32 || !vec || !index)return bad;
    if(raw==2){
        if(!sixteen || !functions) return bad;
        bool synthesize=!eight;
        if(synthesize)eight=code[3];
        result.assign(code,code+n);
        result[read[0]+4]=result[read[1]+4]=sixteen;
        result[read[1]+6]=eight;
        if (synthesize) {
            ++result[3];
            result.insert(result.begin()+functions,{(4u<<16)|OpConstant,u32,eight,8u});
        }
        return Match::compact;
    }
    if(structAccess!=2 || !one)return bad;
    auto ptr=type(code[declaration+1],OpTypePointer,4);
    if(!ptr || ptr[2]!=StorageClassStorageBuffer)return bad;
    auto block=type(ptr[3],OpTypeStruct,3);
    if(!block)return bad;
    auto array=type(block[2],OpTypeRuntimeArray,3);
    if(!array)return bad;
    auto element=type(array[2],OpTypeStruct,6);
    if(!element || element[2]!=vec || element[4]!=vec || element[3]!=element[5])return bad;
    auto padding=type(element[3],OpTypeVector,4);
    if(!padding || padding[2]!=u32 || padding[3]!=2)return bad;
    unsigned members=0,strides=0;
    std::vector<W> edit(code,code+5);
    for(size_t p=5;p<n;){
        auto t=&code[p];
        W k=t[0]>>16, op=t[0]&0xffff;
        if(t==element){
            edit.insert(edit.end(),{(4u<<16)|OpTypeStruct,element[1],vec,vec});
        }else if(op==OpMemberDecorate && k>=3 && t[1]==element[1]){
            if(k!=5 || t[2]>=4 || t[3]!=DecorationOffset || t[4]!=8u*t[2])return bad;
            members|=1u<<t[2];
            if(t[2]<2) edit.insert(edit.end(),t,t+k);
        }else{
            if(op==OpMemberName && k>=2 && t[1]==element[1])return bad;
            if(op==OpTypeRuntimeArray && t!=array && k==3 && t[2]==element[1])return bad;
            if(op==OpTypeStruct && k>=2 && t!=block && std::find(t+2,t+k,array[1])!=t+k)return bad;
            edit.insert(edit.end(),t,t+k);
            if(op==OpDecorate && k==4 && t[1]==array[1] && t[2]==DecorationArrayStride){
                if(t[3]!=32)return bad;
                ++strides;edit.back()=16;
            }
            if(read[1]==p) edit.back()=one;
        }
        p+=k;
    }
    if(members!=15 || strides!=1)return bad;
    result=std::move(edit);
    return Match::compact;
}
}
