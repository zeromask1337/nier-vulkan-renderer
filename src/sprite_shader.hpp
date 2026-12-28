#pragma once
#include "particle_work.hpp"
#include <algorithm>

namespace nvr::sprite_shader {
using W=uint32_t;
using Code=std::vector<W>;
using Input=std::span<const W>;

// Each corner carries the same R32_UINT. In these exact modules vertex
// attributes occupy 0 and 1 and the inter-stage varyings occupy 1 and 2.
inline constexpr W location=3;
inline constexpr std::string_view clipped=
    "64a11883869f4fe45f5cdfb3fb906701687219acd6523be5b089a341aec79702";
inline constexpr std::array<std::string_view,4> fragments{
    particle_work::sprite,
    "ad699ec97d002f8e6a9a2851ebff69db6397257656abecbc7c95eaf5d137b1bc",
    "3615631b41e32d1a5dc30c6bbde96d1a665ad27566c4056e0930313045e1d3b7",
    "af7ed384e243b6d3dde696cd20f388ac933f922ab1598eda9aaedd3eab440407",
};

// The batch builder must establish that both cb1.x values agree per sprite.
// Retain the original SSA result IDs, t27 lookups, clip, depth and derivative
// instructions and pipeline layout. Publish only a complete matching pair.
inline bool rewrite(Input vs,Input fs,Code& outVS,Code& outFS) noexcept try {
    using namespace spv;
    if(&outVS==&outFS || vs.size()<6 || fs.size()<6 ||
       vs[3]!=252 || (fs[3]!=387 && fs[3]!=401) ||
       digest(vs.data(),vs.size_bytes()).data()!=clipped)return false;
    const auto sha=digest(fs.data(),fs.size_bytes());
    if(std::find(fragments.begin(),fragments.end(),std::string_view(sha.data()))==fragments.end())
        return false;
    auto edit=[](Input src,bool vertex,Code& dst) {
        const W scalar=vertex?5:7,selector=vertex?68:115;
        const W zero=vertex?29:37;
        const std::array<W,10> read{
            (6u<<16)|OpAccessChain,vertex?69u:116u,vertex?70u:117u,vertex?12u:17u,zero,zero,
            (4u<<16)|OpLoad,scalar,selector,vertex?70u:117u};
        const W ptr=src[3],input=ptr+1,outPtr=ptr+2,output=ptr+3;
        dst.reserve(src.size()+32);
        dst.insert(dst.end(),src.begin(),src.begin()+5);
        dst[3]+=vertex?4:2;
        bool entry=false,decorated=false,declared=false,replaced=false;
        for(size_t p=5;p<src.size();) {
            const W n=src[p]>>16,op=src[p]&65535;
            if(!n || n>src.size()-p)return false;
            if(op==OpEntryPoint) {
                if(entry || n<4 || src[p+1]!=(vertex?ExecutionModelVertex:ExecutionModelFragment))
                    return false;
                entry=true;
                dst.push_back(((n+(vertex?2:1))<<16)|op);
                dst.insert(dst.end(),src.begin()+p+1,src.begin()+p+n);
                dst.push_back(input);
                if(vertex)dst.push_back(output);
                p+=n;
                continue;
            }
            if(op==OpDecorate && !decorated) {
                decorated=true;
                dst.insert(dst.end(),{(4u<<16)|OpDecorate,input,DecorationLocation,location,
                                      (3u<<16)|OpDecorate,vertex?output:input,DecorationFlat});
                if(vertex)dst.insert(dst.end(),{(4u<<16)|OpDecorate,output,DecorationLocation,location});
            }
            if(op==OpFunction && !declared) {
                declared=true;
                dst.insert(dst.end(),{(4u<<16)|OpTypePointer,ptr,StorageClassInput,scalar,
                                      (4u<<16)|OpVariable,ptr,input,StorageClassInput});
                if(vertex)dst.insert(dst.end(),{
                    (4u<<16)|OpTypePointer,outPtr,StorageClassOutput,scalar,
                    (4u<<16)|OpVariable,outPtr,output,StorageClassOutput});
            }
            if(op==OpAccessChain && src.size()-p>=read.size() &&
               std::equal(read.begin(),read.end(),src.begin()+p)) {
                if(replaced || !declared)return false;
                replaced=true;
                dst.insert(dst.end(),{(4u<<16)|OpLoad,scalar,selector,input});
                if(vertex)dst.insert(dst.end(),{(3u<<16)|OpStore,output,selector});
                p+=read.size();
                continue;
            }
            dst.insert(dst.end(),src.begin()+p,src.begin()+p+n);
            p+=n;
        }
        return entry && decorated && declared && replaced;
    };
    Code vertex,pixel;
    if(!edit(vs,true,vertex) || !edit(fs,false,pixel))return false;
    outVS.swap(vertex);
    outFS.swap(pixel);
    return true;
} catch(...) {return false;}
}
