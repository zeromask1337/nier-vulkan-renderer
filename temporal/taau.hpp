#pragma once
#include "motion.hpp"
#include "taau_shaders.hpp"

namespace nvr::fsr {
// One ordered queue. DXVK owns and pins the two display images. Each one
// alternates between storage output and the next frame's sampled history.
class Taau {
public:
    struct Output {
        VkImage image;
        VkImageView srv,storage;
        VkImageLayout sampled;
    };
    struct Source {
        VkImage image;
        VkImageLayout layout;
    };
    using History=std::array<Output,2>;
    using Inputs=std::array<Source,2>;
private:
    const Api& a;
    const Size input,display;
    const History history;
    Image objects,clipA,clipB,reactive;
    VkSampler linear{},point{};
    VkDescriptorSetLayout schema{};
    VkPipelineLayout layout{};
    VkPipeline velocity{},split{},fused{};
    unsigned parity=0;
    bool initial=true;
    struct Push { Reproject matrix; float screen[4]; };
    static_assert(sizeof(Push)==112);

    static constexpr auto texture=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    static constexpr auto storage=VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    static constexpr auto read=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    static constexpr auto general=VK_IMAGE_LAYOUT_GENERAL;
    static constexpr auto undefined=VK_IMAGE_LAYOUT_UNDEFINED;
    static constexpr auto transferSrc=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    static constexpr auto transferDst=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    static constexpr auto compute=VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    static constexpr auto transfer=VK_PIPELINE_STAGE_TRANSFER_BIT;
    static constexpr auto shader=VK_SHADER_STAGE_COMPUTE_BIT;
    static constexpr VkPipelineStageFlags readers=compute|VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    static constexpr VkPipelineStageFlags scene=readers|transfer|VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    static constexpr VkAccessFlags writes=VK_ACCESS_TRANSFER_WRITE_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|
                                          VK_ACCESS_SHADER_WRITE_BIT;
    static constexpr VkAccessFlags accesses=writes|VK_ACCESS_TRANSFER_READ_BIT|
                                            VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_SHADER_READ_BIT;
    // Bindings 3 and 5 belong to the unused standalone velocity variant.
    static constexpr VkDescriptorSetLayoutBinding slots[]={
        {0,texture,1,shader,nullptr}, {1,texture,1,shader,nullptr}, {2,storage,1,shader,nullptr},
        {7,texture,1,shader,nullptr}, {8,storage,1,shader,nullptr},
        {4,storage,1,shader,nullptr}, {6,texture,1,shader,nullptr},
        {9,storage,1,shader,nullptr}, {10,storage,1,shader,nullptr},
        {11,texture,1,shader,nullptr}, {12,texture,1,shader,nullptr}
    };

