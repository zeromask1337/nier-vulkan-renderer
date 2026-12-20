// Test-only Vulkan layer for a single RenderDoc replay device. Drop a
// validated sequence of redundant depth draws in the captured prepass.
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <atomic>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>
#include <cmath>
namespace {
PFN_vkGetInstanceProcAddr next_i;
PFN_vkGetDeviceProcAddr next_d;
VkInstance inst;
#define HOOKS(X) X(CmdDrawIndexed) X(CmdSetViewportWithCount) X(CmdSetViewportWithCountEXT) X(BeginCommandBuffer)
#define DECLARE(name) PFN_vk##name real##name;
HOOKS(DECLARE)
#undef DECLARE

using Draw = VkDrawIndexedIndirectCommand;
static std::mutex guard;
static std::vector<Draw> table;
static unsigned cursor, changes, mode;
struct View {
    VkViewport vp;
    PFN_vkCmdSetViewportWithCount emit;
};
static std::unordered_map<VkCommandBuffer,View> views;
VkResult VKAPI_CALL BeginCommandBuffer(VkCommandBuffer c,const VkCommandBufferBeginInfo* b) {
    {std::lock_guard lock(guard);views.erase(c);}
    return realBeginCommandBuffer(c,b);
}
static void observe(VkCommandBuffer c,unsigned count,const VkViewport* vp,PFN_vkCmdSetViewportWithCount next) {
    {
        std::lock_guard lock(guard);
        if(mode==3 && count==1 && vp)views[c]={vp[0],next};
        else views.erase(c);
    }
    next(c,count,vp);
}
void VKAPI_CALL CmdSetViewportWithCount(VkCommandBuffer c,unsigned count,const VkViewport* vp) {
    observe(c,count,vp,realCmdSetViewportWithCount);
}
void VKAPI_CALL CmdSetViewportWithCountEXT(VkCommandBuffer c,unsigned count,const VkViewport* vp) {
    observe(c,count,vp,realCmdSetViewportWithCountEXT);
}

extern "C" int nvrReplaySeed(unsigned next, const Draw* list,unsigned count) {
    std::lock_guard lock(guard);
    if(list && count) table.assign(list,list+count);
    int ret=changes;
    cursor=changes=0;
    mode=next;views.clear();
    return ret;
}
void VKAPI_CALL CmdDrawIndexed(VkCommandBuffer c, unsigned n, unsigned k, unsigned first, int base, unsigned start){
    const Draw draw={n,k,first,base,start};
    View saved{};
    {
        std::lock_guard lock(guard);
        bool skip=mode==2;
        if((mode==1 || mode==3) && cursor<table.size() && !memcmp(&table[cursor],&draw,sizeof(draw))){
            ++cursor;
            skip=mode==1;
            if(mode==3 && views.count(c)){
                saved=views.at(c);
                ++changes;
            }
        }
        if(skip) { ++changes;return; }
    }
    // Reproduce the original error for only these early draws. Restore the
    // jittered viewport before any regular color-producing draw.
    if(saved.emit) {
        auto unaligned=saved.vp;
        unaligned.x=std::round(unaligned.x);unaligned.y=std::round(unaligned.y);
        saved.emit(c,1,&unaligned);
    }
    realCmdDrawIndexed(c,n,k,first,base,start);
    if(saved.emit)saved.emit(c,1,&saved.vp);
}
#include "replay_layer.hpp"
