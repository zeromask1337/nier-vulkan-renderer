// Replay-only. Restore the full resolve area, optionally restore the skin
// and filter scissors too. The shortened resolve is a negative control.
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cstdlib>
namespace {
PFN_vkGetInstanceProcAddr next_i;
PFN_vkGetDeviceProcAddr next_d;
VkInstance inst;
#define HOOKS(X) X(CmdBeginRendering) X(CmdBeginRenderingKHR) X(CmdSetScissorWithCount) X(CmdSetScissorWithCountEXT) X(CmdSetScissor)
#define DECLARE(name) PFN_vk##name real##name;
HOOKS(DECLARE)
#undef DECLARE
static VkRect2D match[96];
static unsigned count=0;
static constexpr VkRect2D wide={{0,0},{2560,1440}}, empty={{0,0},{1,1}};
static std::atomic<int> mode, clips, resolves;

extern "C" int nvrSetArea(int m,unsigned n,const VkRect2D* p,int* edits) {
    if (n>96) return -1;
    if (p) {
        count=n;
        for (unsigned i=0;i<n;++i)match[i]=p[i];
    }
    mode.store(m);
    if (edits)*edits=clips.exchange(0);
    return resolves.exchange(0);
}
static const VkRect2D* edit(unsigned n,const VkRect2D* s) {
    const auto m=mode.load();
    if ((m==2 || m==4) && n==1)for(unsigned i=0;i<(m==4?count-8:count);i++) {
        if(std::memcmp(&match[i],s,sizeof(*s)))continue;
        ++clips;
        return &wide;
    }
    return s;
}
#define WITHCOUNT(name) void VKAPI_CALL name(VkCommandBuffer b,unsigned n,const VkRect2D* s) { real##name(b,n,edit(n,s)); }
WITHCOUNT(CmdSetScissorWithCount)
WITHCOUNT(CmdSetScissorWithCountEXT)
void VKAPI_CALL CmdSetScissor(VkCommandBuffer b,unsigned first,unsigned n,const VkRect2D* s) {
    realCmdSetScissor(b,first,n,first?s:edit(n,s));
}
static const VkRenderingInfo* replace(const VkRenderingInfo* p,VkRenderingInfo& copy) {
    auto m=mode.load();
    if (!m || !p || p->colorAttachmentCount!=1 || !p->pColorAttachments ||
        p->pColorAttachments[0].resolveMode!=VK_RESOLVE_MODE_AVERAGE_BIT ||
        !p->pColorAttachments[0].resolveImageView || p->pDepthAttachment ||
        p->pStencilAttachment || p->layerCount!=1) return p;
    for (unsigned i=0;i<count;i++) {
        if(std::memcmp(&match[i],&p->renderArea,sizeof(VkRect2D)))continue;
        ++resolves;
        copy=*p;
        copy.renderArea=m==3?empty:wide;
        return &copy;
    }
    return p;
}
#define BEGIN(name) void VKAPI_CALL name(VkCommandBuffer b,const VkRenderingInfo* p) { VkRenderingInfo q{}; real##name(b,replace(p,q)); }
BEGIN(CmdBeginRendering)
BEGIN(CmdBeginRenderingKHR)
#include "replay_layer.hpp"