    void sampler(VkSampler& dst,VkFilter filter) {
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter=si.minFilter=filter;
        si.addressModeU=si.addressModeV=si.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        check(a.CreateSampler(a.d,&si,nullptr,&dst),"TAAU sampler");
    }
    template<size_t N>
    void pipeline(VkPipeline& dst,const uint32_t (&words)[N]) {
        VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mi.codeSize=sizeof(words);mi.pCode=words;
        VkShaderModule module{};
        check(a.CreateShaderModule(a.d,&mi,nullptr,&module),"TAAU shader");
        VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        ci.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage=shader;ci.stage.module=module;ci.stage.pName="main";
        ci.layout=layout;
        auto result=a.CreateComputePipelines(a.d,VK_NULL_HANDLE,1,&ci,nullptr,&dst);
        a.DestroyShaderModule(a.d,module,nullptr);
        check(result,"TAAU pipeline");
    }
    void init() {
        objects.init(a,{input.x/2,input.y/2},VK_FORMAT_R8G8B8A8_UNORM);
        if(!native()) {
            clipA.init(a,input,VK_FORMAT_R16G16B16A16_SFLOAT);
            clipB.init(a,input,VK_FORMAT_R16G16B16A16_SFLOAT);
            reactive.init(a,input,VK_FORMAT_R8_UNORM);
        }
        sampler(linear,VK_FILTER_LINEAR);
        sampler(point,VK_FILTER_NEAREST);
        VkDescriptorSetLayoutCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        di.bindingCount=std::size(slots);di.pBindings=slots;
        check(a.CreateDescriptorSetLayout(a.d,&di,nullptr,&schema),"TAAU descriptors");
        VkPushConstantRange range{shader,0,sizeof(Push)};
        VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        li.setLayoutCount=1;li.pSetLayouts=&schema;
        li.pushConstantRangeCount=1;li.pPushConstantRanges=&range;
        check(a.CreatePipelineLayout(a.d,&li,nullptr,&layout),"TAAU layout");
        pipeline(velocity,module_velocity_split);
        pipeline(split,module_taau_split);
        pipeline(fused,module_taau_fused);
    }
    void release() {
        for(auto p:{velocity,split,fused})if(p)a.DestroyPipeline(a.d,p,nullptr);
        if(layout)a.DestroyPipelineLayout(a.d,layout,nullptr);
        if(schema)a.DestroyDescriptorSetLayout(a.d,schema,nullptr);
        for(auto s:{linear,point})if(s)a.DestroySampler(a.d,s,nullptr);
    }

public:
    // Immutable for the lifetime of an input pair. Retiring command lists
    // may still own this pool after a resize or a DXVK image relocation.
    class Bindings {
        friend class Taau;
        const Api api;
        VkDescriptorPool pool{};
        VkDescriptorSet sets[2]{};
        Image copies[2];
        void bind(const Taau& t,unsigned p) {
            const auto& prev=t.history[1-p];
            VkDescriptorImageInfo images[]={
                {t.linear,color?color:copies[0].view,read},
                {t.point,distance?distance:copies[1].view,read},
                {VK_NULL_HANDLE,t.objects.view,general},
                {t.linear,prev.srv,prev.sampled},
                {VK_NULL_HANDLE,t.history[p].storage,general},
                {VK_NULL_HANDLE,t.reactive.view,general}, {t.point,t.reactive.view,general},
                {VK_NULL_HANDLE,t.clipA.view,general}, {VK_NULL_HANDLE,t.clipB.view,general},
                {t.point,t.clipA.view,general}, {t.point,t.clipB.view,general}
            };
            static_assert(std::size(images)==std::size(slots));
            VkWriteDescriptorSet updates[std::size(slots)]{};
            // Only the first five bindings are statically used by fused AA.
            const uint32_t count=t.native()?5:std::size(slots);
            for(uint32_t j=0;j<count;++j) {
                auto& w=updates[j];
                w.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                w.dstSet=sets[p];w.dstBinding=slots[j].binding;
                w.descriptorCount=1;w.descriptorType=slots[j].descriptorType;
                w.pImageInfo=&images[j];
            }
            api.UpdateDescriptorSets(api.d,count,updates,0,nullptr);
        }
    public:
        const VkImageView color,distance;
        Bindings(const Taau& t,VkImageView rgb,VkImageView depth):api(t.a),color(rgb),distance(depth) {
            if(bool(rgb)!=bool(depth))throw std::invalid_argument("Incomplete TAAU input pair");
            if(!color) {
                copies[0].init(api,t.input,VK_FORMAT_B10G11R11_UFLOAT_PACK32,1,false);
                copies[1].init(api,t.input,VK_FORMAT_R32_SFLOAT,1,false);
            }
            VkDescriptorPoolSize counts[]={{texture,12},{storage,10}};
            VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            pi.maxSets=2;pi.poolSizeCount=std::size(counts);pi.pPoolSizes=counts;
            check(api.CreateDescriptorPool(api.d,&pi,nullptr,&pool),"TAAU descriptor pool");
            VkDescriptorSetLayout layouts[]={t.schema,t.schema};
            VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            alloc.descriptorPool=pool;alloc.descriptorSetCount=2;alloc.pSetLayouts=layouts;
            try {
                check(api.AllocateDescriptorSets(api.d,&alloc,sets),"TAAU descriptor sets");
                for(unsigned p=0;p<2;++p)bind(t,p);
            } catch(...) {
                api.DestroyDescriptorPool(api.d,pool,nullptr);
                throw;
            }
        }
        ~Bindings(){api.DestroyDescriptorPool(api.d,pool,nullptr);}
    };

