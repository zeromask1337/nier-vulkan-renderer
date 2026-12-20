#include <cmath>
// Tiny Linux Vulkan layer for a single-instance, single-device DXVK run.
// Record presentation intervals and workload metadata, never frame contents.
// Observe production builds and diagnose dynamic-rendering attachment operations.
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <unistd.h>

namespace {
PFN_vkGetInstanceProcAddr next_i;
PFN_vkGetDeviceProcAddr next_d;
VkInstance inst;
FILE *frames, *meta;
std::atomic<unsigned> indexed{}, draws{}, computes{}, passes{}, compilations{};
std::atomic<unsigned> frame{0};
long long previous;

long long now() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return 1000000000LL * t.tv_sec + t.tv_nsec;
}
FILE *output(const char *type) {
    char name[4096];
    auto dir = getenv("NIER_PERF_DIR");
    if (!dir || snprintf(name, sizeof(name), "%s/%s-%d.csv", dir, type, getpid()) >= int(sizeof(name))) return nullptr;
    return fopen(name, "w");
}

#define HOOKS(X) X(AllocateMemory) X(FreeMemory) X(MapMemory) X(UnmapMemory) X(BindBufferMemory) X(DestroyBuffer) X(UpdateDescriptorSets) X(QueuePresentKHR) X(CreateSwapchainKHR) X(CreateImage) X(CreateGraphicsPipelines) \
    X(CmdDrawIndexed) X(CmdDraw) X(CmdDispatch) X(CmdBeginRendering) X(CmdBeginRenderingKHR)
#define DECLARE(name) PFN_vk##name real##name;
HOOKS(DECLARE)
#undef DECLARE
#include "camera.hpp"

VkResult VKAPI_CALL QueuePresentKHR(VkQueue q, const VkPresentInfoKHR *info) {
    const auto t = now();
    const auto result = realQueuePresentKHR(q, info);
    const auto end = now();
    if (frames) {
        fprintf(frames, "%u,%lld,%.6f,%.6f,%d,%u,%u,%u,%u,%u\n", frame.load(), t,
            previous ? (t - previous) / 1e6 : 0., (end - t) / 1e6, result,
            indexed.exchange(0), draws.exchange(0), computes.exchange(0),
            passes.exchange(0), compilations.exchange(0));
        if ((frame & 15u) == 0) fflush(frames);
    }
    previous = t;
    ++frame;
    return result;
}
VkResult VKAPI_CALL CreateSwapchainKHR(VkDevice d, const VkSwapchainCreateInfoKHR *p,
                                  const VkAllocationCallbacks *a, VkSwapchainKHR *out) {
    auto result = realCreateSwapchainKHR(d,p,a,out);
    if (meta && !result) {
        fprintf(meta, "swapchain,%lld,%u,%u,%u,1,%u\n", now(), p->imageExtent.width,
          p->imageExtent.height, p->imageFormat, p->presentMode);
        fflush(meta);
    }
    return result;
}
VkResult VKAPI_CALL CreateImage(VkDevice d, const VkImageCreateInfo *p,
                                  const VkAllocationCallbacks *a, VkImage *out) {
    const auto result = realCreateImage(d,p,a,out);
    if (meta && !result && (p->usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_STORAGE_BIT))) {
        fprintf(meta, "target,%lld,%u,%u,%u,%u,%u\n", now(), p->extent.width, p->extent.height,
                p->format, p->samples, p->usage);
    }
    return result;
}
VkResult VKAPI_CALL CreateGraphicsPipelines(VkDevice d, VkPipelineCache c, uint32_t n,
                     const VkGraphicsPipelineCreateInfo *p, const VkAllocationCallbacks *a, VkPipeline *out) {
    compilations.fetch_add(n, std::memory_order_relaxed);
    auto result = realCreateGraphicsPipelines(d,c,n,p,a,out);
    return result;
}
void VKAPI_CALL CmdDrawIndexed(VkCommandBuffer c, uint32_t a, uint32_t b, uint32_t i, int32_t j, uint32_t k) {
    indexed.fetch_add(1,std::memory_order_relaxed);
    realCmdDrawIndexed(c,a,b,i,j,k);
}
void VKAPI_CALL CmdDraw(VkCommandBuffer c,uint32_t a,uint32_t b,uint32_t i,uint32_t j) {
    draws.fetch_add(1,std::memory_order_relaxed);
    realCmdDraw(c,a,b,i,j);
}
void VKAPI_CALL CmdDispatch(VkCommandBuffer c, uint32_t x, uint32_t y, uint32_t z) {
    computes.fetch_add(1,std::memory_order_relaxed);
    realCmdDispatch(c,x,y,z);
}
void VKAPI_CALL CmdBeginRendering(VkCommandBuffer c, const VkRenderingInfo *p) {
    passes.fetch_add(1,std::memory_order_relaxed);
    realCmdBeginRendering(c,p);
}
void VKAPI_CALL CmdBeginRenderingKHR(VkCommandBuffer c, const VkRenderingInfo *p) {
    passes.fetch_add(1,std::memory_order_relaxed);
    realCmdBeginRenderingKHR(c,p);
}

