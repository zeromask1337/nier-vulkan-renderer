#include "../bridge/src/nier_spatial.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <random>

using dxvk::nier::Illumination;
using Record=std::array<uint32_t,20>;
static unsigned checks;
static void check(bool result) {
    ++checks;
    if(!result)std::abort();
}
static bool empty(const void* data,uint32_t size=80,uint32_t stride=80) {
    auto light=Illumination::make(data,size,stride);
    return light && light->type==2 && light->list.empty();
}
static void checkFile(const char* path,bool allowed) {
    Record w{};
    std::ifstream f(path,std::ios::binary);
    check(bool(f.read(reinterpret_cast<char*>(w.data()),80)));
    check(f.peek()==EOF);
    check(empty(w.data())==allowed);
}
int main(int argc,char** argv) {
    Record base{};
    base[19]=1;
    check(empty(base.data()));
    check(!empty(nullptr));
    check(!empty(base.data(),0));
    check(!empty(base.data(),79));
    check(!empty(base.data(),80,0));
    check(!empty(base.data(),80,48));
    check(!empty(base.data(),80,40));
    // Deformation, cutoff, colour, unused fields, and end tag all fail closed.
    for(unsigned i=0;i<base.size();++i)for(unsigned j=0;j<32;++j) {
        auto word=base;
        word[i]^=1u<<j;
        check(empty(word.data())==(i==7));
    }
    for(uint32_t x:{1u,0x40800001u,0x407fff03u,0x80000000u,0x80000001u,0x7f7fffffu,0xff7fffffu,
                       0x7fc00000u,0x7f800000u,0xff800000u,0xffffffffu}) {
        auto word=base;
        word[7]=x;
        check(empty(word.data())==((x&0x7f800000u)!=0x7f800000u));
    }
    std::mt19937 rng(120);
    for(unsigned i=0;i<4096;++i) {
        auto word=base;
        word[7]=rng();
        float tag;
        std::memcpy(&tag,word.data()+7,4);
        std::array<unsigned char,96> bytes{};
        auto p=bytes.data()+(i&15u);
        std::memcpy(p,word.data(),80);
        check(empty(p)==std::isfinite(tag));
        auto where=rng()%19;
        if(where==7)where=8;
        word[where]=rng()|1u;
        check(!empty(word.data()));
    }
    std::array<Record,2> pair{base,base};
    check(!empty(pair.data(),sizeof(pair)));
    // A real, normalized cone remains in the spatial light list.
    std::array<float,20> cone{};
    cone[3]=0.51f;cone[7]=4;cone[13]=-1;cone[16]=0.1f;cone[17]=2;
    auto real=Illumination::make(cone.data(),80,80);
    check(real && real->list.size()==1 && real->type==2);
    check(!empty(cone.data()));
    // A point light is independent of the spotlight rule.
    std::array<float,12> point{};
    point[3]=2;point[11]=0.2f;
    auto sphere=Illumination::make(point.data(),48,48);
    check(sphere && sphere->list.size()==1 && sphere->type==1);
    check(argc==1 || argc==3);
    if(argc==3) {
        checkFile(argv[1],true);
        checkFile(argv[2],false);
    }
    std::printf("PASS %u spatial checks\n",checks);
}