    Taau(const Api& api,Size render,Size target,const History& outputs)
        :a(api),input(render),display(target),history(outputs) {
        if(input.x<64 || input.y<64 || display.x<input.x || display.y<input.y ||
           display.x>8192 || display.y>8192 || history[0].image==history[1].image)
            throw std::invalid_argument("Invalid TAAU extent or history");
        for(const auto& h:history)
            if(!h.image || !h.srv || !h.storage || (h.sampled!=read && h.sampled!=general))
                throw std::invalid_argument("Invalid TAAU display views");
        try {init();}catch(...){release();throw;}
    }
    ~Taau(){release();}
    bool native() const {return input==display;}
    uint64_t imageBytes() const {
        uint64_t total=0;
        for(auto image:{objects.handle,clipA.handle,clipB.handle,reactive.handle,history[0].image,history[1].image}) {
            if(!image)continue;
            VkMemoryRequirements req;
            a.GetImageMemoryRequirements(a.d,image,&req);
            total+=req.size;
        }
        return total;
    }

private:
    static constexpr VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
    struct Barriers {
        // Two scene inputs, one destination, and three split intermediates.
        VkImageMemoryBarrier images[6]{};
        uint32_t count=0;
        void add(VkImage image,VkImageLayout from,VkImageLayout to,VkAccessFlags src,VkAccessFlags dst) {
            auto& b=images[count++];
            b.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            b.srcAccessMask=from==undefined?0:src;b.dstAccessMask=dst;
            b.oldLayout=from;b.newLayout=to;
            b.srcQueueFamilyIndex=b.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
            b.image=image;b.subresourceRange=range;
        }
        void emit(const Api& a,VkCommandBuffer cmd,VkPipelineStageFlags src,VkPipelineStageFlags dst) const {
            a.CmdPipelineBarrier(cmd,src,dst,0,0,nullptr,0,nullptr,count,images);
        }
    };
    void initialize(VkCommandBuffer cmd) const {
        // The resolve samples history even when reset discards the sample.
        // Seed just its first read image. The other one is fully overwritten.
        const auto& prev=history[1];
        Barriers before,after;
        for(auto image:{objects.handle,prev.image})
            before.add(image,undefined,transferDst,0,VK_ACCESS_TRANSFER_WRITE_BIT);
        before.emit(a,cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,transfer);
        const VkClearColorValue neutral{{.5f,.5f,0.f,0.f}},black{};
        a.CmdClearColorImage(cmd,objects.handle,transferDst,&neutral,1,&range);
        a.CmdClearColorImage(cmd,prev.image,transferDst,&black,1,&range);
        after.add(objects.handle,transferDst,general,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT);
        after.add(prev.image,transferDst,prev.sampled,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT);
        after.emit(a,cmd,transfer,compute);
    }
    void import(VkCommandBuffer cmd,const Bindings& bindings,const Inputs& inputs) const {
        Barriers before,after;
        for(unsigned j=0;j<2;++j) {
            const auto& src=inputs[j];
            const auto dst=bindings.copies[j].handle;
            before.add(src.image,src.layout,transferSrc,writes,VK_ACCESS_TRANSFER_READ_BIT);
            before.add(dst,undefined,transferDst,0,VK_ACCESS_TRANSFER_WRITE_BIT);
            after.add(src.image,transferSrc,src.layout,VK_ACCESS_TRANSFER_READ_BIT,accesses);
            after.add(dst,transferDst,read,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT);
        }
        before.emit(a,cmd,scene,transfer);
        VkImageCopy region{};
        region.srcSubresource=region.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        region.extent={input.x,input.y,1};
        for(unsigned j=0;j<2;++j)
            a.CmdCopyImage(cmd,inputs[j].image,transferSrc,bindings.copies[j].handle,transferDst,1,&region);
        after.emit(a,cmd,transfer,scene);
    }
    void dispatch(VkCommandBuffer cmd,VkPipeline pipe,Size size) const {
        a.CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,pipe);
        a.CmdDispatch(cmd,(size.x+7)/8,(size.y+7)/8,1);
    }
public:
    // Inputs leave in their original layouts. Both histories leave in the
    // sampled layout used by the scene composite and the next dispatch.
    unsigned run(VkCommandBuffer cmd,const Bindings& bindings,const Inputs& inputs,Reproject matrix) {
        if(initial) {
            initialize(cmd);
            matrix.config[3]=1.f;
        }
        if(matrix.config[3]!=0.f)parity=0;
        const auto& dst=history[parity];
        Barriers before,after;
        if(bindings.color) {
            for(const auto& src:inputs) {
                before.add(src.image,src.layout,read,writes,VK_ACCESS_SHADER_READ_BIT);
                after.add(src.image,read,src.layout,VK_ACCESS_SHADER_READ_BIT,accesses);
            }
        }else import(cmd,bindings,inputs);
        // Also orders a consecutive write to slot zero on a camera cut.
        before.add(dst.image,initial?undefined:dst.sampled,general,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_SHADER_WRITE_BIT);
        if(!native()) {
            for(auto image:{clipA.handle,clipB.handle,reactive.handle})
                before.add(image,initial?undefined:general,general,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_SHADER_WRITE_BIT);
        }
        before.emit(a,cmd,bindings.color?scene:readers,compute);

        Push push{matrix,{1.f/display.x,1.f/display.y,float(input.x)/display.x,float(input.y)/display.y}};
        a.CmdBindDescriptorSets(cmd,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&bindings.sets[parity],0,nullptr);
        a.CmdPushConstants(cmd,layout,shader,0,sizeof(push),&push);
        if(!native()) {
            dispatch(cmd,velocity,input);
            VkMemoryBarrier ready{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            ready.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
            ready.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
            a.CmdPipelineBarrier(cmd,compute,compute,0,1,&ready,0,nullptr,0,nullptr);
        }
        dispatch(cmd,native()?fused:split,display);
        after.add(dst.image,general,dst.sampled,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT);
        after.emit(a,cmd,compute,bindings.color?scene:readers);
        initial=false;
        const unsigned written=parity;
        parity=1-parity;
        return written;
    }
};
} // namespace nvr::fsr
