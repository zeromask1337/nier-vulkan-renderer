#pragma once
#include "renderer.hpp"
#include "v3_inputs.hpp"
#include "particle_half_inputs.hpp"
#include "particle_half_target.hpp"
#include "particle_half_shader.hpp"
#include <algorithm>
#include <memory>
#include <cstdio>

namespace nvr::particle_half {
constexpr auto gfx=VK_PIPELINE_BIND_POINT_GRAPHICS;
constexpr VkExtent2D full{2560,1440},half{1280,720};
constexpr VkFormat rgba=VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr unsigned every=~0u;

// Select consecutive runs within the existing effects pass. Never reorder
// across a foreign draw or issue a second draw for an original particle.
inline unsigned selection(const char* s) {
    if(!s)return 0;
    if(!strcmp(s,"all") || !strcmp(s,"1"))return every;
    if(!strcmp(s,"first"))return 1;
    if(!strcmp(s,"second"))return 2;
    if(!strcmp(s,"third"))return 3;
    return 0;
}
inline bool requested(){
    auto hdr=std::getenv("NIER_HDR");
    return (!hdr || !strcmp(hdr,"full")) && selection(std::getenv("NIER_PARTICLE_HALF"))!=0;
}

struct Scope {
    bool valid{};
    VkRenderingInfo info{};
    VkRenderingAttachmentInfo color{},depth{},stencil{};
    static bool safe(const VkRenderingAttachmentInfo* a,bool ds) {
        return a && !a->pNext && a->imageView && !a->resolveMode &&
            (a->storeOp==VK_ATTACHMENT_STORE_OP_STORE ||
             (ds && a->storeOp==VK_ATTACHMENT_STORE_OP_NONE &&
              (a->loadOp==VK_ATTACHMENT_LOAD_OP_LOAD || a->loadOp==VK_ATTACHMENT_LOAD_OP_NONE)));
    }
    void start(const VkRenderingInfo& r) {
        valid=false;
        if(r.pNext || r.flags || r.viewMask || r.layerCount!=1 || r.colorAttachmentCount!=1 ||
           r.renderArea.offset.x || r.renderArea.offset.y || r.renderArea.extent.width!=full.width ||
           r.renderArea.extent.height!=full.height || !safe(r.pColorAttachments,false) ||
           !safe(r.pDepthAttachment,true) || !safe(r.pStencilAttachment,true) ||
           r.pDepthAttachment->imageView!=r.pStencilAttachment->imageView)return;
        color=*r.pColorAttachments;
        depth=*r.pDepthAttachment;
        stencil=*r.pStencilAttachment;
        color.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;
        if(depth.loadOp!=VK_ATTACHMENT_LOAD_OP_NONE)depth.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;
        if(stencil.loadOp!=VK_ATTACHMENT_LOAD_OP_NONE)stencil.loadOp=VK_ATTACHMENT_LOAD_OP_LOAD;
        info=r;
        info.pColorAttachments=&color;info.pDepthAttachment=&depth;info.pStencilAttachment=&stencil;
        valid=true;
    }
};

struct Program {
    VkPipeline reduced{};
    VkPipelineLayout layout{};
    std::array<VkDynamicState,24> dynamic{};
    unsigned count{};
    bool bounds{};
    bool admit(const VkPipelineDynamicStateCreateInfo* state) {
        if(!state || state->pNext || !state->pDynamicStates || state->dynamicStateCount>dynamic.size())return false;
        unsigned mask=0;
        for(unsigned i=0;i<state->dynamicStateCount;++i){
            auto d=state->pDynamicStates[i];
            switch(d) {
                case VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT:mask|=1;break;
                case VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT:mask|=2;break;
                case VK_DYNAMIC_STATE_CULL_MODE:mask|=4;break;
                case VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE:mask|=8;break;
                case VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE:mask|=16;break;
                case VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE:mask|=32;break;
                case VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE:bounds=true;break;
                case VK_DYNAMIC_STATE_DEPTH_COMPARE_OP:mask|=64;break;
                case VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE:mask|=128;break;
                case VK_DYNAMIC_STATE_DEPTH_BIAS:
                case VK_DYNAMIC_STATE_FRONT_FACE:case VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE:
                case VK_DYNAMIC_STATE_DEPTH_BOUNDS:case VK_DYNAMIC_STATE_BLEND_CONSTANTS:
                case VK_DYNAMIC_STATE_STENCIL_OP:
                case VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK:case VK_DYNAMIC_STATE_STENCIL_REFERENCE:
                case VK_DYNAMIC_STATE_STENCIL_WRITE_MASK:break;
                default:return false;
            }
            dynamic[i]=d;
        }
        count=state->dynamicStateCount;
        return mask==255;
    }
};

struct State {
    VkPipeline source{},bound{};
    VkPipelineLayout layout{};
    std::array<VkDescriptorSet,3> sets{};
    VkViewport vp{};
    VkRect2D sc{};
    VkCullModeFlags cull=~0u;
    VkBool32 depth=2,write=2,stencil=2,bounds=2;
    VkBool32 bias=2;
    VkCompareOp op=VK_COMPARE_OP_NEVER;
    unsigned queries{},group{};
    bool run{},disabled{};
    void bind(VkPipelineLayout l,unsigned first,unsigned n,const VkDescriptorSet* values,unsigned offsets) {
        if(layout!=l)sets={};
        layout=l;
        if(offsets || first>=3 || n>3-first){sets={};return;}
        if(n)std::copy_n(values,n,sets.begin()+first);
    }
    unsigned reject(const Program& p) const {
        unsigned mask=0;
        if(vp.x || vp.y!=1440 || vp.width!=2560 || vp.height!=-1440 || vp.minDepth || vp.maxDepth!=1)mask|=1;
        if(sc.offset.x || sc.offset.y || sc.extent.width!=2560 || sc.extent.height!=1440)mask|=2;
        if(depth!=VK_TRUE || bias || op!=VK_COMPARE_OP_LESS_OR_EQUAL)mask|=4;
        if(write)mask|=8;
        if(stencil)mask|=16;
        if(p.bounds && bounds)mask|=32;
        if(cull>VK_CULL_MODE_FRONT_AND_BACK)mask|=64;
        if(queries || disabled)mask|=128;
        if(layout!=p.layout || !sets[0] || !sets[1] || !sets[2])mask|=256;
        return mask;
    }
};
struct Recording {
    VkCommandPool pool{};
    bool primary{};
    Scope scope;
    State state;
    Program program;
    std::unique_ptr<Target> target;
    std::array<VkDynamicState,24> allocated{};
    VkDescriptorSet composite{};
    VkDescriptorImageInfo sampled{};
    bool used{},active{};
};

struct Pass {
    const unsigned mode=selection(std::getenv("NIER_PARTICLE_HALF"));
    Composite composite;
    std::atomic_uint tiled{},shared{};
    VkDevice device{};
    PFN_vkGetDeviceProcAddr next{};
    VkPhysicalDeviceMemoryProperties mem{};
    Dispatch api{};
    Inputs inputs;
    std::mutex guard;
    Recordings<Recording> commands;
    FastHandles hot;
    std::unordered_map<VkPipeline,Program> programs;
    std::unordered_set<VkPipelineLayout> layouts;
    std::atomic_uint created{},matches{},redirected{},composites{},reasons{},failures{},targets{};
    enum Stop { endScope, newPipeline, newState, newDepthView, otherDraw, interrupted, stopCount };
    std::atomic_uint stops[stopCount]{};
#define PASS_API(X) X(CmdBeginRendering) X(CmdEndRendering) X(CmdPipelineBarrier2) \
    X(CmdSetViewportWithCount) X(CmdSetScissorWithCount) X(CmdSetCullMode) \
    X(CmdBindDescriptorSets) X(CmdDraw) X(CmdSetDepthTestEnable)
#define DECLARE(n) PFN_vk##n n{};
    PASS_API(DECLARE)
#undef DECLARE
    ~Pass(){for(auto& it:programs)api.destroy(device,it.second.reduced,nullptr);}
    bool init(VkDevice d,Dispatch dispatch,PFN_vkGetDeviceProcAddr get,VkPhysicalDevice gpu,
              VkInstance instance,PFN_vkGetInstanceProcAddr gi) {
        device=d;api=dispatch;next=get;
#define LOAD(n) n=(PFN_vk##n)get(d,"vk" #n); if(!n)return false;
        PASS_API(LOAD)
#undef LOAD
#undef PASS_API
        auto memory=(PFN_vkGetPhysicalDeviceMemoryProperties)gi(instance,"vkGetPhysicalDeviceMemoryProperties");
        auto formats=(PFN_vkGetPhysicalDeviceFormatProperties)gi(instance,"vkGetPhysicalDeviceFormatProperties");
        if(!memory || !formats)return false;
        memory(gpu,&mem);
        VkFormatProperties f{};
        formats(gpu,rgba,&f);
        constexpr auto features=VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT|VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT|
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        return mode && (f.optimalTilingFeatures&features)==features;
    }
    void report(unsigned long long frame) const {
        fprintf(stderr,"NVR particles frame=%llu halfPrograms=%u halfMatches=%u halfDraws=%u halfComposites=%u "
            "halfReasons=%u halfFailures=%u halfTargets=%u halfTiled=%u halfQuad=%u\n",
            frame,created.load(),matches.load(),redirected.load(),composites.load(),reasons.load(),
            failures.load(),targets.load(),tiled.load(),shared.load());
        fprintf(stderr,"NVR particles frame=%llu halfEnd=%u halfBind=%u halfState=%u halfDescriptor=%u "
            "halfForeign=%u halfInterrupt=%u\n",frame,stops[endScope].load(),stops[newPipeline].load(),
            stops[newState].load(),stops[newDepthView].load(),stops[otherDraw].load(),stops[interrupted].load());
    }
    void layout(VkPipelineLayout l,const VkPipelineLayoutCreateInfo& p) noexcept {
        if(p.pNext || p.flags || p.setLayoutCount!=3)return;
        try{std::lock_guard lock(guard);layouts.insert(l);}catch(...){++failures;}
    }
    void forgetLayout(VkPipelineLayout l){
        std::lock_guard lock(guard);layouts.erase(l);
    }
    void forget(VkPipeline key){
        if(!hot.has(key))return;
        VkPipeline old{};
        {
            std::lock_guard lock(guard);
            if(auto i=programs.find(key);i!=programs.end()){
                old=i->second.reduced;
                hot.remove(key);programs.erase(i);
            }
        }
        if(old)api.destroy(device,old,nullptr);
    }
    void prepare(VkPipeline key,const VkGraphicsPipelineCreateInfo& p) noexcept {
        if(!key || !p.pMultisampleState || p.pMultisampleState->rasterizationSamples!=8 ||
           !p.pInputAssemblyState || p.pInputAssemblyState->topology!=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST ||
           p.stageCount!=2 || !p.pStages || !p.pStages[1].pNext)return;
        VkPipeline output{};
        try{
            auto* fs=static_cast<const VkShaderModuleCreateInfo*>(p.pStages[1].pNext);
            if(fs->sType!=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO || fs->codeSize!=10980 || !fs->pCode)return;
            Particles original;
            std::vector<uint32_t> words;
            if(!rewrite({fs->pCode,fs->codeSize/4},words))return;
            if(!original.prepare(p,false)){reasons|=32768;return;}
            Program candidate{};
            candidate.layout=p.layout;
            auto ms=*p.pMultisampleState;
            auto render=*static_cast<const VkPipelineRenderingCreateInfo*>(p.pNext);
            auto blend=*p.pColorBlendState;
            auto a=*blend.pAttachments;
            if(render.pNext || ms.pNext || blend.pNext || (ms.pSampleMask && (*ms.pSampleMask&255)!=255) ||
               (a.colorWriteMask&7)!=7 || !candidate.admit(p.pDynamicState)){reasons|=512;return;}
            {
                std::lock_guard lock(guard);
                if(!layouts.contains(p.layout)){reasons|=1024;return;}
            }
            // Accumulate straight source colors into a cleared, premultiplied surface.
            // Carry opacity independently so the later blend can preserve the scene.
            a.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
            a.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            a.alphaBlendOp=VK_BLEND_OP_ADD;a.colorWriteMask=15;
            blend.pAttachments=&a;
            render.pColorAttachmentFormats=&rgba;
            render.depthAttachmentFormat=render.stencilAttachmentFormat=VK_FORMAT_UNDEFINED;
            ms.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;ms.pSampleMask=nullptr;
            auto model=original.model;
            auto pixel=*fs;pixel.pCode=words.data();pixel.codeSize=4*words.size();
            original.stages[1].pNext=&pixel;
            model.pNext=&render;model.pColorBlendState=&blend;model.pMultisampleState=&ms;
            if(api.create(device,VK_NULL_HANDLE,1,&model,nullptr,&output)==VK_SUCCESS && output){
                candidate.reduced=output;
                std::lock_guard lock(guard);
                if(programs.emplace(key,candidate).second){hot.add(key);++created;return;}
            }
        }catch(...){}
        if(output)api.destroy(device,output,nullptr);
        ++failures;
    }
    Recording* local(VkCommandBuffer cmd) noexcept {
        try{return &commands.local(cmd,guard);}catch(...){++failures;return nullptr;}
    }
    void allocate(const VkCommandBufferAllocateInfo& i,const VkCommandBuffer* out) noexcept {
        for(unsigned j=0;j<i.commandBufferCount;++j)if(auto c=local(out[j])){
            // retire() may be scanning other pools on a different thread.
            std::lock_guard lock(guard);
            c->pool=i.commandPool;c->primary=i.level==VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        }
    }
    void retire(VkCommandPool pool,unsigned n,const VkCommandBuffer* list) noexcept {
        std::lock_guard lock(guard);
        auto release=[&](Recording& c){
            if(c.target)--targets;
            c=Recording{};
        };
        if(!list && !n){
            for(auto& [key,c]:commands)if(c.pool==pool)release(c);
        }else for(unsigned i=0;i<n;++i){
            auto it=commands.find(list[i]);
            if(it!=commands.end() && it->second.pool==pool)release(it->second);
        }
    }
    void begin(VkCommandBuffer cmd,const VkCommandBufferBeginInfo* info) noexcept {
        if(auto c=local(cmd)){
            c->scope.valid=false;
            c->state={};c->active=false;c->program={};
            c->state.disabled=!c->primary || !info || !(info->flags&VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT) ||
                (info->flags&(VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT|VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT));
            if(c->target && c->used)c->target->reset();
            c->used=false;
        }
    }
    void start(VkCommandBuffer cmd,const VkRenderingInfo& r) noexcept {
        if(auto c=local(cmd)){
            c->scope.start(r);
            c->state.group=0;c->state.run=false;
        }
    }
    void bind(VkCommandBuffer cmd,VkPipeline source,VkPipeline bound) noexcept {
        auto c=local(cmd);if(!c)return;
        c->state.source=source;c->state.bound=bound;
        c->program={};
        if(!hot.has(source))return;
        std::lock_guard lock(guard);
        auto it=programs.find(source);
        if(it!=programs.end())c->program=it->second;
    }
    void descriptors(VkCommandBuffer cmd,VkPipelineLayout l,unsigned first,unsigned n,
                     const VkDescriptorSet* sets,unsigned m) noexcept {
        auto c=local(cmd);if(!c)return;
        if(c->active){
            bool stop=l!=c->state.layout || m || first>=3 || n>3-first;
            if(!stop && first<=1 && n>1-first){
                auto sample=inputs.depth(sets[1-first]);
                stop=sample.imageView!=c->sampled.imageView || sample.imageLayout!=c->sampled.imageLayout;
            }
            if(stop)flush(cmd,*c,newDepthView);
        }
        c->state.bind(l,first,n,sets,m);
    }
    // DXVK can repeat state before consecutive draws. Replaying a full-size
    // viewport, depth enable or original pipeline here would overwrite the
    // temporary state. Only suppress a provably identical application request.
    bool rebind(VkCommandBuffer cmd,VkPipeline pipeline) noexcept {
        auto c=local(cmd);if(!c)return false;
        if(c->state.source==pipeline)return c->active;
        flush(cmd,*c,newPipeline);
        c->state.run=false;
        return false;
    }
    template<class T> bool setState(VkCommandBuffer cmd,T State::*field,const T& value) noexcept {
        auto c=local(cmd);if(!c)return false;
        if(c->active){
            if(!memcmp(&(c->state.*field),&value,sizeof(T)))return true;
            flush(cmd,*c,newState);
        }
        c->state.*field=value;
        return false;
    }
    void interrupt(VkCommandBuffer cmd) noexcept {
        if(auto c=local(cmd)){flush(cmd,*c,interrupted);c->state.run=false;}
    }
    template<class F> void change(VkCommandBuffer cmd,F change) noexcept {
        if(auto c=local(cmd)){flush(cmd,*c,newState);change(c->state);}
    }
    void finish(VkCommandBuffer cmd) noexcept {
        if(auto c=local(cmd)){flush(cmd,*c,endScope);c->scope.valid=false;c->state.run=false;}
    }
    // Before reopening the full-size pass make the original stores and the
    // private target visible. On reuse, wait for the preceding shader reads.
    void transition(VkCommandBuffer cmd,Target& t,bool sample) const noexcept {
        constexpr auto color=VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
        constexpr auto ds=VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
        const auto readers=t.path.reads();
        VkImageMemoryBarrier2 image{};
        image.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
        image.image=t.image;
        image.srcQueueFamilyIndex=image.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        image.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        image.srcStageMask=sample?color:(readers|color);
        image.srcAccessMask=sample?VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT:
            (VK_ACCESS_2_SHADER_SAMPLED_READ_BIT|VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        image.dstStageMask=sample?readers:color;
        image.dstAccessMask=sample?VK_ACCESS_2_SHADER_SAMPLED_READ_BIT:
            (VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        image.oldLayout=sample?VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED;
        image.newLayout=sample?VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkMemoryBarrier2 scene{};
        scene.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        scene.srcStageMask=scene.dstStageMask=color|ds;
        scene.srcAccessMask=VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        scene.dstAccessMask=scene.srcAccessMask|VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
        VkDependencyInfo deps{};
        deps.sType=VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        deps.imageMemoryBarrierCount=1;deps.pImageMemoryBarriers=&image;
        if(sample){deps.memoryBarrierCount=1;deps.pMemoryBarriers=&scene;}
        CmdPipelineBarrier2(cmd,&deps);
    }
    bool open(VkCommandBuffer cmd,Recording& c,VkDescriptorImageInfo depth) noexcept {
        if(!c.target){
            if(targets.fetch_add(1)>=12){--targets;reasons|=2048;return false;}
            auto t=std::unique_ptr<Target>(new(std::nothrow) Target);
            if(!t || !t->init(device,next,mem,{c.program.dynamic.data(),c.program.count},composite)){
                --targets;++failures;c.state.disabled=true;return false;
            }
            c.allocated=c.program.dynamic;
            c.target=std::move(t);
        }
        if(c.allocated!=c.program.dynamic){reasons|=4096;return false;}
        auto& t=*c.target;
        auto set=t.set(depth.imageView,depth.imageLayout);
        if(!set){++failures;return false;}
        c.composite=set;c.sampled=depth;c.used=true;
        // No fallible work after the first command. All copies in Scope
        // live with this recording and never borrow the application's stack.
        CmdEndRendering(cmd);
        transition(cmd,t,false);
        VkRenderingAttachmentInfo attachment{};
        attachment.sType=VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        attachment.imageView=t.view;attachment.imageLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        attachment.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;attachment.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo r{};
        r.sType=VK_STRUCTURE_TYPE_RENDERING_INFO;r.renderArea.extent=half;r.layerCount=1;
        r.colorAttachmentCount=1;r.pColorAttachments=&attachment;
        CmdBeginRendering(cmd,&r);
        const VkViewport vp{0,720,1280,-720,0,1};
        const VkRect2D sc{{0,0},half};
        api.bind(cmd,gfx,c.program.reduced);
        CmdSetDepthTestEnable(cmd,VK_FALSE);
        CmdSetViewportWithCount(cmd,1,&vp);
        CmdSetScissorWithCount(cmd,1,&sc);
        c.active=true;
        return true;
    }
    void flush(VkCommandBuffer cmd,Recording& c,Stop reason) noexcept {
        if(!c.active)return;
        ++stops[reason];
        auto& t=*c.target;
        auto& b=c.state;
        CmdEndRendering(cmd);
        transition(cmd,t,true);
        CmdBeginRendering(cmd,&c.scope.info);
        api.bind(cmd,gfx,t.pipeline);
        CmdSetViewportWithCount(cmd,1,&b.vp);
        CmdSetScissorWithCount(cmd,1,&b.sc);
        if(b.cull)CmdSetCullMode(cmd,VK_CULL_MODE_NONE);
        CmdBindDescriptorSets(cmd,gfx,t.layout,0,1,&c.composite,0,nullptr);
        CmdDraw(cmd,t.path.vertices(),1,0,0);
        if(t.path.tiles)++tiled;
        if(t.path.quad)++shared;
        if(b.cull)CmdSetCullMode(cmd,b.cull);
        CmdBindDescriptorSets(cmd,gfx,b.layout,0,3,b.sets.data(),0,nullptr);
        api.bind(cmd,gfx,b.bound);
        CmdSetDepthTestEnable(cmd,b.depth);
        c.active=false;
        ++composites;
    }
    bool draw(VkCommandBuffer cmd,Indexed args) noexcept {
        auto c=local(cmd);if(!c)return false;
        auto& b=c->state;
        if(!c->program.reduced || args.count!=36 || args.instances!=1 || args.firstInstance){
            flush(cmd,*c,otherDraw);b.run=false;return false;
        }
        ++matches;
        if(!b.run){++b.group;b.run=true;}
        if(mode!=every && b.group!=mode)return false;
        if(!c->active){
            if(!c->scope.valid){reasons|=8192;return false;}
            if(auto reason=b.reject(c->program)){reasons|=reason;return false;}
            auto depth=inputs.depth(b.sets[1]);
            if(!depth.imageView){reasons|=16384;return false;}
            if(!open(cmd,*c,depth))return false;
        }
        api.draw(cmd,args.count,args.instances,args.firstIndex,args.vertexOffset,args.firstInstance);
        ++redirected;
        return true;
    }
};
}
