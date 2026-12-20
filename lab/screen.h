#pragma once
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
namespace screen {
inline unsigned* control(){
    static auto bits=[]()->unsigned*{
        auto filename=getenv("NVR_SCREEN_PATH");
        if(!filename)return nullptr;
        int fd=open(filename,O_RDWR);
        if(fd<0)return nullptr;
        struct stat st{};
        auto p=!fstat(fd,&st)&&st.st_size>=4096 ? mmap(nullptr,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0) : MAP_FAILED;
        close(fd);
        return p==MAP_FAILED ? nullptr : static_cast<unsigned*>(p);
    }();
    return bits;
}
inline bool test(unsigned bit) {
    auto p=control();
    return p && (__atomic_load_n(p+1,__ATOMIC_RELAXED)&bit);
}
inline void count(unsigned slot) {
    if(auto p=control())__atomic_add_fetch(&p[slot],1u,__ATOMIC_RELAXED);
}
}
