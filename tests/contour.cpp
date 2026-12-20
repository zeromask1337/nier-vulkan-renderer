// Optional offline test. Both filenames refer to private, local shader files.
#include "contour.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <stdexcept>

int main(int argc,char** argv){
    using W=uint32_t;
    std::vector<W> output{52u},source{spv::MagicNumber,0,0,264,0,0};
    assert(!nvr::contour::apply({},output));
    assert(!nvr::contour::apply(source,output) && output[0]==52u);
    if(argc==1) {
        std::cout<<"PASS filter rejects missing, malformed and unknown shaders\n";
        return 0;
    }
    if(argc!=3)return 1;
    std::ifstream input(argv[1],std::ios::binary|std::ios::ate);
    auto n=input.tellg();
    if(!input || n<24 || n>1024*1024 || n%4)return 2;
    source.resize(n/4);
    input.seekg(0);
    if(!input.read(reinterpret_cast<char*>(source.data()),n))return 3;
    if(!nvr::contour::apply(source,output))return 4;
    auto exact=output;
    for(auto& word:source){
        word^=1u;
        if(nvr::contour::apply(source,output) || output!=exact)return 5;
        word^=1u;
    }
    std::ofstream out(argv[2],std::ios::binary|std::ios::trunc);
    out.write(reinterpret_cast<const char*>(output.data()),output.size()*sizeof(W));
    if(!out)return 6;
    std::cout<<"PASS local module and "<<source.size()<<" individual mutation checks\n";
}
