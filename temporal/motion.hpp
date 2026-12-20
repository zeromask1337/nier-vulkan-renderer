#pragma once
#include "graph.hpp"
#include "fsr_motion.hpp"
#include <limits>
#include <cstring>

namespace nvr::fsr {
using Camera=std::array<float,32>;
struct Reproject {
    float prev[3][4]{};
    float ray[4]{};
    float pixel[4]{};
    float config[4]{};
};
static_assert(sizeof(Reproject)==96);

inline bool validCamera(const Camera& c){
    for(auto x:c)if(!std::isfinite(x))return false;
    for(unsigned i=0;i<3;i++) {
        for(unsigned j=0;j<=i;j++) {
            double dot=0;
            for(unsigned k=0;k<3;k++)dot+=double(c[4*i+k])*c[4*j+k];
            if(std::abs(dot-double(i==j))>.002)return false;
        }
    }
    return c[16]>.01f && c[21]>.01f && std::abs(std::abs(c[30])-1.f)<.0001f &&
           std::abs(c[27]+.100001f)<.0001f && std::abs(c[26]*c[30]-1.00001f)<.0001f &&
           std::abs(c[31])<1e-5f && std::abs(c[18])+std::abs(c[22])<.001f;
}
// Previous projection * previous view * inverse(current view). Use double
// precision for camera translation before sending the three required rows.
inline Reproject transform(const Camera& cur,const Camera& old,Size render,
                           const Parameters& p,float objectScale=0) {
    Reproject out{};
    double relative[4][4]{};
    for(unsigned i=0;i<3;++i) {
        relative[i][3]=old[i*4+3];
        for(unsigned j=0;j<3;++j) {
            for(unsigned k=0;k<3;++k)
                relative[i][j]+=double(old[i*4+k])*cur[j*4+k];
            relative[i][3]-=relative[i][j]*cur[j*4+3];
        }
    }
    relative[3][3]=1;
    for(unsigned i=0;i<3;i++) {
        unsigned row=i==2?3:i;
        for(unsigned j=0;j<4;++j) {
            double v=0;
            for(unsigned k=0;k<4;k++)v+=old[16+4*row+k]*relative[k][j];
            out.prev[i][j]=float(v);
        }
    }
    out.ray[0]=1/cur[16];out.ray[1]=1/cur[21];out.ray[2]=cur[30];
    out.pixel[0]=1.f/render.x;out.pixel[1]=1.f/render.y;
    out.pixel[2]=p.jitter.x;out.pixel[3]=p.jitter.y;
    out.config[0]=p.nearPlane;out.config[1]=p.farPlane;
    out.config[2]=objectScale;out.config[3]=p.reset?1.f:0.f;
    return out;
}

class Motion {
    friend class InputViews;
    const Api& a;
    VkDescriptorPool pool{};
    Program program;
    const Size size;
    const Graph& owner;
    struct Push { Reproject matrix; float prior[4]; };
    static_assert(sizeof(Push)==112);
    void init(Graph& graph) {
        distance.init(a,size,VK_FORMAT_R32_SFLOAT);
        objects.init(a,{size.x/2,size.y/2},VK_FORMAT_R8G8B8A8_UNORM);
        program.a=&a;
        VkImageView views[]={distance.view,graph.depth.view,graph.motion.view,graph.reactive.view,objects.view,graph.color.view,graph.priorLuma(0)};
        VkDescriptorSetLayoutBinding bindings[std::size(views)]{};
        for(uint32_t j=0;j<std::size(views);++j)bindings[j]={j,(j>0 && j<5)?VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
        VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        di.bindingCount=std::size(bindings);di.pBindings=bindings;
        check(a.CreateDescriptorSetLayout(a.d,&di,nullptr,&program.setLayout),"Motion descriptors");
        VkPushConstantRange constants{VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(Push)};
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount=1;li.pSetLayouts=&program.setLayout;
        li.pushConstantRangeCount=1;li.pPushConstantRanges=&constants;
        check(a.CreatePipelineLayout(a.d,&li,nullptr,&program.layout),"Motion layout");
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize=sizeof(nvr_motion);mi.pCode=nvr_motion;
        check(a.CreateShaderModule(a.d,&mi,nullptr,&program.module),"Motion shader");
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;ci.stage.module=program.module;ci.stage.pName="main";
        ci.layout=program.layout;
        check(a.CreateComputePipelines(a.d,VK_NULL_HANDLE,1,&ci,nullptr,&program.pipeline),"Motion pipeline");
        VkDescriptorPoolSize ps[]={{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,8},{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,6}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=2;pi.poolSizeCount=2;pi.pPoolSizes=ps;
        check(a.CreateDescriptorPool(a.d,&pi,nullptr,&pool),"Motion pool");
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        VkDescriptorSetLayout layouts[]={program.setLayout,program.setLayout};
        alloc.descriptorPool=pool;alloc.descriptorSetCount=2;alloc.pSetLayouts=layouts;
        check(a.AllocateDescriptorSets(a.d,&alloc,program.sets),"Motion descriptor allocation");
        for(unsigned parity=0;parity<2;++parity)for(uint32_t j=0;j<std::size(views);++j) {
            views[6]=graph.priorLuma(parity);
            VkDescriptorImageInfo image{VK_NULL_HANDLE,views[j],VK_IMAGE_LAYOUT_GENERAL};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet=program.sets[parity];w.dstBinding=j;w.descriptorCount=1;
            w.descriptorType=bindings[j].descriptorType;w.pImageInfo=&image;
            a.UpdateDescriptorSets(a.d,1,&w,0,nullptr);
        }
    }
public:
    Image distance,objects;
    Motion(const Api& api,Graph& graph):a(api),size(graph.color.size),owner(graph) {
        try{init(graph);}catch(...){if(pool)a.DestroyDescriptorPool(a.d,pool,nullptr);throw;}
    }
    ~Motion(){if(pool)a.DestroyDescriptorPool(a.d,pool,nullptr);}
    void run(VkCommandBuffer c,const Reproject& p,const VkDescriptorSet* sets=nullptr) {
        a.CmdBindPipeline(c,VK_PIPELINE_BIND_POINT_COMPUTE,program.pipeline);
        a.CmdBindDescriptorSets(c,VK_PIPELINE_BIND_POINT_COMPUTE,program.layout,0,1,(sets?sets:program.sets)+owner.writeIndex(),0,nullptr);
        Float2 uv=owner.priorJitter();
        Push pc{p,{uv.x,uv.y,owner.hasPrevious()?1.f:0.f,0}};
        a.CmdPushConstants(c,program.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(pc),&pc);
        a.CmdDispatch(c,(size.x+7)/8,(size.y+7)/8,1);
    }
};
} // namespace nvr::fsr
