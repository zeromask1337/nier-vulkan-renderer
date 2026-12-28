#include "../temporal/modes.hpp"
// Explicit Proton-side Vulkan bridge. The renderer never owns the application's
// queues, swapchain, memory, descriptors, command buffers or synchronization.
#include <vulkan/vk_layer.h>
#include <cstdio>
#include <cstdlib>
#include <cinttypes>
#include <memory>
#include <shared_mutex>
#include <unistd.h>
#include "renderer.hpp"
#include "motion.hpp"
#include "ao_v3.hpp"
#include "particle_half.hpp"
#include "coverage.hpp"
#include "distortion.hpp"
#include "bloom.hpp"
#include "../bridge/src/nier_device.h"

namespace {
using namespace nvr;
bool selected() {
    auto env=[](const char* key,const char* value) {
        const char* s=getenv(key);
        return s && !strcmp(s,value);
    };
    if(!env("SteamAppId","524220") || !env("NIER_VK_RENDERER","depth")) return false;
    char cmd[4096]{};
    auto* f=fopen("/proc/self/cmdline","rb");
    if(!f) return false;
    auto n=fread(cmd,1,sizeof(cmd)-1,f);
    fclose(f);
    if(!n) return false;
    const char* base=cmd;
    for(auto* c=cmd;*c;c++) if(*c=='/' || *c=='\\') base=c+1;
    return !strcasecmp(base,"NieRAutomata.exe");
}

#define INTERCEPT(X) X(CreateGraphicsPipelines) X(DestroyPipeline) X(CmdBindPipeline) \
    X(BeginCommandBuffer) X(CmdBeginRendering) X(CmdEndRendering) \
    X(CmdBeginRenderingKHR) X(CmdEndRenderingKHR) X(CmdDrawIndexed) X(DestroyDevice) \
    X(CreateImage) X(CreateImageView) X(DestroyImage) X(DestroyImageView) \
    X(CreateSampler) X(DestroySampler) X(UpdateDescriptorSets) X(CmdBindDescriptorSets) \
    X(CmdPushConstants) X(CmdDraw) X(QueuePresentKHR) X(CmdSetViewportWithCount) \
    X(ResetCommandBuffer) X(CmdExecuteCommands) X(CmdSetViewport) X(CmdSetViewportWithCountEXT) \
    X(CreateDescriptorPool) X(DestroyDescriptorPool) X(ResetDescriptorPool) X(FreeDescriptorSets) \
    X(UpdateDescriptorSetWithTemplate) X(UpdateDescriptorSetWithTemplateKHR)
#define MEMORY_INTERCEPT(X) X(FreeMemory) \
    X(BindBufferMemory) X(BindBufferMemory2) X(BindBufferMemory2KHR) X(DestroyBuffer) \
    X(MapMemory) X(UnmapMemory) X(MapMemory2) X(MapMemory2KHR) X(UnmapMemory2) X(UnmapMemory2KHR)
#define BLOOM_INTERCEPT(X) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) \
    X(CreatePipelineLayout) X(DestroyPipelineLayout)
#define AO_INTERCEPT(X) X(CreateBuffer) X(AllocateMemory) X(CreateDescriptorSetLayout) \
    X(CreateDescriptorUpdateTemplate) X(CreateDescriptorUpdateTemplateKHR) \
    X(DestroyDescriptorUpdateTemplate) X(DestroyDescriptorUpdateTemplateKHR) \
    X(CreatePipelineLayout) X(DestroyPipelineLayout) X(DestroyDescriptorSetLayout) X(AllocateDescriptorSets) \
    X(CmdSetScissor) X(CmdSetScissorWithCount) X(CmdSetScissorWithCountEXT)
#define STRIP_INTERCEPT(X) X(CmdBindVertexBuffers) X(CmdBindVertexBuffers2) X(CmdBindVertexBuffers2EXT) \
    X(CmdCopyBuffer2) X(CmdCopyBuffer2KHR) X(CmdCopyBuffer) X(CmdFillBuffer) \
    X(CmdUpdateBuffer) X(CmdCopyImageToBuffer2) X(CmdCopyImageToBuffer2KHR) X(CmdCopyImageToBuffer) \
    X(CmdCopyQueryPoolResults) X(QueueSubmit2) X(QueueSubmit2KHR)
#define HALF_INTERCEPT(X) X(CmdSetCullMode) X(CmdSetDepthTestEnable) X(CmdSetDepthWriteEnable) \
    X(CmdSetDepthCompareOp) X(CmdSetDepthBiasEnable) \
    X(CmdSetStencilTestEnable) X(CmdSetDepthBoundsTestEnable) X(CmdBeginQuery) X(CmdEndQuery) \
    X(CmdBeginQueryIndexedEXT) X(CmdEndQueryIndexedEXT) X(CmdClearAttachments) \
    X(CmdDrawIndirect) X(CmdDrawIndexedIndirect) X(CmdDrawIndirectCount) X(CmdDrawIndexedIndirectCount) \
    X(CmdDrawIndirectCountKHR) X(CmdDrawIndexedIndirectCountKHR) X(CmdBeginConditionalRenderingEXT) \
    X(CmdEndConditionalRenderingEXT) X(CmdBeginTransformFeedbackEXT) X(CmdEndTransformFeedbackEXT) \
    X(CmdPipelineBarrier2) X(CmdPipelineBarrier2KHR) X(CmdPipelineBarrier) X(FreeCommandBuffers) \
    X(AllocateCommandBuffers) X(DestroyCommandPool)
struct Instance {
    VkInstance instance{};
    PFN_vkGetInstanceProcAddr next{};
    bool enabled{};
};
struct Device {
    PFN_vkGetDeviceProcAddr next{};
#define DECLARE(name) PFN_vk##name name{};
    INTERCEPT(DECLARE) HALF_INTERCEPT(DECLARE)
    STRIP_INTERCEPT(DECLARE) MEMORY_INTERCEPT(DECLARE) AO_INTERCEPT(DECLARE)
#undef DECLARE
    std::unique_ptr<Renderer> backend;
    std::unique_ptr<Motion> motion;
    std::unique_ptr<AoV3> ao;
    std::unique_ptr<particle_half::Pass> half;
    Bloom bloom;
    std::atomic_uint64_t frames{},coverageBuilt{},coverageFallback{};
    std::atomic_uint64_t distortionBuilt{},distortionFallback{};
#ifdef NVR_LAB
    std::string control;
    FILE* timings{};
    ~Device() { if(timings) fclose(timings); }
#endif
    void report() const {
        if(half)half->report(frames.load());
        if(ao)ao->report();
        if(bloom.enabled)fprintf(stderr,"NVR bloomOpt programs=%" PRIu64 "\n",bloom.programs.load());
        fprintf(stderr,"NVR coverage programs=%" PRIu64 " fallback=%" PRIu64 "\n",
            coverageBuilt.load(),coverageFallback.load());
        fprintf(stderr,"NVR UI distortion programs=%" PRIu64 " fallback=%" PRIu64 "\n",
            distortionBuilt.load(),distortionFallback.load());
        if(motion)fprintf(stderr,"NVR shadow filter programs=%" PRIu64 " draws=%" PRIu64 " fallback=%" PRIu64 "\n",
            motion->shadowBuilt.load(),motion->shadowDraws.load(),motion->shadowFallback.load());
        if(motion){
            fprintf(stderr,"NVR cascade mode=%u cascadeFastDraws=%" PRIu64 " cascadeSafe9Draws=%" PRIu64
                " cascadeBaseDraws=%" PRIu64 " cascadeFastFallback=%" PRIu64,
                unsigned(motion->cascadeMode),motion->cascadeFastDraws.load(),motion->cascadeSafe9Draws.load(),
                motion->cascadeBaseDraws.load(),motion->cascadeFastFallback.load());
            if(motion->cascadeMode==CascadeMode::c4)
                fprintf(stderr," cascadeC4Draws=%" PRIu64,motion->cascadeFastDraws.load());
            for(unsigned i=1;i<unsigned(CascadeMiss::count);++i)
                fprintf(stderr," %s=%" PRIu64,cascadeReasons[i],motion->cascadeMiss[i].load());
            fputc('\n',stderr);
            if(motion->fastMode()){
                const auto& strip=motion->cascade.strip;
                using W=CascadeStrip::Wipe;
                auto wiped=[&](W w){return strip.wiped[unsigned(w)].load();};
                fprintf(stderr,"NVR cascade-strip uploads_ok=%" PRIu64 " propagated=%" PRIu64
                    " wiped_copy=%" PRIu64 " wiped_fill=%" PRIu64 " wiped_update=%" PRIu64
                    " wiped_img2buf=%" PRIu64 " wiped_query=%" PRIu64 " wiped_map=%" PRIu64
                    " wiped_destroy=%" PRIu64 "\n",strip.uploadsOk.load(),strip.propagated.load(),
                    wiped(W::copy),wiped(W::fill),wiped(W::update),wiped(W::img2buf),wiped(W::query),
                    wiped(W::map),wiped(W::destroy));
            }
            const auto& post=motion->postStats;
            if(motion->aoFast || motion->inputs.contour)
                fprintf(stderr,"NVR ao=%u r16=%" PRIu64 "/%" PRIu64 " contourFast=%u fused=%" PRIu64 "\n",
                    unsigned(motion->aoFast),post[3].draws.load(),post[3].fallback.load(),
                    unsigned(motion->inputs.contour && motion->contourFast),motion->fusedDraws.load());
            fprintf(stderr,"NVR post mode=%u r50=%" PRIu64 "/%" PRIu64 " r14=%" PRIu64 "/%" PRIu64
                " r13=%" PRIu64 "/%" PRIu64 "\n",motion->postMode&post::enabled,
                post[0].draws.load(),post[0].fallback.load(),post[1].draws.load(),post[1].fallback.load(),
                post[2].draws.load(),post[2].fallback.load());
        }
        if(motion)fprintf(stderr,"NVR volume programs=%" PRIu64 " draws=%" PRIu64 " fallback=%" PRIu64 " projected_shadow_draws=%" PRIu64 "\n",
            motion->volumeBuilt.load(),motion->volumeDraws.load(),motion->volumeFallback.load(),motion->projectorDraws.load());
        if(motion && motion->inputs.contour)
            fprintf(stderr,"NVR contour programs=%" PRIu64 " draws=%" PRIu64 " fallback=%" PRIu64 "\n",
                motion->contourBuilt.load(),motion->contourDraws.load(),motion->contourFallback.load());
        if(motion)fprintf(stderr,"NVR bilateral programs=%" PRIu64 " draws=%" PRIu64 " fallback=%" PRIu64 " unverified=%" PRIu64 "\n",
            motion->filterBuilt.load(),motion->filterDraws.load(),motion->filterFallback.load(),motion->invalidViews.load());
        if(motion)fprintf(stderr,"NVR velocity programs=%" PRIu64 " failures=%" PRIu64 " effects=%" PRIu64 " fallback=%" PRIu64 " motionDiscard=%u\n",
            motion->velocityBuilt.load(),motion->failures.load(),motion->draws.load(),motion->fallback.load(),unsigned(motion->motionDiscard));
        auto& s=backend->stats;
        fprintf(stderr,"NVR particles programs=%" PRIu64 " binds=%" PRIu64 " failures=%" PRIu64 "\n",
            s.particlePrograms.load(),s.particleBinds.load(),s.particleFailures.load());
        fprintf(stderr,"NVR depth frames=%" PRIu64 " programs=%" PRIu64 " failures=%" PRIu64
            " scopes=%" PRIu64 " binds=%" PRIu64 " indexed=%" PRIu64 "/%" PRIu64 "/%" PRIu64 "\n",
            frames.load(),s.built.load(),s.failed.load(),s.passes.load(),s.switches.load(),
            s.draws[0].load(),s.draws[1].load(),s.draws[2].load());
    }
};
template<class T> void* key(T obj) {
    // All dispatchable objects within a Vulkan layer share the dispatch table
    // of their parent instance (physical devices) or device (queues, commands).
    void* table{};
    memcpy(&table,obj,sizeof(table));
    return table;
}
std::shared_mutex registry;
std::unordered_map<void*,Instance> instances;
std::unordered_map<void*,std::unique_ptr<Device>> devices;
std::atomic<PFN_vkGetInstanceProcAddr> bootstrap{};
template<class T> Instance instance(T handle) {
    std::shared_lock lock(registry);
    auto it=instances.find(key(handle));
    return it==instances.end()?Instance{}:it->second;
}
std::atomic<uint64_t> deviceEpoch{};
template<class T> Device* lookup(T handle) {
    // Vulkan externally synchronizes destruction with use of child objects.
    struct Cached {void* table;Device* value;uint64_t epoch;};
    static thread_local Cached last{};
    auto table=key(handle);
    if(last.value && last.table==table && last.epoch==deviceEpoch.load(std::memory_order_acquire))
        return last.value;
    std::shared_lock lock(registry);
    auto it=devices.find(table);
    if(it==devices.end())return nullptr;
    auto* value=it->second.get();
    if(value->ao && value->next)last={table,value,deviceEpoch.load(std::memory_order_relaxed)};
    return value;
}

VkResult VKAPI_CALL AllocateCommandBuffers(VkDevice d,const VkCommandBufferAllocateInfo* i,VkCommandBuffer* out){
    auto* v=lookup(d);
    auto r=v->AllocateCommandBuffers(d,i,out);
    if(!r && v->half)v->half->allocate(*i,out);
    return r;
}
void VKAPI_CALL FreeCommandBuffers(VkDevice d,VkCommandPool p,uint32_t n,const VkCommandBuffer* list){
    auto* v=lookup(d);
    if(n && v->half)v->half->retire(p,n,list);
    v->FreeCommandBuffers(d,p,n,list);
}
void VKAPI_CALL DestroyCommandPool(VkDevice d,VkCommandPool p,const VkAllocationCallbacks* a){
    auto* v=lookup(d);
    if(v->half && p)v->half->retire(p,0,nullptr);
    v->DestroyCommandPool(d,p,a);
}
#define HALF_SET(name,type,member) \
void VKAPI_CALL name(VkCommandBuffer cmd,type value){ \
    auto* v=lookup(cmd); \
    if(v->half && v->half->setState(cmd,&particle_half::State::member,value))return; \
    v->name(cmd,value); \
}
HALF_SET(CmdSetCullMode,VkCullModeFlags,cull)
HALF_SET(CmdSetDepthTestEnable,VkBool32,depth)
HALF_SET(CmdSetDepthCompareOp,VkCompareOp,op)
HALF_SET(CmdSetDepthBiasEnable,VkBool32,bias)
HALF_SET(CmdSetDepthWriteEnable,VkBool32,write)
HALF_SET(CmdSetStencilTestEnable,VkBool32,stencil)
HALF_SET(CmdSetDepthBoundsTestEnable,VkBool32,bounds)
#undef HALF_SET
void VKAPI_CALL CmdBeginQuery(VkCommandBuffer cmd,VkQueryPool a0,uint32_t a1,VkQueryControlFlags a2){
    auto* v=lookup(cmd);
    if(v->half)v->half->change(cmd,[](auto& s){++s.queries;});
    v->CmdBeginQuery(cmd,a0,a1,a2);
}
void VKAPI_CALL CmdEndQuery(VkCommandBuffer cmd,VkQueryPool a0,uint32_t a1){
    auto* v=lookup(cmd);
    if(v->half)v->half->change(cmd,[](auto& s){if(s.queries)--s.queries;});
    v->CmdEndQuery(cmd,a0,a1);
}
void VKAPI_CALL CmdBeginQueryIndexedEXT(VkCommandBuffer cmd,VkQueryPool a0,uint32_t a1,VkQueryControlFlags a2,uint32_t a3){
    auto* v=lookup(cmd);
    if(v->half)v->half->change(cmd,[](auto& s){++s.queries;});
    v->CmdBeginQueryIndexedEXT(cmd,a0,a1,a2,a3);
}
void VKAPI_CALL CmdEndQueryIndexedEXT(VkCommandBuffer cmd,VkQueryPool a0,uint32_t a1,uint32_t a2){
    auto* v=lookup(cmd);
    if(v->half)v->half->change(cmd,[](auto& s){if(s.queries)--s.queries;});
    v->CmdEndQueryIndexedEXT(cmd,a0,a1,a2);
}
void VKAPI_CALL CmdBeginConditionalRenderingEXT(VkCommandBuffer cmd,const VkConditionalRenderingBeginInfoEXT* a0){
    auto* v=lookup(cmd);
    if(v->half)v->half->change(cmd,[](auto& s){++s.queries;});
    v->CmdBeginConditionalRenderingEXT(cmd,a0);
}
void VKAPI_CALL CmdEndConditionalRenderingEXT(VkCommandBuffer cmd){
    auto* v=lookup(cmd);
    if(v->half)v->half->change(cmd,[](auto& s){if(s.queries)--s.queries;});
    v->CmdEndConditionalRenderingEXT(cmd);
}
void VKAPI_CALL CmdBeginTransformFeedbackEXT(VkCommandBuffer cmd,uint32_t a0,uint32_t a1,const VkBuffer* a2,const VkDeviceSize* a3){
    auto* v=lookup(cmd);
    if(v->half)v->half->change(cmd,[](auto& s){++s.queries;});
    v->CmdBeginTransformFeedbackEXT(cmd,a0,a1,a2,a3);
}
void VKAPI_CALL CmdEndTransformFeedbackEXT(VkCommandBuffer cmd,uint32_t a0,uint32_t a1,const VkBuffer* a2,const VkDeviceSize* a3){
    auto* v=lookup(cmd);
    if(v->half)v->half->change(cmd,[](auto& s){if(s.queries)--s.queries;});
    v->CmdEndTransformFeedbackEXT(cmd,a0,a1,a2,a3);
}
void VKAPI_CALL CmdClearAttachments(VkCommandBuffer cmd,uint32_t a0,const VkClearAttachment* a1,uint32_t a2,const VkClearRect* a3){
    auto* v=lookup(cmd);
    if(v->half)v->half->interrupt(cmd);
    v->CmdClearAttachments(cmd,a0,a1,a2,a3);
}
void VKAPI_CALL CmdPipelineBarrier(VkCommandBuffer cmd,VkPipelineStageFlags a0,VkPipelineStageFlags a1,VkDependencyFlags a2,uint32_t a3,const VkMemoryBarrier* a4,uint32_t a5,const VkBufferMemoryBarrier* a6,uint32_t a7,const VkImageMemoryBarrier* a8){
    auto* v=lookup(cmd);
    if(v->half)v->half->interrupt(cmd);
    v->CmdPipelineBarrier(cmd,a0,a1,a2,a3,a4,a5,a6,a7,a8);
}
void VKAPI_CALL CmdPipelineBarrier2(VkCommandBuffer cmd,const VkDependencyInfo* a0){
    auto* v=lookup(cmd);
    if(v->half)v->half->interrupt(cmd);
    v->CmdPipelineBarrier2(cmd,a0);
}
void VKAPI_CALL CmdPipelineBarrier2KHR(VkCommandBuffer cmd,const VkDependencyInfo* a0){
    auto* v=lookup(cmd);
    if(v->half)v->half->interrupt(cmd);
    v->CmdPipelineBarrier2KHR(cmd,a0);
}
void VKAPI_CALL CmdDrawIndirect(VkCommandBuffer cmd,VkBuffer a0,VkDeviceSize a1,uint32_t a2,uint32_t a3){
    auto* v=lookup(cmd);
    if(v->half)v->half->interrupt(cmd);
    v->CmdDrawIndirect(cmd,a0,a1,a2,a3);
}
void VKAPI_CALL CmdDrawIndirectCount(VkCommandBuffer cmd,VkBuffer a0,VkDeviceSize a1,VkBuffer a2,VkDeviceSize a3,uint32_t a4,uint32_t a5){
    auto* v=lookup(cmd);
    if(v->half)v->half->interrupt(cmd);
    v->CmdDrawIndirectCount(cmd,a0,a1,a2,a3,a4,a5);
}
void VKAPI_CALL CmdDrawIndirectCountKHR(VkCommandBuffer cmd,VkBuffer a0,VkDeviceSize a1,VkBuffer a2,VkDeviceSize a3,uint32_t a4,uint32_t a5){
    auto* v=lookup(cmd);
    if(v->half)v->half->interrupt(cmd);
    v->CmdDrawIndirectCountKHR(cmd,a0,a1,a2,a3,a4,a5);
}
void VKAPI_CALL CmdDrawIndexedIndirect(VkCommandBuffer cmd,VkBuffer a0,VkDeviceSize a1,uint32_t a2,uint32_t a3){
    auto* v=lookup(cmd);
    if(v->half)v->half->interrupt(cmd);
    v->CmdDrawIndexedIndirect(cmd,a0,a1,a2,a3);
}
void VKAPI_CALL CmdDrawIndexedIndirectCount(VkCommandBuffer cmd,VkBuffer a0,VkDeviceSize a1,VkBuffer a2,VkDeviceSize a3,uint32_t a4,uint32_t a5){
    auto* v=lookup(cmd);
    if(v->half)v->half->interrupt(cmd);
    v->CmdDrawIndexedIndirectCount(cmd,a0,a1,a2,a3,a4,a5);
}
void VKAPI_CALL CmdDrawIndexedIndirectCountKHR(VkCommandBuffer cmd,VkBuffer a0,VkDeviceSize a1,VkBuffer a2,VkDeviceSize a3,uint32_t a4,uint32_t a5){
    auto* v=lookup(cmd);
    if(v->half)v->half->interrupt(cmd);
    v->CmdDrawIndexedIndirectCountKHR(cmd,a0,a1,a2,a3,a4,a5);
}
VkResult VKAPI_CALL CreateBuffer(VkDevice d,const VkBufferCreateInfo* i,const VkAllocationCallbacks* a,VkBuffer* out){
    auto v=lookup(d);auto r=v->CreateBuffer(d,i,a,out);
    if(!r && v->ao)v->ao->update([&]{v->ao->sizes[*out]=i->size;});
    return r;
}
VkResult VKAPI_CALL AllocateMemory(VkDevice d,const VkMemoryAllocateInfo* i,const VkAllocationCallbacks* a,VkDeviceMemory* out){
    auto v=lookup(d);auto r=v->AllocateMemory(d,i,a,out);
    if(!r && v->ao)v->ao->update([&]{v->ao->allocationSizes[*out]=i->allocationSize;});
    return r;
}
VkResult VKAPI_CALL CreateDescriptorSetLayout(VkDevice d,const VkDescriptorSetLayoutCreateInfo* i,const VkAllocationCallbacks* a,VkDescriptorSetLayout* out){
    auto v=lookup(d);auto r=v->CreateDescriptorSetLayout(d,i,a,out);
    if(!r)v->bloom.remember(*out,*i);
    if(!r && v->ao)v->ao->update([&]{v->ao->registerLayout(*out,*i);});
    return r;
}
VkResult VKAPI_CALL CreatePipelineLayout(VkDevice d,const VkPipelineLayoutCreateInfo* p,const VkAllocationCallbacks* a,VkPipelineLayout* out){
    auto v=lookup(d);auto rc=v->CreatePipelineLayout(d,p,a,out);
    if(!rc && v->half)v->half->layout(*out,*p);
    if(!rc)v->bloom.remember(*out,*p);
    if(!rc && v->ao)v->ao->update([&]{v->ao->layout(*out,*p);});
    return rc;
}
void VKAPI_CALL DestroyPipelineLayout(VkDevice d,VkPipelineLayout l,const VkAllocationCallbacks* a){
    auto v=lookup(d);
    if(v->half)v->half->forgetLayout(l);
    if(v->ao)v->ao->update([&]{
        auto& m=v->ao->layouts;auto i=m.find(l);
        if(i!=m.end()){
            if(i->second.linear)v->DestroyPipelineLayout(d,i->second.linear,nullptr);
            m.erase(i);
        }
    });
    if(v->bloom.enabled){std::lock_guard lock(v->bloom.guard);v->bloom.layouts.erase(l);}
    v->DestroyPipelineLayout(d,l,a);
}
void VKAPI_CALL DestroyDescriptorSetLayout(VkDevice d,VkDescriptorSetLayout l,const VkAllocationCallbacks* a){
    auto v=lookup(d);
    if(v->ao)v->ao->update([&]{v->ao->forgetLayout(l);});
    if(v->bloom.enabled){std::lock_guard lock(v->bloom.guard);v->bloom.sets.erase(l);}
    v->DestroyDescriptorSetLayout(d,l,a);
}
VkResult VKAPI_CALL AllocateDescriptorSets(VkDevice d,const VkDescriptorSetAllocateInfo* p,VkDescriptorSet* out){
    auto v=lookup(d);auto rc=v->AllocateDescriptorSets(d,p,out);
    if(!rc && v->half)v->half->inputs.allocate(p->descriptorPool,p->descriptorSetCount,out);
    if(!rc && v->ao)for(unsigned i=0;i<p->descriptorSetCount;i++){
        if(!v->ao->setLayouts.has(p->pSetLayouts[i]) || !v->motion->trackingPost())continue;
        v->ao->update([&]{v->ao->forgetSet(out[i]);});
        v->motion->owner(out[i],p->descriptorPool);
    }
    return rc;
}
void VKAPI_CALL CmdSetScissor(VkCommandBuffer cmd,unsigned first,unsigned n,const VkRect2D* r){
    auto v=lookup(cmd);
    if(v->ao)v->ao->scissor(cmd,first?0:n,r);
    if(v->half)v->half->change(cmd,[](auto& b){b.sc={};});
    v->CmdSetScissor(cmd,first,n,r);
}
#define SCISSOR(suffix) \
void VKAPI_CALL CmdSetScissorWithCount##suffix(VkCommandBuffer cmd,unsigned n,const VkRect2D* r){ \
    auto v=lookup(cmd); \
    if(v->ao)v->ao->scissor(cmd,n,r); \
    if(v->half && v->half->setState(cmd,&particle_half::State::sc,n==1 && r?*r:VkRect2D{}))return; \
    v->CmdSetScissorWithCount##suffix(cmd,n,r); \
}
SCISSOR()
SCISSOR(EXT)
#undef SCISSOR
VkResult VKAPI_CALL CreateGraphicsPipelines(VkDevice d,VkPipelineCache cache,uint32_t n,
        const VkGraphicsPipelineCreateInfo* info,const VkAllocationCallbacks* alloc,VkPipeline* out) {
    auto* v=lookup(d);
    if(n==1 && v->backend && info && out) {
        auto code=shadowCoverage(*info);
        std::vector<uint32_t> modified;
        const bool ui=code.empty() && distortion::prepare(*info,modified);
        if(ui)code=modified;
        const bool bloom=code.empty() && v->bloom.matches(*info);
        if(bloom)code=shaders::bloom_a;
        if(!code.empty()) {
            auto stages=std::array{info->pStages[0],info->pStages[1]};
            auto fragment=*static_cast<const VkShaderModuleCreateInfo*>(stages[1].pNext);
            fragment.pCode=code.data();
            fragment.codeSize=code.size_bytes();
            stages[1].pNext=&fragment;
            auto next=*info;
            next.pStages=stages.data();
            VkPipeline pipeline{};
            auto status=v->CreateGraphicsPipelines(d,cache,1,&next,alloc,&pipeline);
            if(status==VK_SUCCESS) {
                *out=pipeline;
                if(bloom)++v->bloom.programs;
                else ++(ui?v->distortionBuilt:v->coverageBuilt);
                return VK_SUCCESS;
            }
            if(pipeline) v->DestroyPipeline(d,pipeline,alloc);
            if(status==VK_ERROR_DEVICE_LOST) return status;
            if(!bloom)++(ui?v->distortionFallback:v->coverageFallback);
        }
    }
    auto result=v->CreateGraphicsPipelines(d,cache,n,info,alloc,out);
    if(result==VK_SUCCESS && v->backend) for(uint32_t i=0;i<n;++i) {
        auto target=classify(info[i]);
#ifdef NVR_LAB
        auto& p=info[i];
        if(p.pMultisampleState && nativeMsaa(p.pMultisampleState->rasterizationSamples,v->backend->opt4) && p.stageCount==2 &&
           p.pStages && p.pStages[1].pNext) {
            auto* m=static_cast<const VkShaderModuleCreateInfo*>(p.pStages[1].pNext);
            if(m->sType==VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO && m->pCode &&
               digest(m->pCode,m->codeSize).data()==fragmentId) {
                fprintf(stderr,"NVR candidate %u flags=%u pnext",unsigned(target.stream),p.flags);
                for(auto* h=(const VkBaseInStructure*)p.pNext;h;h=h->pNext) fprintf(stderr," %d",int(h->sType));
                for(unsigned j=0;j<2;j++) {
                    auto& s=p.pStages[j];
                    fprintf(stderr," stage=%u flags=%u constants=%u",s.stage,s.flags,
                        s.pSpecializationInfo?s.pSpecializationInfo->mapEntryCount:0);
                    for(auto* h=(const VkBaseInStructure*)s.pNext;h;h=h->pNext) fprintf(stderr," %d",int(h->sType));
                }
                fprintf(stderr,"\n");
            }
        }
#endif
        v->backend->prepare(out[i],target,info[i]);
        if(v->half)v->half->prepare(out[i],info[i]);
        if(v->motion){
            auto pass=v->motion->identify(info[i]);
            v->motion->prepare(out[i],pass,info[i]);
            if(v->ao)v->ao->update([&]{v->ao->prepare(out[i],info[i],pass);});
        }
    }
    return result;
}
void VKAPI_CALL DestroyPipeline(VkDevice d,VkPipeline h,const VkAllocationCallbacks* alloc) {
    auto* v=lookup(d);
    if(v->half)v->half->forget(h);
    if(v->ao)v->ao->update([&]{
        auto& m=v->ao->programs;auto i=m.find(h);
        if(i!=m.end()){
            v->ao->hotPipelines.remove(h);
            v->ao->hotLayouts.remove(i->second.layout);
            v->ao->release(i->second);m.erase(i);
        }
    });
    if(v->motion) v->motion->forget(h);
    if(v->backend) v->backend->forget(h);
    v->DestroyPipeline(d,h,alloc);
}
VkResult VKAPI_CALL BeginCommandBuffer(VkCommandBuffer cmd,const VkCommandBufferBeginInfo* info) {
    auto* v=lookup(cmd);
    if(v->motion) v->motion->recording(cmd);
    if(v->backend) v->backend->cancel(cmd);
    if(v->ao){
        v->ao->record(cmd,[](auto&){});
        v->ao->update([&]{v->ao->begin(cmd);});
    }
    auto result=v->BeginCommandBuffer(cmd,info);
    if(!result && v->half)v->half->begin(cmd,info);
    return result;
}
VkResult VKAPI_CALL ResetCommandBuffer(VkCommandBuffer cmd,VkCommandBufferResetFlags flags){
    auto* v=lookup(cmd);
    if(v->motion)v->motion->recording(cmd);
    if(v->backend)v->backend->cancel(cmd);
    if(v->ao){
        v->ao->record(cmd,[](auto&){});
        v->ao->update([&]{v->ao->begin(cmd);});
    }
    return v->ResetCommandBuffer(cmd,flags);
}
void VKAPI_CALL CmdExecuteCommands(VkCommandBuffer cmd,uint32_t n,const VkCommandBuffer* secondary){
    auto* v=lookup(cmd);
    if(v->half)v->half->change(cmd,[](auto& s){s.disabled=true;});
    if(v->motion)v->motion->reset(cmd);
    if(v->ao)v->ao->record(cmd,[](auto& c){c.graphics={};});
    v->CmdExecuteCommands(cmd,n,secondary);
}
#define RENDERING(suffix) \
void VKAPI_CALL CmdBeginRendering##suffix(VkCommandBuffer cmd,const VkRenderingInfo* info) { \
    auto* v=lookup(cmd); \
    if(v->ao)v->ao->start(cmd,*info); \
    v->CmdBeginRendering##suffix(cmd,info); \
    if(v->half)v->half->start(cmd,*info); \
    if(v->motion) v->motion->rendering(cmd,*info); \
    if(v->backend) v->backend->begin(cmd,*info); \
} \
void VKAPI_CALL CmdEndRendering##suffix(VkCommandBuffer cmd) { \
    auto* v=lookup(cmd); \
    if(v->half)v->half->finish(cmd); \
    if(v->motion) v->motion->reset(cmd); \
    if(v->backend) v->backend->end(cmd); \
    v->CmdEndRendering##suffix(cmd); \
    if(v->ao)v->ao->finish(cmd); \
}
RENDERING()
RENDERING(KHR)
#undef RENDERING
void VKAPI_CALL CmdBindPipeline(VkCommandBuffer cmd,VkPipelineBindPoint point,VkPipeline p) {
    auto* v=lookup(cmd);
    if(v->half && point==VK_PIPELINE_BIND_POINT_GRAPHICS && v->half->rebind(cmd,p))return;
    if(point==VK_PIPELINE_BIND_POINT_GRAPHICS && v->motion) v->motion->bind(cmd,p);
    if(v->backend) {
        auto bound=v->backend->bind(cmd,point,p);
        if(v->half && point==VK_PIPELINE_BIND_POINT_GRAPHICS)v->half->bind(cmd,p,bound);
    }
    else v->CmdBindPipeline(cmd,point,p);
}
void VKAPI_CALL CmdDrawIndexed(VkCommandBuffer cmd,uint32_t count,uint32_t instances,
                              uint32_t first,int32_t offset,uint32_t base) {
    auto* v=lookup(cmd);
    if(v->half && v->half->draw(cmd,{count,instances,first,offset,base}))return;
    if(v->backend) v->backend->draw(cmd,{count,instances,first,offset,base});
    else v->CmdDrawIndexed(cmd,count,instances,first,offset,base);
}
VkResult VKAPI_CALL CreateImage(VkDevice d,const VkImageCreateInfo* info,const VkAllocationCallbacks* a,VkImage* out){
    auto* v=lookup(d);
    auto result=v->CreateImage(d,info,a,out);
    if(!result && v->half)v->half->inputs.image(*out,*info);
    if(!result && v->ao)v->ao->update([&]{v->ao->image(*out,*info);});
    if(!result && v->motion)v->motion->update([&]{
        if(v->motion->fastMode()){
            v->motion->cascade.strip.image(*out,*info);
            v->motion->cascade.image(*out,*info);
        }else v->motion->inputs.image(*out,*info);
    });
    return result;
}
void VKAPI_CALL DestroyImage(VkDevice d,VkImage h,const VkAllocationCallbacks* a){
    auto* v=lookup(d);
    if(v->motion)v->motion->update([&]{
        if(v->motion->fastMode())v->motion->cascade.strip.freeImage(h);
        v->motion->inputs.freeImage(h);
    });
    if(v->ao)v->ao->update([&]{v->ao->images.erase(h);});
    if(v->half)v->half->inputs.forgetImage(h);
    v->DestroyImage(d,h,a);
}
VkResult VKAPI_CALL CreateImageView(VkDevice d,const VkImageViewCreateInfo* info,const VkAllocationCallbacks* a,VkImageView* out){
    auto* v=lookup(d);
    auto result=v->CreateImageView(d,info,a,out);
    if(!result && v->half)v->half->inputs.view(*out,*info);
    if(!result && v->ao)v->ao->update([&]{v->ao->view(*out,*info);});
    if(!result && v->motion)v->motion->update([&]{
        v->motion->inputs.view(*out,*info);
    });
    return result;
}
void VKAPI_CALL DestroyImageView(VkDevice d,VkImageView h,const VkAllocationCallbacks* a){
    auto* v=lookup(d);
    if(v->motion)v->motion->update([&]{
        v->motion->inputs.freeView(h);
    });
    if(v->ao)v->ao->update([&]{++v->ao->epoch;v->ao->views.erase(h);});
    if(v->half)v->half->inputs.forgetView(h);
    v->DestroyImageView(d,h,a);
}
VkResult VKAPI_CALL CreateSampler(VkDevice d,const VkSamplerCreateInfo* info,const VkAllocationCallbacks* a,VkSampler* out){
    auto* v=lookup(d);
    auto result=v->CreateSampler(d,info,a,out);
    if(!result && v->motion)v->motion->sampler(*out,*info);
    return result;
}
void VKAPI_CALL DestroySampler(VkDevice d,VkSampler s,const VkAllocationCallbacks* a){
    auto* v=lookup(d);
    if(v->motion)v->motion->release(s);
    v->DestroySampler(d,s,a);
}
VkResult VKAPI_CALL CreateDescriptorPool(VkDevice d,const VkDescriptorPoolCreateInfo* info,
        const VkAllocationCallbacks* a,VkDescriptorPool* out){
    auto* v=lookup(d);
    auto result=v->CreateDescriptorPool(d,info,a,out);
    if(!result && v->motion)v->motion->pool(*out,*info);
    return result;
}
void VKAPI_CALL DestroyDescriptorPool(VkDevice d,VkDescriptorPool p,const VkAllocationCallbacks* a){
    auto* v=lookup(d);
    if(v->motion)v->motion->clearPool(p,true);
    if(v->half)v->half->inputs.clearPool(p);
    v->DestroyDescriptorPool(d,p,a);
}
VkResult VKAPI_CALL ResetDescriptorPool(VkDevice d,VkDescriptorPool p,VkDescriptorPoolResetFlags flags){
    auto* v=lookup(d);
    if(v->motion)v->motion->clearPool(p,false);
    if(v->half)v->half->inputs.clearPool(p);
    return v->ResetDescriptorPool(d,p,flags);
}
VkResult VKAPI_CALL FreeDescriptorSets(VkDevice d,VkDescriptorPool p,uint32_t n,const VkDescriptorSet* sets){
    auto* v=lookup(d);
    if(v->motion)v->motion->invalidateSets(n,sets);
    if(v->half)v->half->inputs.freeSets(n,sets);
    if(v->ao)v->ao->update([&]{for(unsigned i=0;i<n;++i)v->ao->forgetSet(sets[i]);});
    return v->FreeDescriptorSets(d,p,n,sets);
}
#define TEMPLATE_UPDATE(suffix) \
VkResult VKAPI_CALL CreateDescriptorUpdateTemplate##suffix(VkDevice d,const VkDescriptorUpdateTemplateCreateInfo* i, \
        const VkAllocationCallbacks* a,VkDescriptorUpdateTemplate* out){ \
    auto v=lookup(d);auto r=v->CreateDescriptorUpdateTemplate##suffix(d,i,a,out); \
    if(!r && v->half)v->half->inputs.save(*out,*i); \
    if(!r && v->ao)v->ao->update([&]{v->ao->save(*out,*i);}); \
    return r;} \
