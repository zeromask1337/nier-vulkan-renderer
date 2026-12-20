// Replay locally recorded sequences through the same graph as the player.
// The input and possible outputs stay in the private lab. Print numeric metrics only.
#include "motion.hpp"
#include "test_device.hpp"
#include <fstream>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <algorithm>
#include <cmath>
#include <cstdio>

using namespace nvr::fsr;
using namespace nvr::fsr::test;
namespace {
struct Info { Parameters p; Reproject m; };
static_assert(sizeof(Parameters)==40 && sizeof(Info)==136);
static float unpack(unsigned v,unsigned bits) {
    return std::ldexp(float((v&((1u<<bits)-1)) + ((v>>bits)?(1u<<bits):0)),
                      int(std::max(1u,v>>bits))-15-int(bits));
}
static float luminance(uint32_t p) {
    return unpack(p&2047u,6)*.2126f+unpack((p>>11)&2047u,6)*.7152f+unpack(p>>22,5)*.0722f;
}
static void run(Device& vk, const char* inputFile, const char* outputFile,
                float response, bool resetEvery, bool verify) {
    std::ifstream in(inputFile,std::ios::binary);
    in.exceptions(std::ios::badbit|std::ios::failbit);
    uint32_t h[64];
    in.read((char*)h,sizeof h);
    Size input{h[4],h[5]},display{h[6],h[7]};
    unsigned frames=h[2],stride=h[3];
    if(h[0]!=0x5346564eu || h[1]!=1 || h[8]!=sizeof(Info) ||
       !(display==Size{2560,1440}) || !(input==Size{1504,848}) ||
       !frames || frames>128 || !stride || frames%stride)
        throw std::invalid_argument("unsupported sequence");
    const size_t count=size_t(input.x)*input.y, dst=size_t(display.x)*display.y;
    const size_t offset=sizeof h+frames*sizeof(Info);
    const size_t checks=offset+frames*count*8;
    in.seekg(0,std::ios::end);
    if(size_t(in.tellg())!=checks+(frames/stride)*dst*4)
        throw std::runtime_error("bad capture length");
    in.seekg(sizeof h);
    std::vector<Info> seq(frames);
    in.read((char*)seq.data(),frames*sizeof(Info));
    if(!seq[0].p.reset)throw std::runtime_error("missing initial reset");
    std::ofstream out;
    bool write=std::strcmp(outputFile,"-")!=0;
    if(write) {
        out.exceptions(std::ios::badbit|std::ios::failbit);
        out.open(outputFile,std::ios::binary);
    }
    const auto fmt=VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    Api api(vk.d,vk.mem,vkGetDeviceProcAddr);
    Image hdr;
    hdr.init(api,display,fmt);
    Graph graph(api,input,display,fmt,hdr.view);
    Motion motion(api,graph);
    Mapping host;
    host.init(api,count*8+dst*4+count);
    auto* bytes=static_cast<uint8_t*>(host.ptr);
    auto* pixels=reinterpret_cast<uint32_t*>(bytes+count*8);
    auto* mask=bytes+count*8+dst*4;
    auto cmd=vk.cmd;
    auto transfer=[&](Image& image,size_t offset,bool upload){
        VkBufferImageCopy copy{};
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        copy.imageExtent={image.size.x,image.size.y,1};
        copy.bufferOffset=offset;
        auto layout=upload?VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        image.transition(cmd,VK_IMAGE_LAYOUT_GENERAL,layout);
        if(upload)vkCmdCopyBufferToImage(cmd,host.b.handle,image.handle,layout,1,&copy);
        else vkCmdCopyImageToBuffer(cmd,image.handle,layout,host.b.handle,1,&copy);
        image.transition(cmd,layout,VK_IMAGE_LAYOUT_GENERAL);
    };
    int failures=0;
    std::vector<uint32_t> reference(dst);
    std::cout<<"frame,reset,seconds,motion_us,graph_us,active,mean_mask,changed,mean_delta,maximum_delta\n";
    for(unsigned i=0;i<frames;i++) {
        auto [p,m]=seq[i];
        if(resetEvery)p.reset=true;
        if(!std::isfinite(p.seconds) || !std::isfinite(p.jitter.x) || !std::isfinite(p.jitter.y))
            throw std::runtime_error("invalid camera");
        m.ray[3]=response;
        in.seekg(offset+i*count*8);
        in.read((char*)bytes,count*8);
        vk.begin();graph.begin(cmd);
        if(!i) {
            for(auto* s:{&motion.distance,&motion.objects,&hdr})
                s->transition(cmd,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL);
            motion.objects.clear(cmd);
        }
        transfer(graph.color,0,true);
        transfer(motion.distance,count*4,true);
        api.barrier(cmd);
        vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,vk.times,0);
        motion.run(cmd,m);
        api.barrier(cmd);
        vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,vk.times,1);
        graph.run(cmd,p);
        vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,vk.times,2);
        transfer(hdr,count*8,false);
        transfer(graph.reactive,count*8+dst*4,false);
        VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        bar.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
        bar.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        api.CmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
                               0,1,&bar,0,nullptr,0,nullptr);
        vk.finish();
        uint64_t stamp[3]{};
        check(vkGetQueryPoolResults(vk.d,vk.times,0,3,sizeof(stamp),stamp,8,
            VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT),"timestamps");
        double units=vk.props.limits.timestampPeriod*.001;
        if(write) {
            out.write((char*)pixels,dst*4);
            out.write((char*)mask,count);
        }
        uint64_t sum=0;
        unsigned active=0;
        for(size_t j=0;j<count;++j) { sum+=mask[j];active+=mask[j]!=0; }
        int changed=-1;
        double delta=0,maximum=0;
        if((i+1)%stride==0) {
            in.seekg(checks+(i/stride)*dst*4);
            in.read((char*)reference.data(),dst*4);
            changed=0;
            for(size_t j=0;j<dst;j++) {
                if(reference[j]==pixels[j])continue;
                changed++;
                double d=std::abs(luminance(reference[j])-luminance(pixels[j]));
                delta+=d;maximum=std::max(maximum,d);
            }
            if(changed)++failures;
        }
        std::cout<<i<<','<<p.reset<<','<<p.seconds<<','<<(stamp[1]-stamp[0])*units
            <<','<<(stamp[2]-stamp[1])*units<<','<<active<<','<<double(sum)/255/count
            <<','<<changed<<','<<delta/dst<<','<<maximum<<'\n';
    }
    if(verify && failures)throw std::runtime_error("replay differs from live checkpoints");
}
}
int main(int argc,char** argv) {
    try {
        if(argc!=6)throw std::runtime_error("usage: sequence-replay input.raw output.bin|- mask_gain reset_each verify");
        Device vk;
        vk.create();
        run(vk,argv[1],argv[2],std::stof(argv[3]),std::stoi(argv[4])!=0,std::stoi(argv[5])!=0);
        return 0;
    } catch (const std::exception& e) {
        std::cerr<<e.what()<<'\n';
        return 1;
    }
}
