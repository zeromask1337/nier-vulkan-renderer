#pragma once
#include "scan.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <stdexcept>

// Edits are applied to a private, already packed reader. The SHA pins the
// complete profile, light exclusions, cube aliasing, centroid and reach pass.
namespace nier::r26 {
using namespace spv;
using scan::Code;
using scan::W;
inline unsigned mode() noexcept {
    const char* s=std::getenv("NIER_R26_FAST");
    if(!s)return 6;
    if(!std::strcmp(s,"2"))return 2;
    if(!std::strcmp(s,"4"))return 4;
    if(!std::strcmp(s,"6"))return 6;
    return 0;
}
struct Material {const char* sha; unsigned rank;};
inline constexpr Material audited[]={
    {"5440af0d4ffb4e57ba4ddad10df9ae2236661a0b904fd909167fd62146177ad5",1},
    {"2be084c27edc9378c98bb6624a3ce6b3e169c149f4fbdc6c882f411ea8c101f0",2},
    {"a144ee3bb73a1670adacd6693631ebd89bdf2929511d75dece3e4fbeaa85d0ac",3},
    {"0b299c8f53833e8fe6931ba40f5956bea8faf65ff70979fc8c1ee6f4a881257a",4},
    {"230ecf409759b8f7cd0487a208db211ee97f7c95e98167df54da5df6b46fefb2",4},
    {"b017388602d8fc40560bf3530267c7e56a1b75f19a222f87714e18b43737f215",5},
    {"d1839adad3bc16bfd294ebda4f2c12ebec86406a06e04ebd896f522dcec519c7",6},
    {"c74129029827c600d864a38b818ea9b2d06e4f2a40a16b0aade2c1a0f22c60a5",7},
    {"2ba4ef9f6e5dc1fb8e8fd122f4e611cace327bd9bd80aab96b3d60071ae3e981",8},
    {"cce301e3916b1dce260c73f14cd6098d204326c9f34fd1f015fec28e57fb1ef1",8},
    {"56ada62f609e23e8204724e4c455d4c4a0b84536fb2bf74e5efd676ebd429a6c",9},
    {"450a13f4ca67d85bf8a1aa493bbe5e5a0eed600b9c02df8f2f0e4bd349316735",9},
    {"220ae018589263635cb32058854cd026b8235e8d0b1ca85ca630e24da1ce18eb",10},
    {"2196d1f44bcdd8ffae6d2398e861d6ae5e4c28c8fd2f99d9d1f2b045b727c8b2",10},
    // Direct HDR compact readers already have centroid inputs. They
    // bypass the separate reach pass. Rank 4 shares its BP key.
    {"f78f91154edf0c878d14ab01cc5f4d362e9cde3af3d8d358e13e87ab78713ad8",1},
    {"92127bf80e577ea155c4ed1b25df3e7d8e7a6af40b1484c767133914e0d3153e",2},
    {"2532c387b2743a5165d07c1a3f62be63984e78a21b54f006c6a00889918263aa",3},
    {"f9796947b18e44619dafd299bcff9cb26c11af0fe10a3e634284821224a0d120",5},
    {"8b94bd6a0987d177fe0ad4b30f4cfd3765b56e61c96323e1533485a0ac3eb8dc",6},
    {"a131b3657a9524d6fa8e59849e3e8dcc39b0b05d0db1d681dd27419b3632644e",7},
    {"826bfdc7c0602e2e258b0111269f92988d4438bc6636e05b17e9da1e9daa40c4",8},
    {"5e55ffc1d2092777eced4b004ce129f035e9d45a6a7823ce0f409d76e365e3d2",9},
    {"4a2f6f762d60a0a99217823a85555fca1da4c9e0e5415237aa01d81a51050002",10},
};
// Exact compact keys after reach and before coarsening. The two columns
// differ only in interpolation decorations. Never lower the 1x interface.
struct Zone { const char *centroid, *single; unsigned excluded; };
inline constexpr Zone zones[]={
    // 83ab8d22, excluded light lists (point = 1, spot = 2)
    {"70d3971b9095dbe1823ca0ad35dec433a183c4320cf122e2ebc359c593210f58",
     "e0d00fc04a845edebea70dd339f716b2b2c0b61a7e0714cc2afacce0a293feca", 2},
    // 90e10074, excluded light lists (point = 1, spot = 2)
    {"217b4f0469f8029e7a7e4fc438d6f4fefce573500d1220880af3e9faef7ad7d0",
     "594ef9a9987400e5a7895278305edb4b393c09f072813339fad248c2f7ed437e", 1},
    // c448d979, excluded light lists (point = 1, spot = 2)
    {"2ff8b5a2c3fef66701f5955f470616fc9f7c5fff6569221be686265425dca831",
     "a2477c6c63503baee0212cd31ae6fae7025164fc93eb7d6124664eaab419d10e", 0},
    // 4882f692, excluded light lists (point = 1, spot = 2)
    {"518e2404e84e836bf5bbd9981033fe21d7f5e9f1868d1fe9e21409e8ce629a6a",
     "b4b19b0b51a32d9da49fe691dc44f00903769be57c0361560c3b070136d0ded4", 0},
    // d724cade, excluded light lists (point = 1, spot = 2)
    {"ae8fb141e48d96f2ea3785f8b3b7a4f34b12160e6ff496087bba2e5c75b64b56",
     "ec23308ba6b514a11da114b2f3b11d134bc189fe62a63a90cea9dc7f1cc4ea3a", 3},
};
// Verified against the corresponding v3.1 compact module after converting
// a scratch copy to centroid. The single-sample shader keeps its Sample ABI.
inline constexpr Material singles[]={
    {"3bfc65d62a7f4fab3031c0a29ef98f0c97c7e97215763cca7ec82ff41ba9fbea",1},
    {"781d79e3311a2f5d549f88f66cb4a381d002c9269a499a0691d4103d93ca7b8f",2},
    {"8157f6b5983bf66026e9cc1c4aa71a8bda2e89361665d65c13b544d77efa457d",3},
    {"229d22f53ad2190d3bab833b384a7efc35ebe24885b9e8e9c8b012db61a754f5",4},
    {"56419e8f26325220a52a39ba6e72c2c25b98bb7b3e51fd340e892b248136d4d2",4},
    {"717965d8806822675673e324f532e4ec5a03b3fe81063224b51075db1ec2aa2e",5},
    {"e5d4dafef124073ffb23a20def132aaec85e2235b73938ac6e2d74ba7041f7d6",6},
    {"2700727237b551945dc1bc8f82ae3d7f30ee89af31127093365287656f602867",7},
    {"e7065ef1f5ee631dccf17ae6628ee36ad0608de79ebd8480908186aa205d1198",8},
    {"105ff19d4856b39206b7f799d925aaa25e15a2a5cb6576ff47c0f02123bdf729",8},
    {"68f23a34e0e7214e9f6b0f7fad923db068ed9ff5bef3c15d605ac2cff733c246",9},
    {"1fdec469b2359314fc553b819f4bac059424d1e945147d4798f69451bc07fa33",9},
    {"4dc852ef1972b5394e4f223c37ae78db0c6202289a2187e2135191d63502bc61",10},
    {"e2939264f7a367f9661ee6965628e9a22f9a767807a475c5fcf6206ac668f228",10},
};
struct Edit {
    // One slot per original instruction. Prefixes and replacement operands
    // are separate so multiple bits can use the same verified ID space.
    struct Row {
        Code inst,prefix;
        W label;
        bool drop=false;
        W op() const {return inst[0]&65535;}
        W operator[](size_t i) const {return inst.at(i);}
        void emit(Op op,std::initializer_list<W> args){
            prefix.push_back((W(args.size()+1)<<16)|op);
            prefix.insert(prefix.end(),args);
        }
    };
    std::vector<Row> rows;
    std::vector<size_t> def;
    W next,boolean=0,zero=0,one=0,small=0,big=0,half=0,two=0;
    size_t functions=0;
    std::array<size_t,2> loops{};
    unsigned rank;
    unsigned excluded;
    explicit Edit(const Code& c,unsigned r,unsigned skip=0):def(c[3]),next(c[3]),rank(r),excluded(skip){
        W label=0;
        unsigned loop=0;
        for(size_t p=5;p<c.size();){
            const auto* a=c.data()+p;
            W n=a[0]>>16,op=a[0]&65535;
            if(!n || n>c.size()-p)throw std::out_of_range("instruction");
            if(op==OpTypeBool)boolean=a[1];
            if(op==OpConstant && a[1]==7){
                if(!a[3])zero=a[2];
                if(a[3]==0x3f800000)one=a[2];
            }
            if(op==OpFunction && !functions)functions=rows.size();
            if(op==OpLabel)label=a[1];
            if(op==OpLoopMerge)loops.at(loop++)=rows.size();
            if(op==OpLabel)def.at(a[1])=rows.size();
            if(op==OpConstant || (functions && n>=3 && op!=OpStore && op!=OpBranchConditional &&
                op!=OpLoopMerge && op!=OpSelectionMerge))def.at(a[2])=rows.size();
            rows.push_back({Code(a,a+n),{},label});
            p+=n;
        }
        if(loop!=2 || !functions || !boolean || !zero || !one)throw std::out_of_range("shape");
    }
    Row& id(W v){return rows.at(def.at(v));}
    W literal(W bits){
        W n=next++;
        rows.at(functions).emit(OpConstant,{7,n,bits});
        return n;
    }
    W value(Row& row,Op op,W a,W b){
        W n=next++;
        row.emit(op,{op==OpFMul?7u:boolean,n,a,b});
        return n;
    }
    void move(size_t start,size_t end,Row& to){
        for(size_t j=start;j<end;++j){
            auto& r=rows.at(j);
            to.prefix.insert(to.prefix.end(),r.inst.begin(),r.inst.end());
            r.drop=true;
        }
    }
    // A block split changes the predecessor of outgoing Phi edges. The
    // original label remains the branch target and selection merge point.
    void split(size_t at,W label) {
        W prev=rows.at(at).label;
        for(size_t i=at;i<rows.size() && rows[i].label==prev;++i)rows[i].label=label;
        for(auto& row:rows)if(row.op()==OpPhi)
            for(size_t j=4;j<row.inst.size();j+=2)if(row[j]==prev)row.inst[j]=label;
    }
    bool lights(bool spot){
        size_t loop=loops[spot];
        bool empty=spot?(rank<=3 || rank==5):rank==9;
        if(rank ? empty : (excluded & (spot?2u:1u)))return true;
        size_t i=loop;
        while(i<loop+60 && !(rows.at(i).op()==OpExtInst && rows[i][4]==GLSLstd450InverseSqrt))++i;
        size_t s=i+(spot?35:4);
        auto& inv=rows.at(i);
        auto& root=rows.at(s);
        W d2=inv[5];
        if(i==loop+60 || root.op()!=OpExtInst || root[4]!=GLSLstd450Sqrt || root[5]!=d2 ||
           rows.at(i-1).op()!=OpFunctionCall || rows[i-1][2]!=d2 ||
           rows[i-1][4]!=rows[i-1][5])return false;
        W outer=0,inner=0,gain=0;
        if(spot){
            if(rows.at(s+1).op()!=OpFMul || rows[s+1][4]!=root[2] ||
               rows[i+13].op()!=OpRawAccessChainNV || id(rows[i+13][6])[3]!=64 ||
               id(rows[i+13][4])[3]!=80)return false;
            outer=rows[s+1][3]; // inverse radius, NOT the cone cosine
            gain=rows[i+16][2];
            if(rows[i+15][2]!=outer || rows[i+15][4]!=0 || rows[i+16][4]!=1)return false;
        }else{
            outer=rows.at(s+2)[3];inner=rows.at(s+2)[4];
            if(rows[s+1].op()!=OpFSub || rows[s+1][3]!=root[2] || rows[s+1][4]!=inner ||
               rows[s+2].op()!=OpFSub || rows[s+3].op()!=OpFDiv)return false;
        }
        // Preserve Sqrt on zero, FTZ inputs, nonfinite distances and
        // sharp falloffs that can amplify one ulp into a visible ring.
        W normal=value(root,OpFOrdGreaterThan,d2,small);
        normal=value(root,OpLogicalAnd,normal,value(root,OpFOrdLessThan,d2,big));
        W broad=spot?value(root,OpFOrdLessThanEqual,gain,two):
                     value(root,OpFOrdLessThanEqual,inner,value(root,OpFMul,outer,half));
        W ok=value(root,OpLogicalAnd,normal,broad);
        ok=value(root,OpLogicalAnd,ok,value(root,OpFOrdGreaterThan,outer,zero));
        ok=value(root,OpLogicalAnd,ok,value(root,OpFOrdGreaterThanEqual,spot?gain:inner,zero));
        W fast=next++,slow=next++,join=next++,exact=next++;
        root.emit(OpSelectionMerge,{join,SelectionControlDontFlattenMask});
        root.emit(OpBranchConditional,{ok,fast,slow});
        root.emit(OpLabel,{fast});
        W product=value(root,OpFMul,d2,inv[2]);
        root.emit(OpBranch,{join});
        root.emit(OpLabel,{slow});
        root.emit(OpExtInst,{7,exact,root[3],GLSLstd450Sqrt,d2});
        root.emit(OpBranch,{join});
        root.emit(OpLabel,{join});
        root.emit(OpPhi,{7,root[2],product,fast,exact,slow});
        root.drop=true;
        split(s,join);
        return true;
    }
    bool common(){
        // #4 always loads the immutable CB1 pair and divides by %704
        // after the selection. Move that chain to its common dominator.
        if(id(828)[3]!=id(716)[3] || id(828)[4]!=id(716)[4] ||
           id(831)[4]!=704 || id(832)[4]!=704 || id(719)[4]!=704 || id(720)[4]!=704)return false;
        auto& branch=rows.at(def.at(711)+1);
        if(branch.op()!=OpSelectionMerge)return false;
        move(def.at(828),def.at(835)+1,branch);
        for(size_t j=def.at(716);j<=def.at(720);++j)rows[j].drop=true;
        id(725).inst[3]=832;id(726).inst[5]=831;
        id(740).drop=id(741).drop=id(751).drop=true;
        id(749).inst[4]=834;id(752).inst[6]=835;
        return true;
    }
    // One GI sample uses cos(theta) = sqrt(1 / denom), with
    // denom = fma(roughness^4 - 1, -2.44929371e-16, 1). When the
    // actual FP32 denominator is one, sin(theta) is zero. Skip the
    // tangent frame, retaining the final normalize, PDF, LOD and taps.
    // Keep the entire old path for unusual inputs and join before any
    // derivatives. All IDs below refer to the SHA-pinned pre-edit IR.
    bool probe(){
        constexpr W denomId[]={0,1001,1035,1090,1292,1007,999,1004,999,1001,1035};
        size_t i=0;
        if(rank)i=def.at(denomId[rank]);
        else {
            // Locate the unique post-loop sqrt(1/fma(...,1)) chain.
            for(size_t j=loops[1]+34;j+17<rows.size();++j){
                auto& d=rows[j];auto& div=rows[j+1];auto& root=rows[j+2];
                if(d.op()!=OpExtInst || d[4]!=GLSLstd450Fma || d[7]!=one ||
                   div.op()!=OpFDiv || div[3]!=one || div[4]!=d[2] ||
                   root.op()!=OpExtInst || root[4]!=GLSLstd450Sqrt || root[5]!=div[2])continue;
                if(i)return false;
                i=j;
            }
            if(!i)return false;
        }
        size_t start=i-33,join=i+17;
        auto& first=rows.at(start);
        auto& denom=rows.at(i);
        auto& out=rows.at(join);
        auto fma=[](const Row& r){return r.op()==OpExtInst && r[4]==GLSLstd450Fma;};
        if(start<=loops[1] || !fma(denom) || denom[7]!=one || !fma(rows[i-1]) ||
           denom[5]!=rows[i-1][2] || first.op()!=OpFunctionCall || first.label!=out.label ||
           rows[i+1].op()!=OpFDiv || rows[i+1][3]!=one || rows[i+1][4]!=denom[2] ||
           rows[i+2].op()!=OpExtInst || rows[i+2][4]!=GLSLstd450Sqrt ||
           rows[i+2][5]!=rows[i+1][2] || out.op()!=OpCompositeConstruct)return false;
        move(i-1,i+1,first);
        W test=value(first,OpFOrdEqual,denom[2],one);
        W slow=next++,merge=next++;
        first.emit(OpSelectionMerge,{merge,SelectionControlDontFlattenMask});
        first.emit(OpBranchConditional,{test,merge,slow});
        first.emit(OpLabel,{slow});
        out.emit(OpBranch,{merge});
        out.emit(OpLabel,{merge});
        for(unsigned j=0;j<3;++j){
            auto& component=rows.at(i+14+j);
            if(!fma(component) || component[5]!=rows[i+2][2] ||
               component[2]!=out[3+j] || def.at(component[6])>=start)return false;
            // Both the vector constructor and the later scalar
            // multiplies consume the old result ID.
            W original=component[2];
            component.inst[2]=next++;
            out.emit(OpPhi,{7,original,component[6],first.label,component[2],slow});
        }
        split(join,merge);
        return true;
    }
    bool apply(unsigned bits,Code& out){
        if(bits&2){
            if(rank==4 && !common())return false;
            small=literal(0x2f800000);big=literal(0x4f800000);
            half=literal(0x3f000000);two=literal(0x40000000);
            if(!lights(false) || !lights(true))return false;
        }
        if((bits&4) && !probe())return false;
        out[3]=next;
        for(auto& row:rows){
            out.insert(out.end(),row.prefix.begin(),row.prefix.end());
            if(!row.drop)out.insert(out.end(),row.inst.begin(),row.inst.end());
        }
        return true;
    }
};
// All audited operations are valid in 1.5. Demote was promoted in
// 1.6, so explicitly declare its extension for the Vulkan 1.2 encoding.
inline void spirv15(Code& code){
    bool demote=false;
    size_t p=5;
    while((code.at(p)&65535)==OpCapability){
        demote|=code.at(p+1)==CapabilityDemoteToHelperInvocation;
        p+=code[p]>>16;
    }
    if(demote){
        constexpr char ext[]="SPV_EXT_demote_to_helper_invocation";
        constexpr unsigned words=1+(sizeof(ext)+3)/4;
        code.insert(code.begin()+p,words,0);
        code[p]=(words<<16)|OpExtension;
        std::memcpy(code.data()+p+1,ext,sizeof(ext));
    }
    code[1]=0x00010500;
}
enum class Extension { off, msaa, single };
inline bool rewrite(const Code& src,unsigned bits,Code& out,
                    Extension ext=Extension::off,bool* added=nullptr) noexcept {
    if(!bits || (bits&~6u) || src.size()<6 || src[0]!=MagicNumber)return false;
    try {
        auto sha=scan::hash(src.data(),src.size());
        auto edit=[&](unsigned rank,unsigned excluded,bool extra){
            if(excluded==3 && !(bits&4))return false;
            Code result(src.begin(),src.begin()+5);
            if(!Edit(src,rank,excluded).apply(bits,result) || result==src)return false;
            spirv15(result);
            out.swap(result);
            if(added)*added=extra;
            return true;
        };
        bool single=ext==Extension::single;
        if(single){
            for(auto& m:singles)if(sha==m.sha)return edit(m.rank,0,true);
        }else{
            for(auto& m:audited)if(sha==m.sha)return edit(m.rank,0,false);
        }
        if(ext!=Extension::off)
            for(auto& z:zones)if(sha==(single?z.single:z.centroid))return edit(0,z.excluded,true);
    }catch(...){}
    return false;
}
}