void VKAPI_CALL DestroyDescriptorUpdateTemplate##suffix(VkDevice d,VkDescriptorUpdateTemplate t,const VkAllocationCallbacks* a){ \
    auto v=lookup(d); \
    if(v->ao && v->ao->templates.has(t))v->ao->update([&]{v->ao->forget(t);}); \
    if(v->half)v->half->inputs.forget(t); \
    v->DestroyDescriptorUpdateTemplate##suffix(d,t,a);} \
void VKAPI_CALL UpdateDescriptorSetWithTemplate##suffix(VkDevice d,VkDescriptorSet set, \
        VkDescriptorUpdateTemplate t,const void* data){ \
    auto* v=lookup(d); \
    if(v->half)v->half->inputs.decode(set,t,data); \
    if(v->ao && v->ao->templates.has(t))v->ao->update([&]{ \
        if(!v->ao->decode(set,t,data,[&](const auto& w){ \
            v->ao->write(1,&w,0,nullptr); \
            if(v->motion)v->motion->write(1,&w,0,nullptr); \
        })){v->ao->forgetSet(set);if(v->motion)v->motion->invalidateSets(1,&set);} \
    }); \
    else if(v->motion && (!v->ao || v->motion->trackingSources()))v->motion->invalidateSets(1,&set); \
    v->UpdateDescriptorSetWithTemplate##suffix(d,set,t,data); \
}
TEMPLATE_UPDATE()
TEMPLATE_UPDATE(KHR)
#undef TEMPLATE_UPDATE
void VKAPI_CALL UpdateDescriptorSets(VkDevice d,uint32_t n,const VkWriteDescriptorSet* w,uint32_t m,const VkCopyDescriptorSet* c){
    auto* v=lookup(d);
    if(v->motion)v->motion->write(n,w,m,c);
    if(v->half)v->half->inputs.write(n,w,m,c);
    if(v->ao && (m || (n && n<=5 && v->motion->trackingPost())))v->ao->update([&]{
        v->ao->write(n,w,m,c);
    });
    v->UpdateDescriptorSets(d,n,w,m,c);
}
void VKAPI_CALL CmdBindDescriptorSets(VkCommandBuffer cmd,VkPipelineBindPoint point,VkPipelineLayout layout,
    uint32_t first,uint32_t n,const VkDescriptorSet* sets,uint32_t m,const uint32_t* offsets){
    auto* v=lookup(cmd);
    if(point==VK_PIPELINE_BIND_POINT_GRAPHICS && v->motion)v->motion->sets(cmd,layout,first,n,sets);
    if(point==VK_PIPELINE_BIND_POINT_GRAPHICS && v->half)v->half->descriptors(cmd,layout,first,n,sets,m);
    if(v->ao && v->ao->hotLayouts.has(layout))v->ao->record(cmd,[&](auto& c){
        if(point==AoV3::gfx)c.graphics.bind(layout,first,n,sets,m);
    });
    v->CmdBindDescriptorSets(cmd,point,layout,first,n,sets,m,offsets);
}
void VKAPI_CALL CmdPushConstants(VkCommandBuffer cmd,VkPipelineLayout layout,VkShaderStageFlags stages,
    uint32_t offset,uint32_t size,const void* bytes){
    auto* v=lookup(cmd);
    if((stages&VK_SHADER_STAGE_FRAGMENT_BIT) && v->motion) v->motion->constants(cmd,layout,offset,size,bytes);
    v->CmdPushConstants(cmd,layout,stages,offset,size,bytes);
}
void VKAPI_CALL CmdSetViewport(VkCommandBuffer cmd,uint32_t first,uint32_t n,const VkViewport* vp){
    auto* v=lookup(cmd);
    if(v->motion)v->motion->viewport(cmd,first?0:n,vp);
    if(v->ao)v->ao->viewport(cmd,first?0:n,vp);
    if(v->half)v->half->change(cmd,[](auto& b){b.vp={};});
    v->CmdSetViewport(cmd,first,n,vp);
}
void VKAPI_CALL CmdSetViewportWithCountEXT(VkCommandBuffer cmd,uint32_t n,const VkViewport* vp){
    auto* v=lookup(cmd);
    if(v->motion)v->motion->viewport(cmd,n,vp);
    if(v->ao)v->ao->viewport(cmd,n,vp);
    if(v->half && v->half->setState(cmd,&particle_half::State::vp,n==1 && vp?*vp:VkViewport{}))return;
    v->CmdSetViewportWithCountEXT(cmd,n,vp);
}
void VKAPI_CALL CmdSetViewportWithCount(VkCommandBuffer cmd,unsigned n,const VkViewport* vp){
    auto* v=lookup(cmd);
    if(v->motion)v->motion->viewport(cmd,n,vp);
    if(v->ao)v->ao->viewport(cmd,n,vp);
    if(v->half && v->half->setState(cmd,&particle_half::State::vp,n==1 && vp?*vp:VkViewport{}))return;
    v->CmdSetViewportWithCount(cmd,n,vp);
}
// All hooks forward exactly once and use only already mapped staging data.
template<class F> void stripUpdate(Device* v,F action){
    auto* m=v->motion.get();
    if(m && m->fastMode())m->update([&]{action(m->cascade.strip);});
}
void VKAPI_CALL CmdBindVertexBuffers(VkCommandBuffer cmd,uint32_t first,uint32_t n,
        const VkBuffer* b,const VkDeviceSize* offsets){
    auto* v=lookup(cmd);
    if(v->motion)v->motion->vertices(cmd,{});
    v->CmdBindVertexBuffers(cmd,first,n,b,offsets);
}
#define VERTEX_BUFFERS(suffix) \
void VKAPI_CALL CmdBindVertexBuffers2##suffix(VkCommandBuffer cmd,uint32_t first,uint32_t n, \
        const VkBuffer* b,const VkDeviceSize* offsets,const VkDeviceSize* sizes,const VkDeviceSize* strides){ \
    auto* v=lookup(cmd); \
    if(v->motion && v->motion->inCascadeScope()) \
        v->motion->vertices(cmd,CascadeStrip::streams(first,n,b,offsets,sizes,strides)); \
    v->CmdBindVertexBuffers2##suffix(cmd,first,n,b,offsets,sizes,strides); \
}
VERTEX_BUFFERS()
VERTEX_BUFFERS(EXT)
#undef VERTEX_BUFFERS
VkResult VKAPI_CALL BindBufferMemory(VkDevice d,VkBuffer b,VkDeviceMemory m,VkDeviceSize offset){
    auto* v=lookup(d);
    auto result=v->BindBufferMemory(d,b,m,offset);
    if(!result)stripUpdate(v,[&](auto& s){s.bind(b,m,offset);});
    if(!result && v->ao)v->ao->update([&]{v->ao->buffers[b]={m,offset};});
    return result;
}
void VKAPI_CALL DestroyBuffer(VkDevice d,VkBuffer b,const VkAllocationCallbacks* a){
    auto* v=lookup(d);
    stripUpdate(v,[&](auto& s){s.destroy(b);});
    if(v->ao)v->ao->update([&]{++v->ao->epoch;v->ao->buffers.erase(b);v->ao->sizes.erase(b);});
    v->DestroyBuffer(d,b,a);
}
void VKAPI_CALL FreeMemory(VkDevice d,VkDeviceMemory m,const VkAllocationCallbacks* a){
    auto* v=lookup(d);
    stripUpdate(v,[&](auto& s){s.free(m);});
    if(v->ao)v->ao->update([&]{v->ao->maps.erase(m);v->ao->allocationSizes.erase(m);});
    v->FreeMemory(d,m,a);
}
VkResult VKAPI_CALL MapMemory(VkDevice d,VkDeviceMemory m,VkDeviceSize offset,VkDeviceSize size,
        VkMemoryMapFlags flags,void** data){
    auto* v=lookup(d);
    auto result=v->MapMemory(d,m,offset,size,flags,data);
    if(!result)stripUpdate(v,[&](auto& s){s.map(m,offset,size,*data);});
    if(!result && v->ao)v->ao->update([&]{v->ao->maps[m]={static_cast<const char*>(*data),offset,size};});
    return result;
}
void VKAPI_CALL UnmapMemory(VkDevice d,VkDeviceMemory m){
    auto* v=lookup(d);
    stripUpdate(v,[&](auto& s){s.unmap(m);});
    if(v->ao)v->ao->update([&]{v->ao->maps.erase(m);});
    v->UnmapMemory(d,m);
}
#define MEMORY2(suffix) \
VkResult VKAPI_CALL BindBufferMemory2##suffix(VkDevice d,uint32_t n,const VkBindBufferMemoryInfo* info){ \
    auto* v=lookup(d); \
    auto result=v->BindBufferMemory2##suffix(d,n,info); \
    if(!result)stripUpdate(v,[&](auto& s){for(uint32_t i=0;i<n;++i) \
        s.bind(info[i].buffer,info[i].memory,info[i].memoryOffset);}); \
    if(!result && v->ao)v->ao->update([&]{for(unsigned i=0;i<n;++i)v->ao->buffers[info[i].buffer]={info[i].memory,info[i].memoryOffset};}); \
    return result; \
} \
VkResult VKAPI_CALL MapMemory2##suffix(VkDevice d,const VkMemoryMapInfo* info,void** data){ \
    auto* v=lookup(d); \
    auto result=v->MapMemory2##suffix(d,info,data); \
    if(!result)stripUpdate(v,[&](auto& s){s.map(info->memory,info->offset,info->size,*data);}); \
    if(!result && v->ao)v->ao->update([&]{v->ao->maps[info->memory]={static_cast<const char*>(*data),info->offset,info->size};}); \
    return result; \
} \
VkResult VKAPI_CALL UnmapMemory2##suffix(VkDevice d,const VkMemoryUnmapInfo* info){ \
    auto* v=lookup(d); \
    stripUpdate(v,[&](auto& s){s.unmap(info->memory);}); \
    if(v->ao)v->ao->update([&]{v->ao->maps.erase(info->memory);}); \
    return v->UnmapMemory2##suffix(d,info); \
}
MEMORY2()
MEMORY2(KHR)
#undef MEMORY2
#define TRANSFER2(suffix) \
void VKAPI_CALL CmdCopyBuffer2##suffix(VkCommandBuffer cmd,const VkCopyBufferInfo2* info){ \
    auto* v=lookup(cmd); \
    stripUpdate(v,[&](auto& s){s.copy(cmd,*info);}); \
    v->CmdCopyBuffer2##suffix(cmd,info); \
} \
void VKAPI_CALL CmdCopyImageToBuffer2##suffix(VkCommandBuffer cmd,const VkCopyImageToBufferInfo2* info){ \
    auto* v=lookup(cmd); \
    stripUpdate(v,[&](auto& s){s.imageCopy(info->srcImage,info->dstBuffer,info->regionCount,info->pRegions);}); \
    v->CmdCopyImageToBuffer2##suffix(cmd,info); \
} \
VkResult VKAPI_CALL QueueSubmit2##suffix(VkQueue q,uint32_t n,const VkSubmitInfo2* info,VkFence f){ \
    auto* v=lookup(q); \
    bool pending=v->motion && v->motion->cascade.strip.waiting(); \
    if(pending)stripUpdate(v,[&](auto& s){s.submit(n,info,false);}); \
    auto result=v->QueueSubmit2##suffix(q,n,info,f); \
    if(pending && !result)stripUpdate(v,[&](auto& s){s.submit(n,info,true);}); \
    return result; \
}
TRANSFER2()
TRANSFER2(KHR)
#undef TRANSFER2
void VKAPI_CALL CmdCopyBuffer(VkCommandBuffer cmd,VkBuffer src,VkBuffer dst,uint32_t n,const VkBufferCopy* r){
    auto* v=lookup(cmd);
    stripUpdate(v,[&](auto& s){s.copy(cmd,src,dst,n,r);});
    v->CmdCopyBuffer(cmd,src,dst,n,r);
}
void VKAPI_CALL CmdFillBuffer(VkCommandBuffer cmd,VkBuffer b,VkDeviceSize off,VkDeviceSize n,uint32_t data){
    auto* v=lookup(cmd);
    stripUpdate(v,[&](auto& s){s.discard(b,off,n,CascadeStrip::Wipe::fill);});
    v->CmdFillBuffer(cmd,b,off,n,data);
}
void VKAPI_CALL CmdUpdateBuffer(VkCommandBuffer cmd,VkBuffer b,VkDeviceSize off,VkDeviceSize n,const void* data){
    auto* v=lookup(cmd);
    stripUpdate(v,[&](auto& s){s.discard(b,off,n,CascadeStrip::Wipe::update);});
    v->CmdUpdateBuffer(cmd,b,off,n,data);
}
void VKAPI_CALL CmdCopyImageToBuffer(VkCommandBuffer cmd,VkImage src,VkImageLayout layout,VkBuffer dst,
        uint32_t n,const VkBufferImageCopy* regions){
    auto* v=lookup(cmd);
    stripUpdate(v,[&](auto& s){s.imageCopy(src,dst,n,regions);});
    v->CmdCopyImageToBuffer(cmd,src,layout,dst,n,regions);
}
void VKAPI_CALL CmdCopyQueryPoolResults(VkCommandBuffer cmd,VkQueryPool pool,uint32_t first,uint32_t n,
        VkBuffer dst,VkDeviceSize off,VkDeviceSize stride,VkQueryResultFlags flags){
    auto* v=lookup(cmd);
    stripUpdate(v,[&](auto& s){s.query(dst,off,n,stride,flags);});
    v->CmdCopyQueryPoolResults(cmd,pool,first,n,dst,off,stride,flags);
}
void VKAPI_CALL CmdDraw(VkCommandBuffer cmd,uint32_t count,uint32_t instances,uint32_t first,uint32_t base){
    auto* v=lookup(cmd);
    if(v->half)v->half->interrupt(cmd);
    Batch b{};
    if(v->motion)b=v->motion->select(cmd,count==4 && instances==1 && !first && !base);
    if(v->ao && count==4 && instances==1 && !first && !base &&
       b.native && v->ao->hotPipelines.has(b.original)){
        bool handled=false;
        v->ao->update([&]{handled=v->ao->draw(cmd,b);});
        if(handled)return;
    }
    if(b.native)v->CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,b.native);
    if(b.small){
        const auto& grid=b.grid;
        const float h=0.5f*grid.height;
        VkViewport vp{0,h,0.5f*grid.width,-h,0,1};
        v->CmdSetViewportWithCount(cmd,1,&vp);
    }
    v->CmdDraw(cmd,count,instances,first,base);
    if(b.small) {
        const auto& grid=b.grid;
        const float h=float(grid.height);
        VkViewport full{0,h,float(grid.width),-h,0,1};
        v->CmdSetViewportWithCount(cmd,1,&full);
    }
    if(b.native)v->CmdBindPipeline(cmd,VK_PIPELINE_BIND_POINT_GRAPHICS,b.original);
}
VkResult VKAPI_CALL QueuePresentKHR(VkQueue queue,const VkPresentInfoKHR* info) {
    auto* v=lookup(queue);
    if(v->backend) {
        auto frame=++v->frames;
        if(frame==240 || frame%3600==0) v->report();
        else if(v->half && frame%120==0 && (v->half->created || v->half->reasons || v->half->failures))
            v->half->report(frame);
        if(v->motion && v->motion->compactFog && !(frame%3600)) {
            fprintf(stderr,"NVR compact fog passes=%llu composites=%llu.\n",
                    (unsigned long long)v->motion->compactPasses.load(),
                    (unsigned long long)v->motion->compactDraws.load());
        }
#ifdef NVR_LAB
        if(frame%8==0){
            if(const auto* control=getenv("NVR_SPRITE_CONTROL")){
                if(auto* f=fopen(control,"r")){
                    auto c=fgetc(f);fclose(f);
                    v->backend->pairedSprites=c=='p';
                    if(c=='1' || c=='0')v->backend->particles=c=='1';
                }
            }
        }
        if(v->backend->pairedSprites.load(std::memory_order_relaxed))
            v->backend->particles=bool((frame^(frame>>1))&1);
        if(v->motion && frame%8==0){
            if(const auto* control=getenv("NVR_MOTION_CONTROL")){
                if(auto* f=fopen(control,"r")){
                    auto c=fgetc(f);fclose(f);
                    if(c=='1' || c=='0')v->motion->enabled=c=='1';
                }
            }
        }
        if(frame%480==0)v->report();
        auto& b=*v->backend;
        if(v->timings) {
            auto& s=b.stats;
            timespec t{};clock_gettime(CLOCK_MONOTONIC,&t);
            fprintf(v->timings,"%" PRIu64 ",%lld,%d,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n",
                frame,1000000000LL*t.tv_sec+t.tv_nsec,int(b.enabled.load()),s.built.load(),s.failed.load(),
                s.draws[0].load(),s.draws[1].load(),s.draws[2].load());
            if(frame%16==0) fflush(v->timings);
        }
        if(frame%8==0 && !v->control.empty()) {
            if(auto* f=fopen(v->control.c_str(),"r")) {
                int value=fgetc(f);
                if(value=='0' || value=='1') b.enabled=value=='1';
                fclose(f);
            }
        }
#endif
    }
    return v->QueuePresentKHR(queue,info);
}
void VKAPI_CALL DestroyDevice(VkDevice d,const VkAllocationCallbacks* alloc) {
    std::unique_ptr<Device> v;
    {
        std::unique_lock lock(registry);
        auto it=devices.find(key(d));
        v=std::move(it->second);
        devices.erase(it);++deviceEpoch;
    }
    if(v->backend) v->report();
    v->ao.reset();
    v->half.reset();
    v->motion.reset();
    v->backend.reset();
    v->DestroyDevice(d,alloc);
}
template<class T> T* chain(const void* ptr,VkStructureType type) {
    auto* c=(T*)ptr;
    while(c && (c->sType!=type || c->function!=VK_LAYER_LINK_INFO)) c=(T*)c->pNext;
    return c;
}
VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo* info,const VkAllocationCallbacks* alloc,VkInstance* out) {
    auto* l=chain<VkLayerInstanceCreateInfo>(info->pNext,VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO);
    if(!l || !l->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
    auto get=l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    bootstrap=get;
    l->u.pLayerInfo=l->u.pLayerInfo->pNext;
    auto create=(PFN_vkCreateInstance)get(nullptr,"vkCreateInstance");
    auto result=create(info,alloc,out);
    if(!result) {
        try {
            std::unique_lock lock(registry);
            instances.emplace(key(*out),Instance{*out,get,selected()});
        } catch(...) {
            ((PFN_vkDestroyInstance)get(*out,"vkDestroyInstance"))(*out,alloc);
            return VK_ERROR_OUT_OF_HOST_MEMORY;
        }
    }
    return result;
}
void VKAPI_CALL DestroyInstance(VkInstance i,const VkAllocationCallbacks* alloc) {
    auto get=instance(i).next;
    {
        std::unique_lock lock(registry);
        instances.erase(key(i));
    }
    ((PFN_vkDestroyInstance)get(i,"vkDestroyInstance"))(i,alloc);
}
bool supported(Instance parent,VkPhysicalDevice gpu,bool& quad,bool& tiles) {
    if(!parent.enabled) return false;
    auto get=(PFN_vkGetPhysicalDeviceProperties2)parent.next(parent.instance,"vkGetPhysicalDeviceProperties2");
    if(!get) return false;
    VkPhysicalDeviceFloatControlsProperties fp{};
    fp.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES;
    VkPhysicalDeviceProperties2 info{};
    info.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;info.pNext=&fp;
    VkPhysicalDeviceSubgroupProperties groups{};
    groups.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
    fp.pNext=&groups;
    get(gpu,&info);
    quad=(groups.supportedStages&VK_SHADER_STAGE_FRAGMENT_BIT) && (groups.supportedOperations&VK_SUBGROUP_FEATURE_QUAD_BIT);
    auto& p=info.properties;
    tiles=particle_half::tileLimits(p.limits);
    return nier_compat::supported(p,fp.shaderSignedZeroInfNanPreserveFloat32);
}
void configureFog(Motion& motion,bool viewport) {
    const auto grid=dxvk::nvr_fsr::mode;
    const bool allowFog=!grid || dxvk::nvr_fsr::enabled("NIER_FSR_FOG");
    motion.inputs.menu=allowFog && dxvk::nvr_fsr::menu;
    if(grid && allowFog){
        motion.inputs.renderWidth=grid.w;
        motion.inputs.renderHeight=grid.h;
    }
    const char* fog=std::getenv("NIER_FOG");
    const char* scene=std::getenv("NIER_SCENE");
    const char* filters=std::getenv("NIER_FILTERS");
    motion.halfFog=!grid && fog && !std::strcmp(fog,"half") &&
        scene && !std::strcmp(scene,"1") && filters && !std::strcmp(filters,"2");
    motion.compactFog=allowFog && (!fog || !std::strcmp(fog,"compact")) &&
        viewport && scene && !std::strcmp(scene,"1") &&
        filters && !std::strcmp(filters,"2");
}
VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice gpu,const VkDeviceCreateInfo* info,
        const VkAllocationCallbacks* alloc,VkDevice* out) {
    auto* l=chain<VkLayerDeviceCreateInfo>(info->pNext,VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    if(!l || !l->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
    auto parent=instance(gpu);
    auto gdpa=l->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    auto gi=l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    l->u.pLayerInfo=l->u.pLayerInfo->pNext;
    auto create=(PFN_vkCreateDevice)gi(parent.instance,"vkCreateDevice");
    auto result=create(gpu,info,alloc,out);
    if(result) return result;
    try {
        auto v=std::make_unique<Device>();
        v->next=gdpa;
#define GET(name) v->name=(PFN_vk##name)gdpa(*out,"vk" #name);
        INTERCEPT(GET)
        STRIP_INTERCEPT(GET) MEMORY_INTERCEPT(GET)
        if(particle_half::requested()){ HALF_INTERCEPT(GET) }
        if(post::aoMode("NIER_AO_V3") || particle_half::requested()){ AO_INTERCEPT(GET) }
        else if(v->bloom.enabled){ BLOOM_INTERCEPT(GET) }
#undef GET
        bool quad=false,tiles=false;
        if(supported(parent,gpu,quad,tiles)) {
            Dispatch api{v->CreateGraphicsPipelines,v->DestroyPipeline,
                (PFN_vkCreateShaderModule)gdpa(*out,"vkCreateShaderModule"),
                (PFN_vkDestroyShaderModule)gdpa(*out,"vkDestroyShaderModule"),
                v->CmdBindPipeline,v->CmdDrawIndexed};
            if(api.create && api.destroy && api.module && api.release && api.bind && api.draw) {
                v->backend=std::make_unique<Renderer>(*out,api);
                if(particle_half::requested() && !dxvk::nvr_fsr::mode && !requested4x()){
                    auto half=std::make_unique<particle_half::Pass>();
                    // The pinned DXVK bridge exposes the enabled core features here.
                    const bool gs=info->pEnabledFeatures && info->pEnabledFeatures->geometryShader;
                    half->composite={tiles && gs && particle_half::wantsTiles(),
                                     quad && particle_half::wantsQuad()};
                    if(half->init(*out,api,gdpa,gpu,parent.instance,parent.next))v->half=std::move(half);
                }
                if(v->CmdDraw && v->CmdBindDescriptorSets && v->CmdPushConstants &&
                   v->CreateSampler && v->DestroySampler && v->UpdateDescriptorSets)
                    v->motion=std::make_unique<Motion>(*out,api);
                if(auto mode=post::aoMode("NIER_AO_V3");mode && v->motion){
                    auto ao=std::make_unique<AoV3>();
                    if(ao->init(*out,api,gdpa,mode,gpu,parent.instance,parent.next))v->ao=std::move(ao);
                }
                if(v->motion && quad && v->CreateImage && v->CreateImageView && v->DestroyImage && v->DestroyImageView)
                    v->motion->inputs.supported=true;
                if(v->motion && v->motion->inputs.supported){
                    configureFog(*v->motion,v->CmdSetViewportWithCount);
                    const char* edge=std::getenv("NIER_CONTOUR");
                    v->motion->inputs.contour=edge && std::strcmp(edge,"1")==0;
                }
                fprintf(stderr,"NVR depth renderer ready.\n");
#ifdef NVR_LAB
                if(auto* dir=getenv("NVR_LAB_DIR")) {
                    v->control=std::string(dir)+"/enable";
                    auto csv=std::string(dir)+"/render-"+std::to_string(getpid())+".csv";
                    v->timings=fopen(csv.c_str(),"w");
                    if(v->timings) fprintf(v->timings,"frame,ns,enabled,programs,failed,rigid,instanced,skinned\n");
                }
#endif
            }
        } else if(parent.enabled) fprintf(stderr,"NVR unsupported device or driver, using bridge.\n");
        std::unique_lock lock(registry);
        devices.emplace(key(*out),std::move(v));
    } catch(...) {
        ((PFN_vkDestroyDevice)gdpa(*out,"vkDestroyDevice"))(*out,alloc);
        return VK_ERROR_OUT_OF_HOST_MEMORY;
    }
    return VK_SUCCESS;
}
#define MATCH(n) if(!strcmp(name,"vk" #n)) return (PFN_vkVoidFunction)n;
PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice d,const char* name) {
    MATCH(GetDeviceProcAddr)
    if(!d) return nullptr;
    auto* v=lookup(d);
    if(!v) return nullptr;
    auto fn=v->next(d,name);
    if(!fn) return nullptr;
    MATCH(DestroyDevice)
    if(v->backend) { INTERCEPT(MATCH) if(v->bloom.enabled){ BLOOM_INTERCEPT(MATCH) } }
    if(v->half){HALF_INTERCEPT(MATCH) AO_INTERCEPT(MATCH)}
    if(v->ao){
        AO_INTERCEPT(MATCH) MEMORY_INTERCEPT(MATCH)
    }
    if(v->motion && v->motion->fastMode()) { STRIP_INTERCEPT(MATCH) MEMORY_INTERCEPT(MATCH) }
    return fn;
}
PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance i,const char* name) {
    MATCH(GetInstanceProcAddr) MATCH(GetDeviceProcAddr) MATCH(CreateInstance)
    if(!i) {
        auto get=bootstrap.load();
        return get?get(i,name):nullptr;
    }
    auto parent=instance(i);
    if(!parent.next) return nullptr;
    auto fn=parent.next(i,name);
    if(!fn) return nullptr;
    MATCH(CreateDevice) MATCH(DestroyInstance) MATCH(DestroyDevice)
    if(parent.enabled) {
        INTERCEPT(MATCH) STRIP_INTERCEPT(MATCH) MEMORY_INTERCEPT(MATCH)
        // Instance lookup can precede device creation. Use the requested
        // mask here, then gate by the actual supported bits on the device.
        if(Bloom::requested()){ BLOOM_INTERCEPT(MATCH) }
        if(particle_half::requested()){ HALF_INTERCEPT(MATCH) AO_INTERCEPT(MATCH) }
        if(post::aoMode("NIER_AO_V3")){
            AO_INTERCEPT(MATCH)
        }
    }
    return fn;
}
}
extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface* p) {
    if(p->loaderLayerInterfaceVersion<2) return VK_ERROR_INITIALIZATION_FAILED;
    p->loaderLayerInterfaceVersion=2;
    p->pfnGetInstanceProcAddr=GetInstanceProcAddr;
    p->pfnGetDeviceProcAddr=GetDeviceProcAddr;
    p->pfnGetPhysicalDeviceProcAddr=nullptr;
    return VK_SUCCESS;
}
