#include <iostream>
#include <fstream>
#include <filesystem>
#include <iterator>
#include "packing.hpp"
namespace fs=std::filesystem;
int main(int argc,char** argv){
    if(argc<3)return 1;
    fs::create_directories(argv[1]);
    size_t cnt[3]={};
    for(int i=2;i<argc;++i) {
        auto n=fs::file_size(argv[i]);
        std::vector<uint32_t> orig(n/4),dst;
        if(n%4||!std::ifstream(argv[i],std::ios::binary).read((char*)orig.data(),n))return 2;
        auto r=probes::readers(orig.data(),orig.size(),dst);
        ++cnt[int(r)];
        if(r==probes::Match::incompatible && cnt[1]<5)std::cerr<<argv[i]<<" mismatch\n";
        if(r==probes::Match::compact) {
            auto out=fs::path(argv[1])/fs::path(argv[i]).filename();
            if(!std::ofstream(out,std::ios::binary).write((char*)dst.data(),dst.size()*4))return 3;
        }
    }
    std::cout<<cnt[0]<<" unrelated, "<<cnt[1]<<" incompatible, "<<cnt[2]<<" compact\n";
    return cnt[1]!=0;
}
