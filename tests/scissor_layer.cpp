// Test-only Vulkan layer for one local RenderDoc replay device.
// Widen captured per-draw scissors for the six sparse lighting draws,
// or collapse them for a sensitivity check. All other state passes through.
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
namespace {
PFN_vkGetInstanceProcAddr next_i;
PFN_vkGetDeviceProcAddr next_d;
VkInstance inst;
#define HOOKS(X) X(CmdSetScissorWithCount) X(CmdSetScissorWithCountEXT) X(CmdSetScissor)
#define DECLARE(name) PFN_vk##name real##name;
HOOKS(DECLARE)
#undef DECLARE
static VkRect2D match[6];
static std::atomic<int> mode, changes;
extern "C" int nvrSetClip(int m,const VkRect2D* p) {
    if(p)for(unsigned i=0;i<6;i++)match[i]=p[i];
    mode.store(m); return changes.exchange(0);
}
static const VkRect2D* edit(unsigned n,const VkRect2D* s) {
    const auto m=mode.load();
    if(m && n==1)for(const auto& rect:match) {
        if(std::memcmp(&rect,s,sizeof(*s)))continue;
        static constexpr VkRect2D wide={{0,0},{2560,1440}}, empty={{0,0},{1,1}};
        ++changes;return m==1?&wide:&empty;
    }
    return s;
}
#define WITHCOUNT(name) void VKAPI_CALL name(VkCommandBuffer b,unsigned n,const VkRect2D* s) { real##name(b,n,edit(n,s)); }
WITHCOUNT(CmdSetScissorWithCount)
WITHCOUNT(CmdSetScissorWithCountEXT)
void VKAPI_CALL CmdSetScissor(VkCommandBuffer b,unsigned first,unsigned n,const VkRect2D* s) {
    realCmdSetScissor(b,first,n,first?s:edit(n,s));
}
#include "replay_layer.hpp"
