#pragma once
#include "motion.hpp"

namespace nvr::fsr {
// A frozen snapshot of the descriptor sets that actually sample the
// application. One owner per source pair. The command list retains it until
// completion, even if a resize or relocation supplies different views.
class InputViews {
    // Descriptor snapshots can outlive the graph during a resolution change.
    const Api api;
    VkDescriptorPool pool{};
    void snapshot(const Program& program, VkDescriptorSet* dst, const Shader* stage) {
        VkDescriptorSetLayout layouts[]{program.setLayout, program.setLayout};
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorPool=pool;
        alloc.descriptorSetCount=2;
        alloc.pSetLayouts=layouts;
        check(api.AllocateDescriptorSets(api.d,&alloc,dst),"FSR sampled inputs");
        for(unsigned p=0;p<2;++p) {
            for(unsigned k=0;k<(stage?stage->count:7);++k) {
                unsigned binding=stage?stage->slots[k].binding:k;
                VkImageView v=stage ?
                    (Name(stage->slots[k].name)=="r_input_color_jittered" ? color : VK_NULL_HANDLE) :
                    (k==0 ? distance : k==5 ? color : VK_NULL_HANDLE);
                if(v) {
                    VkDescriptorImageInfo info{VK_NULL_HANDLE,v,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
                    w.dstSet=dst[p];w.dstBinding=binding;
                    w.descriptorCount=1;w.descriptorType=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                    w.pImageInfo=&info;
                    api.UpdateDescriptorSets(api.d,1,&w,0,nullptr);
                } else {
                    VkCopyDescriptorSet c{VK_STRUCTURE_TYPE_COPY_DESCRIPTOR_SET};
                    c.srcSet=program.sets[p];c.dstSet=dst[p];
                    c.srcBinding=c.dstBinding=binding;c.descriptorCount=1;
                    api.UpdateDescriptorSets(api.d,0,nullptr,1,&c);
                }
            }
        }
    }
public:
    const VkImageView color,distance;
    VkDescriptorSet motion[2]{};
    StageSets graph{};
    InputViews(const Api& a,const Graph& engine,const Motion& reprojection,
               VkImageView rgb,VkImageView z):api(a),color(rgb),distance(z) {
        if(!rgb || !z)throw std::invalid_argument("Invalid sampled FSR input");
        VkDescriptorPoolSize counts[]={{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,32},
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,128},{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,128},
            {VK_DESCRIPTOR_TYPE_SAMPLER,32}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=2*(1+std::size(stages));pi.poolSizeCount=std::size(counts);pi.pPoolSizes=counts;
        check(api.CreateDescriptorPool(api.d,&pi,nullptr,&pool),"FSR sampled descriptors");
        try {
            snapshot(reprojection.program,motion,nullptr);
            for(size_t j=0;j<std::size(stages);++j) {
                auto& stage=stages[j];
                for(size_t k=0;k<stage.count;++k) {
                    if(Name(stage.slots[k].name)=="r_input_color_jittered") {
                        snapshot(engine.programs[j],graph[j].data(),&stage);
                        break;
                    }
                }
            }
        } catch(...) {
            api.DestroyDescriptorPool(api.d,pool,nullptr);
            throw;
        }
    }
    InputViews(const InputViews&)=delete;
    InputViews& operator=(const InputViews&)=delete;
    ~InputViews(){api.DestroyDescriptorPool(api.d,pool,nullptr);}
};
}
