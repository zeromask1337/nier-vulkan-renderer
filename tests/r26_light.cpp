// Run a complete iteration of each *actual* paired light loop, including
// the tag/sign tests, nested selections, FMA order and continue Phis.
// External material SSA values are synthetic. Buffer fields use the
// captured t20/t22 layouts with controlled near/far and boundary cases.
#include "post_common.hpp"
#include <spirv/unified1/spirv.hpp>
#include <spirv/unified1/GLSL.std.450.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <random>
using namespace std;
using namespace spv;
using W=uint32_t;
using Vec=array<W,4>;
using Record=array<float,20>;
W bits(float a){return bit_cast<W>(a);}
float fp(W a){return bit_cast<float>(a);}
int srgb(float a){
    a=clamp(a,0.f,1.f);
    return int(nearbyint(255.*(a<.0031308f?12.92f*a:1.055f*pow(a,1/2.4f)-.055f)));
}
struct Loop {
    Code c;
    vector<size_t> label;
    vector<Vec> v;
    vector<W> inputs,outputs;
    size_t body{};
    W head{},cont{},dp2{};
    unsigned invocations=0,roots=0;
    Loop(Code code,W header):c(std::move(code)),label(c[3]),v(c[3]),head(header){
        W block=0;
        for(size_t p=5;p<c.size();p+=c[p]>>16){
            auto a=c.data()+p;
            W op=a[0]&65535;
            if(op==OpLabel)label.at(block=a[1])=p;
            if(op==OpName && !strcmp((const char*)(a+2),"dp2_f32"))dp2=a[1];
            if(op==OpConstant)v.at(a[2])[0]=a[3];
            if(op==OpLoopMerge && block==head){cont=a[2];body=p+(a[0]>>16);}
            if(op==OpPhi && block==head){
                inputs.push_back(a[2]);
                if(a[1]==7)outputs.push_back(a[3]);
            }
        }
        assert(dp2 && body && cont && outputs.size()>=3);
    }
    Vec run(const Record& light,float seed,bool alternate){
        // Initialize nonconstant external inputs identically in both
        // programs. Keep positive BRDF parameters and finite normals.
        for(auto& q:v)q.fill(bits(seed));
        for(size_t p=5;p<body;p+=c[p]>>16){
            auto a=c.data()+p;
            W op=a[0]&65535;
            if(op==OpConstant)v[a[2]][0]=a[3];
            if(op==OpFunction)break;
            if(op==OpTypeBool)continue;
        }
        for(auto id:inputs)v[id][0]=0;
        // The anisotropic selection in #4 is defined before both loops.
        if(head==836 || head==1030)v[709][0]=alternate;
        W block=head,prev=0;
        unsigned steps=0;
        for(size_t p=body;;){
            assert(++steps<330 && p<c.size());
            auto a=c.data()+p;
            W n=a[0]>>16,op=a[0]&65535;
            p+=n;
            auto x=[&](W i){return v.at(a[i])[0];};
            auto f=[&](W i){return fp(x(i));};
            auto put=[&](W w){v.at(a[2])[0]=w;};
            auto set=[&](float t){put(bits(t));};
            switch(op){
                case OpLabel:prev=block;block=a[1];break;
                case OpSelectionMerge:case OpNop:break;
                case OpBranch:
                    if(block==cont){
                        assert(a[1]==head);
                        Vec result{};
                        for(size_t j=0;j<outputs.size();++j)result.at(j)=v.at(outputs[j])[0];
                        return result;
                    }
                    p=label.at(a[1]);break;
                case OpBranchConditional:p=label.at(x(1)?a[2]:a[3]);break;
                case OpPhi:{
                    bool found=false;
                    for(W j=3;j<n;j+=2)if(a[j+1]==prev){put(x(j));found=true;break;}
                    assert(found);break;
                }
                case OpRawAccessChainNV:put(x(6)/4);break;
                case OpAccessChain:put(100);break;
                case OpLoad:{
                    W offset=x(3);
                    if(offset==100){set(0);break;}
                    for(W j=0;j<4;++j)v.at(a[2])[j]=bits(light.at(offset+j));
                    break;
                }
                case OpImageFetch:put(65535);break;
                case OpCompositeConstruct:for(W j=3;j<n;++j)v.at(a[2]).at(j-3)=x(j);break;
                case OpCompositeExtract:put(v.at(a[3]).at(a[4]));break;
                case OpCopyObject:put(x(3));break;
                case OpFunctionCall:{
                    auto l=v.at(a[4]),r=v.at(a[5]);
                    float sum=fma(fp(l[1]),fp(r[1]),fp(l[0])*fp(r[0]));
                    set(a[3]==dp2?sum:fma(fp(l[2]),fp(r[2]),sum));break;
                }
                case OpFOrdEqual:put(f(3)==f(4));break;
                case OpFOrdGreaterThanEqual:put(f(3)>=f(4));break;
                case OpFOrdGreaterThan:put(f(3)>f(4));break;
                case OpFOrdLessThanEqual:put(f(3)<=f(4));break;
                case OpFOrdLessThan:put(f(3)<f(4));break;
                case OpFUnordNotEqual:put(f(3)!=f(4));break;
                case OpIEqual:put(x(3)==x(4));break;
                case OpULessThanEqual:put(x(3)<=x(4));break;
                case OpLogicalAnd:put(x(3)&&x(4));break;
                case OpLogicalOr:put(x(3)||x(4));break;
                case OpLogicalNot:put(!x(3));break;
                case OpSelect:put(x(3)?x(4):x(5));break;
                case OpIAdd:put(x(3)+x(4));break;
                case OpFSub:set(f(3)-f(4));break;
                case OpFAdd:set(f(3)+f(4));break;
                case OpFMul:set(f(3)*f(4));break;
                case OpFDiv:set(f(3)/f(4));break;
                case OpFNegate:set(-f(3));break;
                case OpExtInst:switch(a[4]){
                    case GLSLstd450Fma:set(fma(f(5),f(6),f(7)));break;
                    case GLSLstd450NClamp:set(fmin(fmax(f(5),f(6)),f(7)));break;
                    case GLSLstd450NMax:set(fmax(f(5),f(6)));break;
                    case GLSLstd450Log2:set(log2(f(5)));break;
                    case GLSLstd450Exp2:set(exp2(f(5)));break;
                    case GLSLstd450InverseSqrt:set(1/sqrt(f(5)));++invocations;break;
                    case GLSLstd450Sqrt:set(sqrt(f(5)));++roots;break;
                    default:assert(false);
                }break;
                default:fprintf(stderr,"unknown op=%u\n",op);assert(false);
            }
        }
    }
};
static void roots(){
    // Sweep zero, every positive subnormal (including 0x00200000),
    // exponent boundaries and random normal mantissas against sqrt.
    unsigned n=0,changed=0;
    float worst=0;
    auto check=[&](W w){
        float x=fp(w),a=sqrt(x);
        bool fast=x>0x1p-32f && x<0x1p32f;
        float b=fast?x*(1.f/sqrt(x)):a;
        assert(isfinite(b) && b>=0 && (!fast?bits(a)==bits(b):true));
        ++n;changed+=bits(a)!=bits(b);
        if(a>0)worst=max(worst,abs(a-b)/a);
    };
    for(W i=0;i<0x800000;++i)check(i);
    mt19937 gen(2026);
    for(W exponent=1;exponent<255;++exponent){
        check(exponent<<23);
        check((exponent<<23)|0x7fffff);
        for(int j=0;j<4096;++j)check((exponent<<23)|(gen()&0x7fffff));
    }
    assert(worst<2.5e-7f);
    printf("R26 sqrt n=%u changed=%u max_relative=%.9g, all subnormals retained\n",n,changed,worst);
}
int main(int argc,char** argv){
    roots();
    assert(argc==4 || argc==5);
    const bool zones=argc==5;
    fs::path spv=argv[1],out=argv[2],data=argv[3];
    mt19937 rng(299);
    auto randf=[&](){return float(rng()>>8)/16777216;};
    array<Record,12> point{};
    array<Record,3> spot{};
    ifstream p(data/"10170-4-9-0.dat",ios::binary);
    for(auto& r:point)assert(p.read((char*)r.data(),48));
    assert(ifstream(data/"10170-4-9-1.dat",ios::binary).read((char*)spot.data(),240));
    for(bool direct:{false,true})for(unsigned rank=1;rank<=(zones?5u:10u);++rank){
        string name=string("R26_")+(rank<10?"0":"")+to_string(rank)+"_BP";
        if(zones)name="zone"+to_string(rank)+(direct?"-one":"");
        auto src=load((zones?out:direct?out.parent_path()/"direct-input":spv)/(name+".spv"));
        if(direct && !zones)name+="-direct";
        W block=0;
        unsigned which=0;
        for(size_t i=5;i<src.size();i+=src[i]>>16){
            W op=src[i]&65535;
            if(op==OpLabel)block=src[i+1];
            if(op!=OpLoopMerge)continue;
            bool cone=which++;
            constexpr unsigned excluded[]={0,2,1,0,0,3};
            if(zones ? bool(excluded[rank] & (cone?2u:1u)) : (cone?(rank<=3 || rank==5):rank==9))continue;
            Loop base(src,block);
            vector<Loop> variants;
            for(unsigned bits:{2u,4u,6u})
                variants.emplace_back(load(out/(name+"-"+to_string(bits)+".spv")),block);
            int display=0,nonzero=0;
            float worst=0;
            constexpr unsigned N=16000;
            for(unsigned k=0;k<N;++k){
                float seed=.1f+.42f*randf();
                Record light=cone?spot[k%spot.size()]:point[k%point.size()];
                float radius=cone?1/light[16]:light[3];
                if(k%3){
                    radius=exp2(randf()*14.f-4.f);
                    light[7]=k%23?0:1;
                    for(int j=8;j<11;++j)light[j]=8*randf();
                    if(!cone){
                        light[3]=radius;
                        light[11]=k%19==0?nextafter(radius,0.f):radius*randf();
                        if(k%7==0)light[8]=-light[8];
                    }else{
                        light[3]=.75f*randf();light[11]=2.f;
                        light[12]=light[13]=light[14]=.57735026f;
                        light[16]=1.f/radius;light[17]=k%19?1.f:128.f;
                    }
                }
                float range=radius*(k%13==0?1.f:2.f*randf());
                if(k%13==1)range=nextafter(radius,0.f);
                if(k%13==2)range=nextafter(radius,INFINITY);
                float y=range*.3f*randf(),z=range*.4f*randf();
                float x=sqrt(max(0.f,range*range-y*y-z*z));
                light[0]=seed+(k%11?x:-x);light[1]=seed+y;light[2]=seed+z;
                auto expected=base.run(light,seed,k%2);
                nonzero+=any_of(expected.begin(),expected.end(),[](W w){return fp(w)!=0;});
                for(unsigned j=0;j<variants.size();++j){
                    auto actual=variants[j].run(light,seed,k%2);
                    for(unsigned l=0;l<4;++l){
                        float a=fp(expected[l]),b=fp(actual[l]);
                        assert(isfinite(a) && isfinite(b) && (a==0 || b==0 || signbit(a)==signbit(b)));
                        if(j==1)assert(a==b);
                        worst=max(worst,abs(a-b));
                        display=max(display,abs(srgb(a)-srgb(b)));
                    }
                }
            }
            printf("%s %s n=%u contributing=%d max_abs=%.9g sRGB8_max=%d invsqrt_skipped=%d sqrt_skipped=%d\n",
                  name.c_str(),cone?"spot":"point",N,nonzero,worst,display,
                  int(base.invocations)-int(variants[0].invocations),int(base.roots)-int(variants[0].roots));
            fflush(stdout);
            assert(nonzero && worst<1.f/255 && display<=1);
        }
    }
}
