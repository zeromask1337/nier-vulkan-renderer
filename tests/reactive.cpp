// Validate the real shader, descriptor parity and mask when used with FSR.
// Synthetic input only. Run after building the motion-gated variant.
#include "motion.hpp"
#include "test_device.hpp"
#include <cstdio>
#include <stdexcept>
using namespace nvr::fsr;
using namespace nvr::fsr::test;
int main() try {
    Device vk;
    vk.create();
    Api api(vk.d,vk.mem,vkGetDeviceProcAddr);
    constexpr Size input{160,96},display{256,144};
    constexpr unsigned count=input.x*input.y;
    constexpr auto fmt=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    Image hdr;
    hdr.init(api,display,fmt);
    Graph g(api,input,display,fmt,hdr.view);
    Motion motion(api,g);
    Mapping read;
    read.init(api,count);
    Camera c{};
    c[0]=c[5]=c[10]=c[15]=c[30]=1;
    c[16]=1.25f;c[21]=2;c[27]=-.100001f;c[26]=1.00001f;
    struct Frame{float luma,move,gain;bool reset,expected;};
    constexpr Frame frames[]={
        {.02f,.4f,.8f,true,false}, // no history
        {.02f,.4f,.8f,false,false}, // stationary color
        {1.f,.4f,.8f,false,true}, // a moving luminance discontinuity
        {1.f,.4f,.8f,false,false}, // the previous parity must now be bright
        {.02f,.4f,.8f,false,true},
        {1.f,0.f,.8f,false,false}, // static, only jitter changes
        {.02f,.4f,0.f,false,false}, // disabled
        {1.f,.4f,.8f,true,false}, // camera cut
        {1.f,.4f,.8f,false,false}
    };
    auto cmd=vk.cmd;
    unsigned t=0;
    for(const Frame& s:frames){
        auto old=c;
        old[3]+=s.move;
        Parameters p{};
        p.reset=s.reset;p.jitter=jitter(t,phases(input,display));
        auto reproj=transform(c,old,input,p);
        reproj.ray[3]=s.gain;
        vk.begin();g.begin(cmd);
        if(!t){
            for(auto* tex:{&motion.distance,&motion.objects,&hdr})
                tex->transition(cmd,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL);
            motion.objects.clear(cmd);
        }
        VkClearColorValue z{{9.9f/9999.9f,0,0,0}},rgb{{s.luma,s.luma,s.luma,1}};
        motion.distance.clear(cmd,z);
        g.color.clear(cmd,rgb);
        api.barrier(cmd);
        motion.run(cmd,reproj);
        api.barrier(cmd);
        g.run(cmd,p);
        VkBufferImageCopy copy{};
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        copy.imageExtent={input.x,input.y,1};
        g.reactive.transition(cmd,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        vkCmdCopyImageToBuffer(cmd,g.reactive.handle,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               read.b.handle,1,&copy);
        g.reactive.transition(cmd,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL);
        VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        bar.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        bar.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        api.CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                               0,1,&bar,0,nullptr,0,nullptr);
        vk.finish();
        auto mask=static_cast<const unsigned char*>(read.ptr);
        unsigned hits=0;
        for(unsigned j=0;j<count;++j)hits+=mask[j]!=0;
        std::printf("frame %u marked %u/%u\n",t,hits,count);
        if(s.expected ? hits<count*9/10 || hits==count : hits!=0)
            throw std::runtime_error("unexpected reactive mask coverage");
        ++t;
    }
    std::puts("PASS motion gating, reset, history parity, bounds, disabled path");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL %s\n",e.what());return 1;
}
