// Optional arguments are a local vertex module and a private output file.
#include <vulkan/vulkan.h>
#include <spirv/unified1/spirv.hpp>
#include "../bridge/src/nier_vertex.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <string>
#include <array>
extern "C" unsigned char* SHA1(const unsigned char*, size_t, unsigned char*);

using namespace dxvk::nier_vertex;
static std::string id(const uint32_t* p, size_t length) {
    unsigned char hash[20];
    SHA1(reinterpret_cast<const unsigned char*>(p),length,hash);
    char text[41];
    for(int j=0;j<20;++j)std::snprintf(text+2*j,3,"%02x",hash[j]);
    return text;
}

int main(int argc, char** argv) {
    VkVertexInputBindingDescription binding{0,28,VK_VERTEX_INPUT_RATE_VERTEX};
    std::array<VkVertexInputAttributeDescription,4> attr{{
        {0,0,VK_FORMAT_R32G32B32_SFLOAT,0}, {1,0,VK_FORMAT_R16G16_SFLOAT,16},
        {2,0,VK_FORMAT_R8G8B8A8_UINT,20}, {3,0,VK_FORMAT_R8G8B8A8_UNORM,24}
    }};
    VkPipelineVertexInputStateCreateInfo vi{};
    vi.vertexBindingDescriptionCount=1;
    vi.pVertexBindingDescriptions=&binding;
    vi.vertexAttributeDescriptionCount=4;
    vi.pVertexAttributeDescriptions=attr.data();
    assert(stream(vi));
    for(auto& a:attr) {
        auto ref=a;
        a.binding=1;assert(!stream(vi));a=ref;
        a.offset++;assert(!stream(vi));a=ref;
        a.format=VK_FORMAT_UNDEFINED;assert(!stream(vi));a=ref;
        a.location++;assert(!stream(vi));a=ref;
    }
    vi.vertexAttributeDescriptionCount=3;
    assert(!stream(vi));
    vi.vertexAttributeDescriptionCount=4;
    binding.inputRate=VK_VERTEX_INPUT_RATE_INSTANCE;
    assert(!stream(vi));

    std::vector<uint32_t> a(bytes/4),b{52};
    assert(!convert(nullptr,bytes,id,b));
    assert(!convert(a.data(),a.size(),id,b));
    a[0]=spv::MagicNumber;a[3]=577;
    assert(!convert(a.data(),bytes,id,b) && b[0]==52);
    std::puts("PASS vertex declaration and module guards");
    if(argc==1)return 0;
    if(argc!=3)return 1;
    std::ifstream f(argv[1],std::ios::binary|std::ios::ate);
    if(!f || f.tellg()!=std::streamoff(bytes))return 2;
    f.seekg(0);
    if(!f.read(reinterpret_cast<char*>(a.data()),bytes))return 3;
    if(!convert(a.data(),bytes,id,b))return 4;
    auto ref=b;
    for(size_t i=0;i<a.size();i++) {
        a[i]^=1;
        if(convert(a.data(),bytes,id,b) || ref!=b)return 5;
        a[i]^=1;
    }
    std::ofstream out(argv[2],std::ios::binary);
    if(!out.write(reinterpret_cast<const char*>(b.data()),b.size()*4))return 6;
    std::printf("PASS %zu -> %zu words, %zu mutations rejected\n",a.size(),b.size(),a.size());
}
