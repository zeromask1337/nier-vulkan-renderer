#include "nier_program.h"
#include "nier_surface.h"
#include "rewrite.hpp"
#include "reach.hpp"
#include "coarse.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
using Code=std::vector<uint32_t>;

// stdin: tag, file, scope mask, profile, alias, pre-R26 hash, final hash.
// A dash in the hash fields requests an unprofiled archived module.
int main(int argc,char** argv){
    assert(argc==2);
    std::string tag,path,before,after;
    unsigned mask,profile,alias;
    while(std::cin>>tag>>path>>mask>>profile>>alias>>before>>after){
        std::ifstream file(path,std::ios::binary|std::ios::ate);
        assert(file);
        Code v(file.tellg()/4),compact,fast;
        file.seekg(0);file.read((char*)v.data(),v.size()*4);
        if(before!="-"){
            assert(dxvk::nier::scope::remove(v,mask)==int(mask));
            dxvk::nier::surface::simplify(v,profile,alias);
            Code centroid;
            if(nier::convert(v.data(),v.size(),centroid)!=nier::Kind::skip)v.swap(centroid);
        }
        assert(probes::readers(v.data(),v.size(),compact,true)==probes::Match::compact);
        bool reach=nier::reach::filter(compact,2);
        auto pre=scan::hash(compact.data(),compact.size());
        bool hit=nier::r26::rewrite(compact,6,fast);
        auto& final=hit?fast:compact;
        auto post=scan::hash(final.data(),final.size());
        std::cout<<tag<<" "<<pre<<" "<<post<<" "<<reach<<" "<<hit<<std::endl;
        if(before!="-")assert(pre==before && post==after);
        for(unsigned mode=1;mode<=3;++mode){
            auto save=[&](Code code,std::string suffix){
                assert(probes::coarsen(code,mode));
                std::ofstream out(std::string(argv[1])+"/"+tag+suffix+std::to_string(mode)+".spv",std::ios::binary);
                assert(out.write((char*)code.data(),code.size()*4));
            };
            save(final,"-");
            if(hit)save(compact,"-retry-");
            if(tag=="live0"){
                Code reversed=compact;
                unsigned name=0,index=0,product=0;
                for(size_t p=5;p<reversed.size();p+=reversed[p]>>16){
                    auto t=&reversed[p];
                    if(t[0]==(3u<<16|spv::OpName) && !memcmp(t+2,"t25",4))name=t[1];
                    if(name && (t[0]&65535)==spv::OpRawAccessChainNV && t[3]==name){index=t[5];break;}
                }
                for(size_t p=5;p<reversed.size();p+=reversed[p]>>16){
                    auto t=&reversed[p];
                    if(t[0]==(5u<<16|spv::OpIAdd) && t[2]==index){
                        product=t[4];std::swap(t[3],t[4]);
                    }
                }
                assert(product);
                for(size_t p=5;p<reversed.size();p+=reversed[p]>>16){
                    auto t=&reversed[p];
                    if(t[0]==(5u<<16|spv::OpIMul) && t[2]==product)std::swap(t[3],t[4]);
                }
                reversed[3]=70000;
                save(reversed,"-reversed-");
            }
        }
    }
}
