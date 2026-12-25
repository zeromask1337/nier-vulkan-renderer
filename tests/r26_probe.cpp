// Interpret the GI basis, cosine, direction and final normalization from
// actual reader IR. The texture sample and everything consuming the
// resulting direction remain unchanged. No SPIR-V words in this test.
#include "post_common.hpp"
#include <spirv/unified1/spirv.hpp>
#include <spirv/unified1/GLSL.std.450.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <random>
#include <string>
using namespace spv;
using namespace std;
using V=array<float,3>;
using W=uint32_t;
float dot(V x,V y){return fma(x[2],y[2],fma(x[1],y[1],x[0]*y[0]));}
V unit(V a){
    float inv=1/sqrt(dot(a,a));
    for(auto& q:a)q*=inv;
    return a;
}
int srgb(float x){
    x=clamp(x,0.f,1.f);
    return int(nearbyint(255.*(x<.0031308f?x*12.92f:1.055f*pow(x,1/2.4f)-.055f)));
}
struct Diff {
    double worst=0;
    int codes=0;
    unsigned n=0;
    void add(float a,float b){
        assert(isfinite(a) && isfinite(b));
        ++n;
        if(a==b)return;
        worst=max(worst,abs(double(a)-b));
        codes=max(codes,abs(srgb(a)-srgb(b)));
    }
    void report(const char* type){
        printf("%s comparisons=%u max_abs=%.9g sRGB8_max=%d nonfinite=0\n",type,n,worst,codes);
        assert(worst<=1./255 && codes<=1);
    }
};
struct Probe {
    Code code;
    vector<V> regs;
    vector<size_t> loc;
    W mid;
    W header=0;
    unsigned shortcuts=0,slow=0;
    Probe(const fs::path& path,W denom):code(load(path)),regs(code[3]),loc(code[3]),mid(denom){
        W block=0;
        for(size_t p=5;p<code.size();p+=code[p]>>16){
            auto a=code.data()+p;
            auto op=a[0]&65535;
            if(op==OpLabel)loc.at(block=a[1])=p;
            if(op==OpConstant && a[1]==7)regs.at(a[2])[0]=bit_cast<float>(a[3]);
            if(op==OpCompositeConstruct || op==OpFNegate || op==OpFunctionCall || op==OpExtInst){
                loc.at(a[2])=p;
                if(a[2]==mid-34)header=block;
            }
        }
        assert(header && loc[mid-34] && loc[mid+23]);
    }
    V run(V t,V b,V n,float rough){
        auto at=[&](W id){return code.data()+loc.at(id);};
        auto set=[&](W id,V v){
            auto a=at(id);
            assert((a[0]&65535)==OpCompositeConstruct);
            for(unsigned j=0;j<3;++j)regs.at(a[3+j])[0]=v[j];
        };
        set(mid-34,t);
        set(mid-20,b);
        regs.at(at(mid-33)[5])=n;
        for(unsigned j=0;j<3;++j)regs.at(at(mid-32+j)[3])[0]=n[j];
        regs.at(at(mid-1)[5])[0]=rough*rough;
        W block=header,prev=0;
        bool branch=false;
        for(size_t p=loc[mid-34];p<=loc[mid+23];){
            auto a=code.data()+p;
            W op=a[0]&65535;
            p+=a[0]>>16;
            auto x=[&](W j){return regs.at(a[j])[0];};
            auto put=[&](float v){assert(isfinite(v));regs.at(a[2])[0]=v;};
            switch(op){
                case OpCompositeConstruct:regs.at(a[2])={x(3),x(4),x(5)};break;
                case OpFunctionCall:put(dot(regs.at(a[4]),regs.at(a[5])));break;
                case OpFNegate:put(-x(3));break;
                case OpFMul:put(x(3)*x(4));break;
                case OpFDiv:put(x(3)/x(4));break;
                case OpExtInst:
                    switch(a[4]){
                        case GLSLstd450Fma:put(fma(x(5),x(6),x(7)));break;
                        case GLSLstd450Sqrt:put(sqrt(x(5)));break;
                        case GLSLstd450InverseSqrt:put(1/sqrt(x(5)));break;
                        case GLSLstd450NMax:put(fmax(x(5),x(6)));break;
                        default:assert(false);
                    }
                    break;
                case OpFOrdEqual:put(x(3)==x(4));break;
                case OpSelectionMerge:break;
                case OpBranchConditional:
                    branch=x(1)!=0;
                    if(branch)++shortcuts;else ++slow;
                    p=loc.at(a[branch?2:3]);break;
                case OpLabel:prev=block;block=a[1];break;
                case OpBranch:p=loc.at(a[1]);break;
                case OpPhi:
                    assert(prev==a[4] || prev==a[6]);
                    put(prev==a[4]?x(3):x(5));break;
                default:assert(false);
            }
        }
        return regs.at(mid+23);
    }
};
int main(int argc,char** argv){
    assert(argc==4 || argc==5);
    const bool zones=argc==5;
    mt19937 gen(2697);
    auto rnd=[&](){return float(gen()>>8)/16777216;};
    auto vec=[&](){return V{rnd()*2-1,rnd()*2-1,rnd()*2-1};};
    Diff gi,cb;
    for(unsigned i=0;i<500000;++i){
        auto x=vec();
        float d=rnd()*4+.001f;
        for(int j=0;j<2;++j){
            float shared=x[j]/d;
            cb.add(x[j]/d,shared);
        }
    }
    cb.report("R26 #4 immutable CB1 divide");
    constexpr W ids[]={1001,1035,1090,1292,1007,999,1004,999,1001,1035};
    for(unsigned rank=1;rank<=(zones?5u:10u);++rank)for(bool direct:{false,true}){
        string base=string("R26_")+(rank<10?"0":"")+to_string(rank)+"_BP";
        string name=base+(direct?"-direct":"");
        constexpr W zoneIds[]={999,1001,1001,1136,1001};
        if(zones)name=base="zone"+to_string(rank)+(direct?"-one":"");
        W id=(zones?zoneIds:ids)[rank-1];
        Probe original(fs::path(argv[direct?2:1])/(base+".spv"),id);
        vector<Probe> modes;
        for(unsigned m:{2u,4u,6u})modes.emplace_back(fs::path(argv[3])/(name+"-"+to_string(m)+".spv"),id);
        // Give the release default five times the coverage of each individual bit.
        for(unsigned i=0;i<40960;++i){
            auto n=unit(vec()),t=unit(vec()),b=unit(vec());
            // Include out-of-range data where the denominator differs
            // from one but remains positive. Exercise the original path.
            float rough=i%8?rnd():200.f+rnd()*800.f;
            auto ref=original.run(t,b,n,rough);
            for(auto& mode:modes){
                if(i>=8192 && &mode!=&modes.back())continue;
                auto got=mode.run(t,b,n,rough);
                for(unsigned j=0;j<3;++j)gi.add(ref[j],got[j]);
            }
        }
        for(unsigned j=0;j<3;++j){
            assert(modes[j].shortcuts==(j==2?35840u:j==1?7168u:0u));
            assert(modes[j].slow==(j==2?5120u:j==1?1024u:0u));
        }
        printf("PASS %s GI masks 2/4/6, default 35840 shortcut and 5120 fallback inputs\n",name.c_str());
    }
    gi.report("R26 GI normalized direction");
    assert(gi.n==(zones?1720320u:3440640u) && gi.worst==0);
}
