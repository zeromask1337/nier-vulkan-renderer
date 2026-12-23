#include "post_common.hpp"
#include <spirv/unified1/spirv.hpp>
#include <spirv/unified1/GLSL.std.450.h>
#include <array>
#include <bit>
#include <cmath>
#include <random>
#include <limits>
#include <algorithm>
using W=uint32_t;
using V=std::array<W,4>;
static W bits(float v){return std::bit_cast<W>(v);}
static float fp(W v){return std::bit_cast<float>(v);}
struct Inputs {
    float x=0.25f,y=0.25f,threshold=0.005f,sharp=1999.9801025390625f;
    std::array<float,4> weights{1,1,1,1};
    std::array<int,8> samples{231,204,177,154,100,110,220,88};
    bool vertical=false;
};
struct Output {
    V pixel{};
    std::array<V,8> uv{};
    unsigned taps=0,ops=0,divs=0,fmas=0;
};
// Execute the audited entry from the first implicit image sample onwards.
// Textures return supplied UNORM values. Compare coordinate bits independently.
// The helper implements the original precise dp2.
struct Program {
    Code code;
    std::array<size_t,512> labels{};
    std::array<V,512> initial{};
    size_t start=0;
    explicit Program(const fs::path& path):code(load(path)){
        using namespace spv;
        assert(code[3]<512);
        for(size_t p=5;p<code.size();p+=code[p]>>16) {
            auto a=code.data()+p;
            auto n=a[0]>>16,op=a[0]&65535;
            if(op==OpLabel)labels.at(a[1])=p;
            if(op==OpConstant)initial.at(a[2])[0]=a[3];
            if(op==OpConstantComposite)
                for(unsigned j=3;j<n;j++) initial.at(a[2]).at(j-3)=initial.at(a[j])[0];
            if(op==OpImageSampleImplicitLod && !start)start=p;
        }
        assert(start);
    }
    Output run(const Inputs& in) const {
        using namespace spv;
        auto v=initial;
        auto val=[&](W id){return fp(v.at(id)[0]);};
        W block=60,prev=0;
        v[75][0]=bits(in.x);
        v[77][0]=bits(in.y);
        v[78]={bits(in.x),bits(in.y)};
        const V weights{bits(in.weights[0]),bits(in.weights[1]),bits(in.weights[2]),bits(in.weights[3])};
        Output out{};
        unsigned steps=0;
        for(size_t pc=start;pc<code.size();) {
            assert(++steps<500);
            const auto* a=code.data()+pc;
            W n=a[0]>>16,op=a[0]&65535;
            pc+=n;
            auto w=[&](unsigned j){assert(j<n);return v.at(a[j])[0];};
            auto f=[&](unsigned j){return fp(w(j));};
            auto put=[&](W x){v.at(a[2])[0]=x;};
            auto set=[&](float x){put(bits(x));out.ops++;};
            switch(op){
            case OpLabel: prev=block;block=a[1];break;
            case OpSelectionMerge:case OpSampledImage:case OpInBoundsAccessChain:case OpUConvert:break;
            case OpBranch:pc=labels.at(a[1]);break;
            case OpBranchConditional:pc=labels.at(w(1)?a[2]:a[3]);break;
            case OpPhi:{
                bool found=false;for(W j=3;j<n;j+=2)if(a[j+1]==prev){v.at(a[2])=v.at(a[j]);found=true;break;}
                assert(found);break;
            }
            case OpAccessChain:{
                if(a[3]==44)break;
                auto& dest=v.at(a[2]);
                if(a[3]==19){dest[0]=w(4);break;}
                assert(a[3]==9 || a[3]==13);
                if(a[3]==9)dest={bits(1280.f),bits(720.f)};
                else if(w(4)==0)dest={bits(in.vertical?0.f:1.f),bits(in.vertical?1.f:0.f)};
                else if(w(4)==1)dest={bits(in.sharp),bits(in.threshold)};
                else {assert(w(4)==2);dest=weights;}
                if(n==6)dest[0]=dest.at(w(5));
                break;
            }
            case OpLoad:if(a[1]==6 || a[1]==7)v.at(a[2])=v.at(a[3]);break;
            case OpImageSampleImplicitLod:{
                out.uv.at(out.taps)=v.at(a[4]);
                float red=in.samples.at(out.taps)/255.f;
                ++out.taps;
                v.at(a[2])={bits(red),bits(0),bits(0),bits(1)};
                break;
            }
            case OpCompositeExtract:put(v.at(a[3]).at(a[4]));break;
            case OpCompositeConstruct:for(W j=3;j<n;j++)v.at(a[2]).at(j-3)=w(j);break;
            case OpBitcast:put(w(3));break;
            case OpULessThan:put(w(3)<w(4));break;
            case OpFOrdLessThan:put(f(3)<f(4));break;
            case OpFOrdEqual:put(f(3)==f(4));break;
            case OpLogicalAnd:put(w(3)&&w(4));break;
            case OpFAdd:set(f(3)+f(4));break;
            case OpFSub:set(f(3)-f(4));break;
            case OpFMul:set(f(3)*f(4));break;
            case OpFNegate:set(-f(3));break;
            case OpFDiv:set(f(3)/f(4));++out.divs;break;
            case OpBitwiseAnd:put(w(3)&w(4));break;
            case OpConvertSToF:put(bits(float(int32_t(w(3)))));break;
            case OpExtInst:
                if(a[4]==GLSLstd450Fma){set(std::fma(f(5),f(6),f(7)));++out.fmas;}
                else if(a[4]==GLSLstd450NMax)set(std::fmax(f(5),f(6)));
                else if(a[4]==GLSLstd450FAbs)set(std::fabs(f(5)));
                else if(a[4]==GLSLstd450Floor)set(std::floor(f(5)));
                else assert(false);
                break;
            case OpFunctionCall:{
                assert(a[3]==46);
                auto x=v.at(a[4]),y=v.at(a[5]);
                set(std::fma(fp(x[1]),fp(y[1]),fp(x[0])*fp(y[0])));
                ++out.ops;++out.fmas;
                break;
            }
            case OpStore:out.pixel.at(w(1))=bits(val(a[2]));break;
            case OpReturn:return out;
            default: std::fprintf(stderr,"unhandled op %u\n",op);assert(false);
            }
        }
        std::abort();
    }
};
int main(int argc,char** argv){
    assert(argc>=3);
    std::mt19937 rng(172173);
    Program before(fs::path(argv[1])/"R14_BASE.spv"),after(fs::path(argv[2])/"R14.spv");
    unsigned fast=0,slow=0,far=0;
    auto check=[&](const Inputs& in){
        auto a=before.run(in),b=after.run(in);
        assert(a.pixel==b.pixel && a.taps==b.taps && a.uv==b.uv);
        if(a.taps==1){++far;assert(a.ops==b.ops);return;}
        bool quick=bits(in.threshold)<0x7f800000u && std::isfinite(in.sharp) &&
            std::all_of(in.weights.begin(),in.weights.end(),[](float f){return f==1.f;});
        assert(a.ops==92 && a.taps==8 && a.divs==3);
        assert(b.ops==(quick?25u:92u) && b.fmas==(quick?17u:39u) && b.divs==3);
        if(quick)++fast;else ++slow;
    };
    Inputs in;
    check(in);
    // Sweep every pair of 8-bit codes with complementary neighbors and both blur directions.
    for(int i=0;i<256;++i)for(int j=0;j<256;++j){
        in={};
        in.samples={i,j,255-i,255-j,j,i,255-j,255-i};
        in.vertical=i&1;
        in.x=((i&1)+0.5f)/1280.f;in.y=((j&1)+0.5f)/720.f;
        in.sharp=fp(((i*256u+j)<<16)|0x12u);
        check(in);
    }
    for(float x:{0.f,-0.f,-1.f,1.f,std::nextafter(1.f,0.f),std::nextafter(1.f,2.f),INFINITY,-INFINITY,NAN,
        std::numeric_limits<float>::max(),std::numeric_limits<float>::denorm_min()}) {
        in={};in.threshold=x;check(in);
        in={};in.sharp=x;check(in);
        in={};in.vertical=true;in.threshold=INFINITY;check(in);
        for(unsigned i=0;i<4;i++){in={};in.weights[i]=x;check(in);}
    }
    for(unsigned t=0;t<20000;t++) {
        in={};in.vertical=t%2;
        in.x=((rng()%1280)+.5f)/1280.f;in.y=((rng()%720)+.5f)/720.f;
        for(auto& x:in.samples)x=rng()%256;
        if(t%7==0)in.weights[t%4]=float(rng()%202)/100;
        if(t%19==0)in.threshold=-0.1f;
        if(t%11==0)in.sharp=fp(rng());
        check(in);
    }
    assert(fast+slow+far==85614 && fast && slow && far);
    std::printf("PASS R14/R15, %u bit-exact UV and output checks, fast=%u fallback=%u far=%u, "
                "92 -> 25 FP, 39 -> 17 Fma, 8 taps\n",fast+slow+far,fast,slow,far);
}
