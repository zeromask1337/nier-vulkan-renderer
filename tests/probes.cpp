#include "../bridge/src/nier_probe.h"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <memory>
#include <random>

static void check(bool result) {
    if (!result) {
        std::fputs("incorrect probe cache state\n",stderr);
        std::abort();
    }
}

int main() {
    constexpr unsigned count=768*5;
    std::mt19937 rng(154273);
    auto cache=std::make_unique<dxvk::nier::ProbeCache>();
    std::vector<std::vector<unsigned char>> expected(count);
    for (unsigned sub=0;sub<count;sub++) {
        const unsigned dim=16>>(sub%5);
        auto& texels=expected[sub];
        texels.resize(dim*dim*8);
        for (auto& i:texels) i=rng();
        check(!cache->unchanged(sub,texels.data(),dim*8));
    }
    for (unsigned i=0;i<5*count;i++) {
        const auto sub=rng()%count;
        const unsigned dim=16>>(sub%5);
        const unsigned bytes=8*dim;
        const unsigned pitch=bytes+(i%2?rng()%35:0);
        auto& texels=expected[sub];
        bool partial=i%37==0;
        bool edit=i%3==1;
        if (partial) cache->forget(sub);
        if (edit) texels[rng()%texels.size()]^=128;
        std::vector<unsigned char> row(pitch*(dim-1)+bytes,0xab);
        for (unsigned j=0;j<dim;j++)
            std::memcpy(&row[j*pitch],&texels[j*bytes],bytes);
        check(cache->unchanged(sub,row.data(),pitch)==(!partial&&!edit));
        check(cache->unchanged(sub,texels.data(),bytes));
    }
    for (unsigned sub=0;sub<count;sub++) {
        const unsigned pitch=128>>(sub%5);
        auto& v=expected[sub];
        check(cache->unchanged(sub,v.data(),pitch));
        check(!cache->unchanged(sub,v.data(),pitch-1));
        check(!cache->unchanged(sub,v.data(),pitch));
        check(!cache->unchanged(sub,nullptr,pitch));
        check(!cache->unchanged(sub,v.data(),pitch));
    }
    check(!cache->unchanged(count,nullptr,0));
    check(!cache->unchanged(~0u,nullptr,0));
    std::puts("Probe cache passed for 3,840 subresources and 19,200 randomized uploads");
}
