#pragma once
#include "api.hpp"
#include "fsr_stages.hpp"
#include <string_view>
#include <cstring>
#include <iterator>

namespace nvr::fsr {
using Name=std::string_view;
inline bool prefix(Name n,Name key){return n.substr(0,key.size())==key;}
inline uint32_t mips(Size s){
    uint32_t n=0;
    for(uint32_t v=std::max(s.x,s.y);v>1 && n<12;v/=2)++n;
    return n;
}

struct Program {
    const Api* a=nullptr;
    VkDescriptorSetLayout setLayout{};
    VkPipelineLayout layout{};
    VkPipeline pipeline{};
    VkShaderModule module{};
    VkDescriptorSet sets[2]{};
    static VkDescriptorType type(Name n) {
        if(prefix(n,"cb"))return VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        if(prefix(n,"s_"))return VK_DESCRIPTOR_TYPE_SAMPLER;
        if(prefix(n,"r_"))return VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        if(prefix(n,"rw_"))return VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        throw std::invalid_argument("Unknown FSR descriptor type");
    }
    void init(const Api& api,VkDescriptorPool pool,const Shader& s){
        a=&api;
        std::vector<VkDescriptorSetLayoutBinding> slots;
        for(size_t j=0;j<s.count;++j) {
            auto slot=s.slots[j];
            slots.push_back({slot.binding,type(slot.name),1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr});
        }
        VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        di.bindingCount=uint32_t(slots.size());di.pBindings=slots.data();
        check(a->CreateDescriptorSetLayout(a->d,&di,nullptr,&setLayout),"descriptor layout");
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount=1;li.pSetLayouts=&setLayout;
        check(a->CreatePipelineLayout(a->d,&li,nullptr,&layout),"pipeline layout");
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize=s.bytes;mi.pCode=s.code;
        check(a->CreateShaderModule(a->d,&mi,nullptr,&module),"shader module");
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;
        ci.stage.module=module;ci.stage.pName="main";ci.layout=layout;
        check(a->CreateComputePipelines(a->d,VK_NULL_HANDLE,1,&ci,nullptr,&pipeline),s.name);
        a->DestroyShaderModule(a->d,module,nullptr);module=VK_NULL_HANDLE;
        VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        alloc.descriptorPool=pool;alloc.descriptorSetCount=1;alloc.pSetLayouts=&setLayout;
        for(auto& set:sets)check(a->AllocateDescriptorSets(a->d,&alloc,&set),"descriptor allocation");
    }
    ~Program(){
        if(module)a->DestroyShaderModule(a->d,module,nullptr);
        if(pipeline)a->DestroyPipeline(a->d,pipeline,nullptr);
        if(layout)a->DestroyPipelineLayout(a->d,layout,nullptr);
        if(setLayout)a->DestroyDescriptorSetLayout(a->d,setLayout,nullptr);
    }
};
// Stable input/output surfaces allow command buffers from multiple frames in
// flight without updating descriptors in use. Call begin before writing inputs.
// Record each frame once. Submit on one queue in the same order as recorded.
using StageSets=std::array<std::array<VkDescriptorSet,2>,std::size(stages)>;
class Graph {
    friend class InputViews;
    const Api& a;
    const Size render,display;
    const uint32_t seq;
    // The caller must keep this view stable until every submitted frame retires.
    const VkImageView destination;
    Size groups[std::size(stages)]{};
    uint32_t parity=0;
    bool started=false,open=false;
    Float2 previous{};
    float frame=0;
    VkSampler point{},linear{};
    VkDescriptorPool pool{};
    Program programs[std::size(stages)];
    Buffer constants,spd,weights;
    Image currentLuma[2],history[2],accum[2],internal[2];
    Image dilatedMotion,dilatedDepth,previousDepth,farthest,farthestMip,spdPyramid,atomic,frameInfo;
    Image change,instability,reactiveMasks,locks,empty,exposure,lanczos;
    std::vector<Image*> resources;
    uint64_t allocated=0;
    void image(Image& i,Size s,VkFormat format,uint32_t m=1,bool storage=true) {
        i.init(a,s,format,m,storage);
        VkMemoryRequirements req;
        a.GetImageMemoryRequirements(a.d,i.handle,&req);
        allocated+=req.size;
        resources.push_back(&i);
    }
    VkImageView find(Name n,unsigned p) const {
        if(n=="r_input_color_jittered")return color.view;
        if(n=="r_input_depth")return depth.view;
        if(n=="r_input_motion_vectors")return motion.view;
        if(n=="r_input_exposure")return exposure.view;
        if(n=="r_reactive_mask")return reactive.view;
        if(n=="r_transparency_and_composition_mask")return empty.view;
        if(n=="rw_upscaled_output")return destination ? destination : output.view;
        if(n=="r_previous_luma")return currentLuma[1-p].view;
        if(n=="rw_current_luma" || n=="r_current_luma")return currentLuma[p].view;
        if(n=="r_accumulation")return accum[1-p].view;
        if(n=="rw_accumulation")return accum[p].view;
        if(n=="r_luma_history")return history[1-p].view;
        if(n=="rw_luma_history")return history[p].view;
        if(n=="r_internal_upscaled_color")return internal[1-p].view;
        if(n=="rw_internal_upscaled_color")return internal[p].view;
        if(n=="r_spd_mips")return spdPyramid.view;
        if(prefix(n,"rw_spd_mip") && n.size()==11 && n.back()>='0' && n.back()<='5')
            return spdPyramid.mip[n.back()-'0'];
        if(prefix(n,"rw_"))n.remove_prefix(3);
        else if(prefix(n,"r_"))n.remove_prefix(2);
        if(n=="dilated_motion_vectors")return dilatedMotion.view;
        if(n=="dilated_depth")return dilatedDepth.view;
        if(n=="reconstructed_previous_nearest_depth")return previousDepth.view;
        if(n=="farthest_depth")return farthest.view;
        if(n=="farthest_depth_mip1")return farthestMip.view;
        if(n=="spd_global_atomic")return atomic.view;
        if(n=="frame_info")return frameInfo.view;
        if(n=="shading_change")return change.view;
        if(n=="luma_instability")return instability.view;
        if(n=="dilated_reactive_masks")return reactiveMasks.view;
        if(n=="new_locks")return locks.view;
        if(n=="lanczos_lut")return lanczos.view;
        throw std::invalid_argument("Unknown FSR image "+std::string(n));
    }
    void bind(const Program& program,const Shader& s,unsigned p){
        for(size_t j=0;j<s.count;++j) {
            Name n=s.slots[j].name;
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet=program.sets[p];
            w.dstBinding=s.slots[j].binding;
            w.descriptorCount=1;
            w.descriptorType=Program::type(n);
            VkDescriptorImageInfo im{};
            VkDescriptorBufferInfo b{};
            if(w.descriptorType==VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER) {
                if(n!="cbSPD" && n!="cbFSR3Upscaler")throw std::invalid_argument("Unknown FSR constant block");
                auto& buffer=n=="cbSPD"?spd:constants;
                b={buffer.handle,0,buffer.bytes};
                w.pBufferInfo=&b;
            }else{
                if(w.descriptorType==VK_DESCRIPTOR_TYPE_SAMPLER)
                    im.sampler=n=="s_PointClamp"?point:linear;
                else {
                    im.imageView=find(n,p);
                    im.imageLayout=VK_IMAGE_LAYOUT_GENERAL;
                }
                w.pImageInfo=&im;
            }
            a.UpdateDescriptorSets(a.d,1,&w,0,nullptr);
        }
    }
    void sampler(VkSampler& dst,VkFilter f) {
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter=si.minFilter=f;
        si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.maxLod=VK_LOD_CLAMP_NONE;
        check(a.CreateSampler(a.d,&si,nullptr,&dst),"FSR sampler");
    }
    void release(){
        if(pool)a.DestroyDescriptorPool(a.d,pool,nullptr);
        if(point)a.DestroySampler(a.d,point,nullptr);
        if(linear)a.DestroySampler(a.d,linear,nullptr);
    }
    void init(VkFormat format) {
        Size half{render.x/2,render.y/2};
        const Size one{1,1};
        image(color,render,format);
        image(depth,render,VK_FORMAT_R32_SFLOAT);
        image(motion,render,VK_FORMAT_R16G16_SFLOAT);
        image(reactive,render,VK_FORMAT_R8_UNORM);
        if(!destination)image(output,display,format);
        for(unsigned j=0;j<2;++j) {
            image(currentLuma[j],render,VK_FORMAT_R16_SFLOAT);
            // The upstream Vulkan image declaration for rw_luma_history
            // specifies rgba8. Match SPIR-V, including on the read side.
            image(history[j],render,VK_FORMAT_R8G8B8A8_UNORM);
            image(accum[j],render,VK_FORMAT_R8_UNORM);
            image(internal[j],display,VK_FORMAT_R16G16B16A16_SFLOAT);
        }
        image(dilatedMotion,render,VK_FORMAT_R16G16_SFLOAT);
        image(dilatedDepth,render,VK_FORMAT_R32_SFLOAT);
        image(previousDepth,render,VK_FORMAT_R32_UINT);
        image(farthest,render,VK_FORMAT_R16_SFLOAT);
        image(farthestMip,half,VK_FORMAT_R16_SFLOAT);
        image(spdPyramid,half,VK_FORMAT_R16G16_SFLOAT,6);
        image(atomic,one,VK_FORMAT_R32_UINT);
        image(frameInfo,one,VK_FORMAT_R32G32B32A32_SFLOAT);
        image(change,half,VK_FORMAT_R8_UNORM);
        image(instability,render,VK_FORMAT_R16_SFLOAT);
        image(reactiveMasks,render,VK_FORMAT_R8G8B8A8_UNORM);
        image(locks,display,VK_FORMAT_R8_UNORM);
        image(empty,one,VK_FORMAT_R8_UNORM);
        image(exposure,one,VK_FORMAT_R32G32_SFLOAT,1,false);
        image(lanczos,{128,1},VK_FORMAT_R16_SNORM,1,false);
        sampler(point,VK_FILTER_NEAREST);
        sampler(linear,VK_FILTER_LINEAR);
        constexpr auto u=VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        constants.init(a,sizeof(Constants),u);
        spd.init(a,sizeof(Spd),u);
        weights.init(a,256,VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        VkDescriptorPoolSize counts[]={{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,32},
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,128},{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,128},
            {VK_DESCRIPTOR_TYPE_SAMPLER,32}};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets=2*std::size(stages);pi.poolSizeCount=std::size(counts);pi.pPoolSizes=counts;
        check(a.CreateDescriptorPool(a.d,&pi,nullptr,&pool),"FSR pool");
        for(size_t j=0;j<std::size(stages);++j) {
            auto& stage=stages[j];
            auto& program=programs[j];
            program.init(a,pool,stage);
            for(unsigned p=0;p<2;++p)bind(program,stage,p);
            auto div=[](Size s,uint32_t t){return Size{(s.x+t-1)/t,(s.y+t-1)/t};};
            Name n=stage.name;
            bool pyramid=n=="luma_pyramid" || n=="shading_change_pyramid";
            if(stage.x!=(pyramid?256u:8u)||stage.y!=(pyramid?1u:8u)||stage.z!=1)
                throw std::invalid_argument("Unsupported FSR group size");
            groups[j]=pyramid?div(render,64):div(n=="accumulate"?display:n=="shading_change"?half:render,8);
        }
    }
    void initialize(VkCommandBuffer c) {
        for(auto* r:resources)r->transition(c,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_GENERAL);
        for(auto* r:resources)if(r!=&lanczos)r->clear(c);
        auto sinc=[](double x){return x==0 ? 1.0:std::sin(x)/x;};
        alignas(4) int16_t table[128];
        for(unsigned j=0;j<128;++j) {
            double x=j*6.2831853071795864769/127;
            table[j]=int16_t(std::round(32767*sinc(x)*sinc(.5*x)));
        }
        a.CmdUpdateBuffer(c,weights.handle,0,sizeof(table),table);
        a.barrier(c);
        VkBufferImageCopy copy{};
        copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        copy.imageExtent={128,1,1};
        a.CmdCopyBufferToImage(c,weights.handle,lanczos.handle,VK_IMAGE_LAYOUT_GENERAL,1,&copy);
        a.barrier(c);
    }
public:
    Image color,depth,motion,reactive,output;
    VkImageView priorLuma(unsigned p) const {return currentLuma[1-p].view;}
    uint32_t writeIndex() const {return parity;}
    Float2 priorJitter() const {return previous;}
    bool hasPrevious() const {return started;}
    Graph(const Api& api,Size input,Size target,VkFormat format=VK_FORMAT_R16G16B16A16_SFLOAT,
          VkImageView external=VK_NULL_HANDLE)
        :a(api),render(input),display(target),seq(input.x?phases(input,target):0),destination(external) {
        if(input.x<64 || input.y<64 || target.x<input.x || target.y<input.y ||
           target.x>8192 || target.y>8192 || format==VK_FORMAT_UNDEFINED)
            throw std::invalid_argument("Unsupported FSR extent or format");
        try {init(format);}catch(...){release();throw;}
    }
    Graph(const Graph&)=delete;
    Graph& operator=(const Graph&)=delete;
    ~Graph(){release();}
    uint64_t imageBytes() const {return allocated;}
    void begin(VkCommandBuffer c) {
        if(open)throw std::logic_error("FSR frame already open");
        if(!started)initialize(c);else a.barrier(c);
        open=true;
    }
    void run(VkCommandBuffer c,const Parameters& params,VkQueryPool timing=VK_NULL_HANDLE,
             uint32_t first=0,const StageSets* sets=nullptr) {
        if(!open)throw std::logic_error("FSR begin is required");
        bool reset=params.reset||!started;
        float znear=params.nearPlane,zfar=params.farPlane;
        if(!(znear>0 && znear<zfar && std::isfinite(zfar) && params.tanHalfVertical>0 &&
             std::isfinite(params.tanHalfVertical) && params.exposureRatio>0))
            throw std::invalid_argument("Invalid FSR camera or exposure");
        const float q=zfar/(zfar-znear);
        const float vertical=params.tanHalfVertical;
        const float horizontal=vertical*float(render.x)/float(render.y);
        frame=reset?0.0f:frame+1;
        Constants cb{render,render,display,display,render,display,
            {q,-q*znear,horizontal,vertical},params.jitter,reset?params.jitter:previous,
            params.motionScale,{float(render.x)/display.x,float(render.y)/display.y},{},
            horizontal,float(seq),std::clamp(params.seconds,0.f,1.f),params.exposureRatio,1,frame};
        Spd downsample{mips(render),
                       groups[1].x*groups[1].y,{},render};
        a.barrier(c);
        if(timing)a.CmdWriteTimestamp(c,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timing,first++);
        a.CmdUpdateBuffer(c,constants.handle,0,sizeof(cb),&cb);
        a.CmdUpdateBuffer(c,spd.handle,0,sizeof(downsample),&downsample);
        if(reset) {
            VkClearColorValue exposureInit{{-1,1,0,0}};
            frameInfo.clear(c,exposureInit);
            accum[1-parity].clear(c);
            currentLuma[1-parity].clear(c);
            history[1-parity].clear(c);
            internal[1-parity].clear(c);
            locks.clear(c);
        }
        VkClearColorValue farthestValue{};
        farthestValue.uint32[0]=0x3f800000u;
        previousDepth.clear(c,farthestValue);
        atomic.clear(c);
        spdPyramid.clear(c);
        a.barrier(c);
        if(timing)a.CmdWriteTimestamp(c,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timing,first++);
        for(size_t j=0;j<std::size(stages);++j) {
            auto& p=programs[j];
            a.CmdBindPipeline(c,VK_PIPELINE_BIND_POINT_COMPUTE,p.pipeline);
            const auto set=sets && (*sets)[j][parity] ? (*sets)[j][parity] : p.sets[parity];
            a.CmdBindDescriptorSets(c,VK_PIPELINE_BIND_POINT_COMPUTE,p.layout,0,1,&set,0,nullptr);
            a.CmdDispatch(c,groups[j].x,groups[j].y,1);
            // Within FSR only compute shaders access the internal resources.
            // Retain full dependencies at entry, transfer and handoff boundaries.
            if (j+1==std::size(stages)) {
                a.barrier(c);
            } else {
                VkMemoryBarrier dependency{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
                dependency.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
                dependency.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
                a.CmdPipelineBarrier(c,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&dependency,0,nullptr,0,nullptr);
            }
            if(timing)a.CmdWriteTimestamp(c,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,timing,first++);
        }
        previous=params.jitter;
        parity=1-parity;
        started=true;
        open=false;
    }
};
} // namespace nvr::fsr
