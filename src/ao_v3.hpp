#pragma once
#include "v3_inputs.hpp"
#include <cstdio>

namespace nvr {
namespace modern {
#include "v3/linear.inc"
#include "v32/linear.inc"
}

// Private descriptor pools are owned by command-buffer recordings. Recycle
// only at a new recording, never by frame count or during an in-flight use.
struct AoV3 : V3Inputs {
    static constexpr auto gfx=VK_PIPELINE_BIND_POINT_GRAPHICS;
    static constexpr auto r32=VK_FORMAT_R32_SFLOAT,r8=VK_FORMAT_R8_UNORM;
    static constexpr auto sampled=VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    static constexpr unsigned cutoff=0x3ba38392;
    const bool extended=fsrOptions();
    unsigned bits{};
    VkDevice d{};
    Dispatch api{};
    std::mutex guard;
    bool stopped{};
    unsigned linHits{},fullHits{},fallbacks{},rejectMask{},inputRejectMask{};
    void reject(unsigned reason){++fallbacks;rejectMask|=reason;}
    void report(){
        std::lock_guard lock(guard);
        std::fprintf(stderr,"NVR aoV3Lin4Hits=%u aoV3R16FullHits=%u aoV3Fallbacks=%u aoV3RejectMask=%x aoV3InputRejectMask=%x\n",
            linHits,fullHits,fallbacks,rejectMask,inputRejectMask);
    }
    template<class F> void update(F action) noexcept {
        std::lock_guard lock(guard);
        if(stopped)return;
        try{action();}catch(...){stopped=true;reject(128);}
    }
#define AO_API(X) X(CreateSampler) X(DestroySampler) \
    X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) X(CreatePipelineLayout) X(DestroyPipelineLayout) \
    X(CreateDescriptorPool) X(DestroyDescriptorPool) X(ResetDescriptorPool) X(AllocateDescriptorSets) \
    X(UpdateDescriptorSets) X(CmdBindDescriptorSets) X(CmdDraw)
#define DECLARE(n) PFN_vk##n n{};
    AO_API(DECLARE)
#undef DECLARE
    struct Layout {
        VkPipelineLayout linear{};
    };
    struct Program {unsigned pass{}; VkPipelineLayout layout{}; VkPipeline a{},b{},aGrid{},bGrid{};};
    struct Bound {
        VkPipelineLayout layout{};
        std::array<VkDescriptorSet,3> set{};
        void bind(VkPipelineLayout l,unsigned first,unsigned n,const VkDescriptorSet* data,unsigned dynamic){
            if(l!=layout || dynamic)set={};
            layout=l;
            if(!dynamic)for(unsigned j=0;j<n && first+j<set.size();j++)set[first+j]=data[j];
        }
    };
    uint64_t epoch{};
    struct BatchWrites {
        Slot values[3]{};
        unsigned bindings[3]{},count{};
        void add(unsigned binding,Slot value){
            bindings[count]=binding;values[count++]=value;
        }
        bool same(const BatchWrites& b)const{
            if(count!=b.count)return false;
            for(unsigned i=0;i<count;i++){
                auto& a=values[i];auto& v=b.values[i];
                if(bindings[i]!=b.bindings[i] || a.type!=v.type ||
                   a.image.sampler!=v.image.sampler || a.image.imageView!=v.image.imageView ||
                   a.image.imageLayout!=v.image.imageLayout)return false;
            }
            return true;
        }
    };
    struct Cached {
        BatchWrites inputs;
        VkDescriptorSet sets[2]{};
        uint64_t epoch{};
    };
    struct Cmd {
        VkDescriptorPool pool{};
        unsigned allocated{};
        std::unordered_map<unsigned,Cached> cache;
        Bound graphics{};
        VkImageView target{};
        unsigned w{},h{},vw{},vh{},sw{},sh{};
        bool attached{};
    };
    Recordings<Cmd> commands;
    FastHandles hotPipelines;
    template<class F> void record(VkCommandBuffer cmd,F action) noexcept {
        try{action(commands.local(cmd,guard));}
        catch(...){update([&]{stopped=true;reject(128);});}
    }
    void forgetSet(VkDescriptorSet set){sets.erase(set);}
    std::unordered_map<VkPipelineLayout,Layout> layouts;
    std::unordered_map<VkPipeline,Program> programs;
    VkSampler sampler{};
    VkDescriptorSetLayout samplers{},textures{};
    ~AoV3(){
        for(auto& [key,p]:programs)release(p);
        for(auto& [key,c]:commands)if(c.pool)DestroyDescriptorPool(d,c.pool,nullptr);
        for(auto& [key,l]:layouts)if(l.linear)DestroyPipelineLayout(d,l.linear,nullptr);
        for(auto s:{samplers,textures})if(s)DestroyDescriptorSetLayout(d,s,nullptr);
        if(sampler)DestroySampler(d,sampler,nullptr);
    }
    void release(Program p){
        for(auto h:{p.a,p.b,p.aGrid,p.bGrid})if(h)api.destroy(d,h,nullptr);
    }
    bool init(VkDevice device,Dispatch dispatch,PFN_vkGetDeviceProcAddr next,unsigned mode,
              VkPhysicalDevice gpu,VkInstance instance,PFN_vkGetInstanceProcAddr get){
        d=device;api=dispatch;bits=mode;
#define LOAD(n) n=(PFN_vk##n)next(d,"vk" #n); if(!n)return false;
        AO_API(LOAD)
#undef LOAD
#undef AO_API
        auto formats=(PFN_vkGetPhysicalDeviceFormatProperties)get(instance,"vkGetPhysicalDeviceFormatProperties");
        if(!formats)return false;
        VkFormatProperties f{};
        formats(gpu,r8,&f);
        if(!(f.optimalTilingFeatures&VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT))bits=0;
        if(!bits)return false;
        auto create=[&](VkDescriptorSetLayout& dst,std::initializer_list<VkDescriptorSetLayoutBinding> b){
            VkDescriptorSetLayoutCreateInfo i{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,nullptr,0,unsigned(b.size()),b.begin()};
            return !CreateDescriptorSetLayout(d,&i,nullptr,&dst);
        };
        constexpr auto fs=VK_SHADER_STAGE_FRAGMENT_BIT;
        VkSamplerCreateInfo s{};s.sType=VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        s.magFilter=s.minFilter=VK_FILTER_LINEAR;
        s.addressModeU=s.addressModeV=s.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if(CreateSampler(d,&s,nullptr,&sampler) ||
           !create(samplers,{{1,VK_DESCRIPTOR_TYPE_SAMPLER,1,fs,nullptr}}) ||
           !create(textures,{{0,sampled,1,fs,nullptr},{1,sampled,1,fs,nullptr}}))return false;
        return true;
    }
    void layout(VkPipelineLayout key,const VkPipelineLayoutCreateInfo& p){
        if(p.flags || p.pNext || p.setLayoutCount!=3)return;
        auto& l=layouts[key];
        VkDescriptorSetLayout s[]={samplers,textures,p.pSetLayouts[2]};
        auto copy=p;copy.pSetLayouts=s;
        if(CreatePipelineLayout(d,&copy,nullptr,&l.linear))l.linear={};
    }
    void prepare(VkPipeline key,const VkGraphicsPipelineCreateInfo& p,ScreenPass pass){
        if(!layouts.count(p.layout))return;
        auto& layout=layouts.at(p.layout);
        if((pass==ScreenPass::smooth && (bits&1)) || (pass==ScreenPass::upsample && (bits&2))){
            if(!layout.linear)return;
            hotLayouts.add(p.layout);hotPipelines.add(key);
            auto alt=p;alt.layout=layout.linear;
            auto& prog=programs[key];prog.layout=p.layout;
            PipelineFactory factory(d,api);
            if(pass==ScreenPass::smooth){
                prog.pass=14;
                prog.a=factory.fragment(alt,modern::R14_LIN4);
                prog.b=factory.fragment(alt,modern::R15_LIN4);
                if(extended){
                    prog.aGrid=factory.fragment(alt,modern::R14_LIN4_GRID);
                    prog.bGrid=factory.fragment(alt,modern::R15_LIN4_GRID);
                }
            }else{
                prog.pass=16;
                prog.a=factory.fragment(alt,modern::R16_LIN_FULLDEPTH);
                if(extended)prog.aGrid=factory.fragment(alt,modern::R16_LIN_FULLDEPTH_GRID);
            }
        }
    }
    void begin(VkCommandBuffer cmd){
        auto it=commands.find(cmd);
        if(it==commands.end())return;
        auto& c=it->second;
        Cmd next;
        next.pool=c.pool;
        if(c.pool && c.allocated>=12){
            if(ResetDescriptorPool(d,c.pool,0)){DestroyDescriptorPool(d,c.pool,nullptr);next.pool={};}
        }else{
            next.cache=std::move(c.cache);next.allocated=c.allocated;
        }
        c=std::move(next);
    }
    VkDescriptorSet allocate(Cmd& c,VkDescriptorSetLayout l){
        if(!l)return {};
        if(!c.pool){
            VkDescriptorPoolSize sizes[]={{sampled,64},{VK_DESCRIPTOR_TYPE_SAMPLER,32}};
            VkDescriptorPoolCreateInfo i{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,nullptr,0,64,2,sizes};
            if(CreateDescriptorPool(d,&i,nullptr,&c.pool))return {};
        }
        VkDescriptorSetAllocateInfo a{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,nullptr,c.pool,1,&l};
        VkDescriptorSet out{};
        if(AllocateDescriptorSets(d,&a,&out))return {};
        ++c.allocated;
        return out;
    }
    // Never rewrite a set already referenced by a recording. Reuse an
    // immutable match, allocate on a miss, retire pools only at begin().
    Cached* descriptors(Cmd& c,unsigned key,const BatchWrites& inputs){
        auto& hit=c.cache[key];
        if(hit.epoch==epoch && hit.inputs.same(inputs))return &hit;
        auto first=allocate(c,samplers);
        auto second=allocate(c,textures);
        if(!first || !second)return nullptr;
        VkWriteDescriptorSet writes[3]{};
        for(unsigned j=0;j<inputs.count;j++){
            auto& v=inputs.values[j];
            writes[j]={VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,nullptr,j?second:first,inputs.bindings[j],
                0,1,v.type,&v.image,nullptr,nullptr};
        }
        UpdateDescriptorSets(d,inputs.count,writes,0,nullptr);
        hit={inputs,{first,second},epoch};
        return &hit;
    }
    void start(VkCommandBuffer cmd,const VkRenderingInfo& i){
        record(cmd,[&](Cmd& c){
            c.target={};
            if(i.flags || i.viewMask || i.layerCount!=1 || i.colorAttachmentCount!=1 || !i.pColorAttachments ||
               !screenAttachments(i,extended) || i.renderArea.offset.x || i.renderArea.offset.y)return;
            auto& a=*i.pColorAttachments;
            if(a.resolveMode || a.storeOp!=VK_ATTACHMENT_STORE_OP_STORE)return;
            c.attached=i.pDepthAttachment!=nullptr;
            c.target=a.imageView;c.w=i.renderArea.extent.width;c.h=i.renderArea.extent.height;
        });
    }
    void finish(VkCommandBuffer cmd){
        record(cmd,[](Cmd& c){c.target={};});
    }
    void viewport(VkCommandBuffer cmd,unsigned n,const VkViewport* v){
        record(cmd,[&](Cmd& c){viewport(c,n,v);});
    }
    void viewport(Cmd& c,unsigned n,const VkViewport* v)const{
        c.vw=c.vh=0;
        if(n==1 && v && !v->x && v->y==-v->height && v->minDepth==0 && v->maxDepth==1 &&
           v->width>0 && v->width<=2560 && v->y>0 && v->y<=1440 &&
           v->width==float(unsigned(v->width)) && v->y==float(unsigned(v->y)) &&
           (extended || (v->width==1280 && v->y==720) || (v->width==2560 && v->y==1440))){
            c.vw=unsigned(v->width);c.vh=unsigned(v->y);
        }
    }
    void scissor(VkCommandBuffer cmd,unsigned n,const VkRect2D* r){
        record(cmd,[&](Cmd& c){scissor(c,n,r);});
    }
    static void scissor(Cmd& c,unsigned n,const VkRect2D* r){
        c.sw=c.sh=0;
        if(n==1 && r && !r->offset.x && !r->offset.y){c.sw=r->extent.width;c.sh=r->extent.height;}
    }
    static unsigned direction(const std::array<uint32_t,8>& u){
        constexpr unsigned one=0x3f800000;
        if(u[2]!=0x44f9ff5d || u[3]!=cutoff || u[4]!=one || u[5]!=one || u[6]!=one || u[7]!=one)return 0;
        return !u[0] && u[1]==one?14:u[0]==one && !u[1]?15:0;
    }
    bool draw(VkCommandBuffer cmd,const Batch& batch){
        auto it=commands.find(cmd);
        if(it==commands.end())return false;
        auto& c=it->second;auto& b=c.graphics;
        auto q=programs.find(batch.original);
        if(q==programs.end())return false;
        auto& p=q->second;
        auto dst=get(c.target);
        unsigned w=c.w,h=c.h;
        if(w>2560 || h>1440 || (c.attached && p.pass!=16) ||
           !(p.pass==16?sceneGrid(w,h,extended):sceneGrid(2*w,2*h,extended))){reject(4);return false;}
        unsigned halfW=p.pass==16?w/2:w,halfH=p.pass==16?h/2:h;
        if(!c.target || c.vw!=w || c.vh!=h || c.sw!=w || c.sh!=h ||
           b.layout!=p.layout || !layouts.count(p.layout) || !b.set[0] || !b.set[1] || !b.set[2] ||
           dst.w!=w || dst.h!=h || !(dst.use&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) || dst.format!=r8){reject(4);return false;}
        auto& l=layouts.at(p.layout);
        auto t0=slot(b.set[1],0),t1=slot(b.set[1],1);
        if(!batch.native){reject(16);return false;}
        std::array<uint32_t,8> u{};
        // Preserve the aggregate reason and distinguish the first failed guard.
        if(!source(t0,r8,halfW,halfH)){inputRejectMask|=1;reject(32);return false;}
        if(!uniform(slot(b.set[2],0),u)){inputRejectMask|=2;reject(32);return false;}
        if(!direction(u)){inputRejectMask|=4;reject(32);return false;}
        VkPipeline pipeline{};
        if(p.pass==16){
            if(!source(t1,r32,w,h)){reject(64);return false;}
            pipeline=(w==2560 && h==1440)?p.a:p.aGrid;
        }else{
            const bool native=w==1280 && h==720;
            pipeline=direction(u)==14?(native?p.a:p.aGrid):(native?p.b:p.bGrid);
        }
        if(!pipeline || !l.linear){reject(2);return false;}
        BatchWrites inputs;
        inputs.add(1,{VK_DESCRIPTOR_TYPE_SAMPLER,{sampler,{},VK_IMAGE_LAYOUT_UNDEFINED}});
        inputs.add(0,t0);
        if(p.pass==16)inputs.add(1,t1);
        auto cached=descriptors(c,p.pass==16?16:direction(u),inputs);
        if(!cached){reject(2);return false;}
        VkDescriptorSet all[]={cached->sets[0],cached->sets[1],b.set[2]};
        api.bind(cmd,gfx,pipeline);
        CmdBindDescriptorSets(cmd,gfx,l.linear,0,3,all,0,nullptr);
        CmdDraw(cmd,4,1,0,0);
        CmdBindDescriptorSets(cmd,gfx,p.layout,0,3,b.set.data(),0,nullptr);
        api.bind(cmd,gfx,batch.original);
        if(p.pass!=16)++linHits;
        else ++fullHits;
        return true;
    }
};
}
