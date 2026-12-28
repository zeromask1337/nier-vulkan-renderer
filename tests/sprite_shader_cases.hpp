#pragma once
#include "post_common.hpp"
#include "sprite_shader.hpp"
#include <string>

namespace sprite_cases {
namespace batch=nvr::sprite_shader;
namespace work=nvr::particle_work;
using W=uint32_t;

// Verify the new interface and reverse the selector substitution. Every
// original instruction, including the clip and optional alpha/grid edits,
// must round-trip exactly.
inline void check(const Code& src,const Code& code,bool vertex) {
    using namespace spv;
    const W base=src[3],input=base+1,output=base+3;
    const W scalar=vertex?5:7,selector=vertex?68:115,chain=vertex?70:117;
    const W extra=vertex?2:1,zero=vertex?29:37;
    assert(code[3]==base+2*extra);
    Code original(code.begin(),code.begin()+5);
    original[3]=base;
    unsigned entry=0,locations=0,flat=0,pointers=0,variables=0,loads=0,stores=0;
    for(size_t p=5;p<code.size();) {
        const W* a=code.data()+p;
        const W n=a[0]>>16,op=a[0]&65535;
        assert(n && n<=code.size()-p);
        if(op==OpEntryPoint) {
            assert(n>extra && a[n-extra]==input && (!vertex || a[n-1]==output));
            original.push_back(((n-extra)<<16)|op);
            original.insert(original.end(),a+1,a+n-extra);
            ++entry;
        }else if(op==OpDecorate && a[1]>=base) {
            if(a[2]==DecorationFlat) {
                assert(n==3 && a[1]==(vertex?output:input));
                ++flat;
            }else{
                assert(n==4 && a[2]==DecorationLocation && a[3]==batch::location);
                assert(a[1]==(locations?output:input));
                ++locations;
            }
        }else if(op==OpTypePointer && a[1]>=base) {
            assert(n==4 && a[1]==base+2*pointers && a[3]==scalar);
            assert(a[2]==(pointers?StorageClassOutput:StorageClassInput));
            ++pointers;
        }else if(op==OpVariable && a[2]>=base) {
            assert(n==4 && a[1]==base+2*variables && a[2]==a[1]+1);
            assert(a[3]==(variables?StorageClassOutput:StorageClassInput));
            ++variables;
        }else if(op==OpLoad && a[2]==selector) {
            assert(n==4 && a[1]==scalar && a[3]==input);
            original.insert(original.end(),{
                (6u<<16)|OpAccessChain,chain-1,chain,vertex?12u:17u,zero,zero,
                (4u<<16)|OpLoad,scalar,selector,chain});
            ++loads;
        }else if(op==OpStore && a[1]==output) {
            assert(vertex && loads==1 && n==3 && a[2]==selector);
            ++stores;
        }else{
            original.insert(original.end(),a,a+n);
        }
        p+=n;
    }
    assert(entry==1 && locations==extra && flat==1 && pointers==extra &&
           variables==extra && loads==1 && stores==unsigned(vertex));
    assert(original==src);
}

inline void replay(const Code& clipped,const Code& pixel,const fs::path& out) {
    Code a{11},b{22};
    auto reject=[&](const Code& vs,const Code& ps) {
        assert(!batch::rewrite(vs,ps,a,b) && a==Code{11} && b==Code{22});
    };
    reject({},pixel);
    reject(clipped,{});
    reject(pixel,clipped);
    assert(!batch::rewrite(clipped,pixel,a,a) && a==Code{11});
    Code changed=clipped;
    changed[2]^=1;
    reject(changed,pixel);
    Code first;
    for(auto mode:{work::off,work::alpha,work::grid,work::both}) {
        Code ps=pixel,vsOut,psOut;
        if(mode!=work::off)assert(work::rewrite(pixel,mode,ps));
        assert(nvr::digest(ps.data(),ps.size()*4).data()==batch::fragments[mode]);
        assert(batch::rewrite(clipped,ps,vsOut,psOut));
        check(clipped,vsOut,true);
        check(ps,psOut,false);
        if(mode==work::off) {
            first=vsOut;
            save(out/"sprite-batch-vs.spv",vsOut);
            std::printf("Sprite batch VS SHA-256 %s\n",nvr::digest(vsOut.data(),vsOut.size()*4).data());
        } else assert(first==vsOut);
        save(out/("sprite-batch-fs-"+std::to_string(mode)+".spv"),psOut);
        std::printf("Sprite batch FS %u SHA-256 %s\n",unsigned(mode),
                    nvr::digest(psOut.data(),psOut.size()*4).data());
        reject(vsOut,ps);
        reject(clipped,psOut);
        ps.back()^=1;
        reject(clipped,ps);
    }
    puts("PASS sprite batch selector routing, four fragment variants and byte-exact reversibility");
}
}
