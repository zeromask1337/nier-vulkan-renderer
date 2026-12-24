#include "post_common.hpp"
#include "post.hpp"
int main(int argc,char** argv){
    assert(argc>=3);
    const fs::path inputs=argv[1],outputs=argv[2];
    for(unsigned bit:{1u,2u,8u,4u}){
        std::string name=bit==1?"R50":bit==2?"R14":bit==8?"R13":"R16";
        auto src=load(inputs/(name+"_BASE.spv"));
        Code dst;
        assert(nvr::post::rewrite(src,bit,dst));
        if(bit==1 || bit==8)
            assert(dst==load(inputs/(name+(bit==1?"_LUT_REUSE.spv":"_LOD0_BATCH3.spv"))));
        if(bit==2)assert(std::string_view(nvr::digest(dst.data(),dst.size()*4).data())==
            "e23f9686beeab4055123f5baf5957ac801e1ebf19d56e2a4d3c716a5bac733f6");
        save(outputs/(name+".spv"),dst);
        const auto expected=dst;
        assert(!nvr::post::rewrite(expected,bit,dst));
        for(size_t p=0;p<src.size();++p){
            src[p]^=1;
            assert(!nvr::post::rewrite(src,bit,dst) && dst==expected);
            src[p]^=1;
        }
        for(unsigned b:{0u,1u,2u,4u,8u,15u}){
            if(b!=bit)assert(!nvr::post::rewrite(src,b,dst) && dst==expected);
            assert(!nvr::post::rewrite({},b,dst) && dst==expected);
        }
        src.pop_back();
        assert(!nvr::post::rewrite(src,bit,dst));
        std::printf("PASS %s, %zu separate one-bit input mutations rejected, output SHA-256 %s\n",
            name.c_str(),src.size()+1,nvr::digest(dst.data(),dst.size()*4).data());
        std::fflush(stdout);
    }
}
