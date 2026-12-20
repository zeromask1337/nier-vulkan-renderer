// GPU comparison-sampling conformance test. The atlas is entirely synthetic.
// Each 8x8 tile contains a 4x4 pattern with two guard texels on each side.
#include "../tools/vk_compute.hpp"

namespace {
using namespace fixture;
constexpr uint32_t side=2048;
struct Params { uint32_t grid,row;float pitch;uint32_t offsetMode; };
struct Results { uint32_t hits,broken,bits,u,v; };
static_assert(sizeof(Params)==16 && sizeof(Results)==20);

Bytes patterns() {
    Bytes raw(side*side*4);
    for(uint32_t y=0;y<side;++y) for(uint32_t x=0;x<side;++x) {
        auto bits=(y/8)*256u+x/8;
        unsigned col=(x&7u)-2,row=(y&7u)-2;
        bool on=col<4 && row<4 && (bits&(1u<<(row*4+col)));
        float sample=on?0.25f:0.75f;
        memcpy(raw.data()+4*(y*side+x),&sample,sizeof(sample));
    }
    return raw;
}

struct Filter: GpuFixture {
    VkImageView view{};
    VkPipeline program{};
    Buffer result{};
    void setup(const char* shader) {
        initialize();
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(gpu,&props);
        std::cerr<<"subTexelPrecisionBits="<<props.limits.subTexelPrecisionBits<<'\n';
        VkFormatProperties format{};
        vkGetPhysicalDeviceFormatProperties(gpu,VK_FORMAT_D32_SFLOAT,&format);
        check(format.optimalTilingFeatures&VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT,
              "D32 comparison-filter test needs linear filtering");
        begin();
        view=depth(patterns(),side,side,true);
        end();
        result=buffer(sizeof(Results),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT,true);
        VkDescriptorSetLayoutBinding entries[]={
            {0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr},
            {1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr}};
        VkDescriptorSetLayoutCreateInfo sc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        sc.bindingCount=2;sc.pBindings=entries;
        VkDescriptorSetLayout sl;
        test(vkCreateDescriptorSetLayout(device,&sc,nullptr,&sl));
        release.push_back([this,sl]{vkDestroyDescriptorSetLayout(device,sl,nullptr);});
        VkDescriptorPoolSize sizes[]={{entries[0].descriptorType,1},{entries[1].descriptorType,1}};
        VkDescriptorPoolCreateInfo pc{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pc.poolSizeCount=2;pc.pPoolSizes=sizes;pc.maxSets=1;
        VkDescriptorPool pool;
        test(vkCreateDescriptorPool(device,&pc,nullptr,&pool));
        release.push_back([this,pool]{vkDestroyDescriptorPool(device,pool,nullptr);});
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorPool=pool;alloc.descriptorSetCount=1;alloc.pSetLayouts=&sl;
        test(vkAllocateDescriptorSets(device,&alloc,&set));
        VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(Params)};
        VkPipelineLayoutCreateInfo lc{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        lc.pushConstantRangeCount=1;lc.pPushConstantRanges=&range;
        lc.setLayoutCount=1;lc.pSetLayouts=&sl;
        test(vkCreatePipelineLayout(device,&lc,nullptr,&layout));
        release.push_back([this]{vkDestroyPipelineLayout(device,layout,nullptr);});
        program=load(shader);
    }
    void bind(bool linear) {
        VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        info.magFilter=info.minFilter=linear?VK_FILTER_LINEAR:VK_FILTER_NEAREST;
        info.addressModeU=info.addressModeV=info.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        info.compareEnable=VK_TRUE;info.compareOp=VK_COMPARE_OP_GREATER;
        VkSampler sampler;
        test(vkCreateSampler(device,&info,nullptr,&sampler));
        release.push_back([this,sampler]{vkDestroySampler(device,sampler,nullptr);});
        VkDescriptorImageInfo image{sampler,view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorBufferInfo out{result.id,0,sizeof(Results)};
        VkWriteDescriptorSet writes[]={
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,set,0,0,1,
                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,&image,nullptr,nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,set,1,0,1,
                VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,nullptr,&out,nullptr}};
        vkUpdateDescriptorSets(device,2,writes,0,nullptr);
    }
    bool checkFilter(unsigned grid,bool linear,float pitch,unsigned offset,bool expectMatch) {
        bind(linear);
        uint64_t shortcut=0,faults=0;
        for(unsigned row=0; row<grid;) {
            // Keep each submission bounded to 33.6 million invocations.
            unsigned rows=std::min(grid-row,512u/grid);
            begin();
            vkCmdFillBuffer(cmd,result.id,0,sizeof(Results),0);
            barrier(VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_SHADER_READ_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
            vkCmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,program);
            vkCmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&set,0,nullptr);
            Params args{grid,row,pitch,offset};
            vkCmdPushConstants(cmd,layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(args),&args);
            vkCmdDispatch(cmd,8192u,grid/8u,rows);
            barrier(VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_HOST_READ_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT);
            end();
            auto r=*static_cast<const Results*>(map(result));
            vkUnmapMemory(device,result.memory);
            if(r.broken && !faults && expectMatch)
                std::cerr<<"First counterexample tile="<<r.bits<<" u="<<r.u<<" v="<<r.v<<'\n';
            shortcut+=r.hits;faults+=r.broken;
            row+=rows;
        }
        std::cout<<(linear?"linear":"nearest")<<','<<pitch<<','<<grid<<','<<offset
                 <<','<<65536ull*grid*grid<<','<<shortcut<<','<<faults<<','<<int(expectMatch)<<std::endl;
        return shortcut>0 && expectMatch==(faults==0);
    }
};
}

int main(int argc,char** argv){
    try {
        fixture::check(argc==2 || argc==3,"usage: pcf pcf.comp.spv [8|16|32|64|128|256|512]");
        unsigned grid=argc==3?unsigned(std::stoul(argv[2])):64;
        fixture::check(grid>=8 && grid<=512 && !(grid&(grid-1)),"invalid phase grid");
        Filter test;
        test.setup(argv[1]);
        std::cout<<"filter,pitch,grid,displacement,cases,shortcut,mismatches,expected_exact\n";
        // Gathers work with point comparisons too. An oversized footprint must fail.
        bool passed=test.checkFilter(16,false,0.5f,0,true);
        passed &= test.checkFilter(16,true,0.75f,0,false);
        for(unsigned i=0;i<5;i++)
            passed &= test.checkFilter(grid,true,0.5f,i,true);
        return passed?0:3;
    } catch(const std::exception& e){ std::cerr<<e.what()<<'\n';return 2; }
}