template<class T> T *linkInfo(const void *p, VkStructureType type) {
    auto *node = (T*)p;
    while (node && (node->sType != type || node->function != VK_LAYER_LINK_INFO))
        node = (T*)node->pNext;
    return node;
}
VkResult VKAPI_CALL CreateInstance(const VkInstanceCreateInfo *p, const VkAllocationCallbacks *a, VkInstance *out) {
    auto *l = linkInfo<VkLayerInstanceCreateInfo>(p->pNext,VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO);
    if (!l || !l->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
    next_i = l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    auto create = (PFN_vkCreateInstance)next_i(nullptr, "vkCreateInstance");
    auto r = create(p, a, out);
    if (!r) inst = *out;
    return r;
}
VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice gpu, const VkDeviceCreateInfo *p, const VkAllocationCallbacks *a, VkDevice *out) {
    auto *l = linkInfo<VkLayerDeviceCreateInfo>(p->pNext,VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    if (!l || !l->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
    auto gi = l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    next_d = l->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    auto create = (PFN_vkCreateDevice)gi(inst,"vkCreateDevice");
    auto r = create(gpu,p,a,out);
    if (!r) {
#define GET(name) real##name = (PFN_vk##name)next_d(*out,"vk" #name);
        HOOKS(GET)
#undef GET
        route::init(gpu,gi);
        if (!frames && (frames = output("frames")))
            fputs("frame,mono_ns,dt_ms,present_ms,result,indexed,draws,dispatches,passes,pipelines\n", frames);
        if (!meta && (meta = output("images"))) {
            setvbuf(meta, nullptr, _IOLBF, 0);
            fputs("object,mono_ns,width,height,format,samples,usage_or_mode\n", meta);
        }
    }
    return r;
}
#define MATCH(name) if (!strcmp(s,"vk" #name)) return (PFN_vkVoidFunction)name;
PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice d, const char *s) {
    MATCH(GetDeviceProcAddr)
    auto real = next_d(d,s);
    if (!real) return nullptr;
    HOOKS(MATCH)
    return real;
}
PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance i, const char *s) {
    MATCH(GetInstanceProcAddr) MATCH(GetDeviceProcAddr) MATCH(CreateInstance) MATCH(CreateDevice)
    if (!next_i || !i) return nullptr;
    auto real = next_i(i,s);
    if (!real) return nullptr;
    HOOKS(MATCH)
    return real;
}
}
extern "C" VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v) {
    if (v->loaderLayerInterfaceVersion < 2) return VK_ERROR_INITIALIZATION_FAILED;
    v->loaderLayerInterfaceVersion = 2;
    v->pfnGetInstanceProcAddr = GetInstanceProcAddr;
    v->pfnGetDeviceProcAddr = GetDeviceProcAddr;
    v->pfnGetPhysicalDeviceProcAddr = nullptr;
    return VK_SUCCESS;
}
