// Explicit, process-local Vulkan layer for NieR:Automata via DXVK on Linux.
// The optional A/B harness is excluded from the player build.
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unistd.h>
#include "rewrite.hpp"
#include "scan.hpp"

namespace {
using nier::Kind;
PFN_vkGetInstanceProcAddr next_i;
PFN_vkGetDeviceProcAddr next_d;
VkInstance inst;
VkDevice device;
bool active;
int level; // 0 original, 1 shaders without discard, 2 all matched shaders
std::atomic<unsigned> changes{0}, fallbacks{0};

bool isGame() {
    const char *id = getenv("SteamAppId");
    if (!id || strcmp(id, "524220")) return false;
    auto f = fopen("/proc/self/cmdline", "rb");
    if (!f) return false;
    char cmd[4096] = {};
    auto bytes = fread(cmd,1,sizeof(cmd)-1,f);
    fclose(f);
    if (!bytes) return false;
    auto base = strrchr(cmd,'/');
    auto exe = base ? base+1 : cmd;
    if (auto win = strrchr(exe,'\\')) exe = win+1;
    return !strcasecmp(exe,"NieRAutomata.exe");
}

#ifdef NIER_BENCH
#define EXTRA(X) X(CmdBindPipeline) X(DestroyPipeline) X(QueuePresentKHR) \
    X(CmdBeginRendering) X(CmdBeginRenderingKHR) X(CmdEndRendering) X(CmdEndRenderingKHR) \
    X(CmdDrawIndexed) X(CmdDraw)
#else
#define EXTRA(X)
#endif
#define HOOKS(X) X(CreateShaderModule) X(DestroyShaderModule) X(CreateComputePipelines) X(CreateGraphicsPipelines) X(DestroyDevice) EXTRA(X)
#define DECLARE(name) PFN_vk##name real##name;
HOOKS(DECLARE)
#undef DECLARE
#include "tiles.hpp"
#include "compute.hpp"

// Keep all temporary structures alive until the downstream call returns.
struct Variant {
    VkGraphicsPipelineCreateInfo pipeline{};
    VkPipelineMultisampleStateCreateInfo ms{};
    VkShaderModuleCreateInfo mod{};
    std::vector<VkPipelineShaderStageCreateInfo> stages;
    std::vector<uint32_t> words;
    uint64_t hash = 0;
    Kind prepare(const VkGraphicsPipelineCreateInfo& src) {
        auto m = src.pMultisampleState;
        if (!m || !m->sampleShadingEnable || m->minSampleShading != 1.0f ||
            (m->rasterizationSamples != 2 && m->rasterizationSamples != 4 && m->rasterizationSamples != 8) ||
            src.stageCount != 2 || !src.pStages || !src.pColorBlendState ||
            src.pColorBlendState->attachmentCount != 1 || m->alphaToCoverageEnable ||
            (src.flags & (VK_PIPELINE_CREATE_LIBRARY_BIT_KHR | VK_PIPELINE_CREATE_DERIVATIVE_BIT)))
            return Kind::skip;
        for (auto h = static_cast<const VkBaseInStructure*>(src.pNext); h; h=h->pNext) {
            if (h->sType==VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR ||
                h->sType==VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT)
                return Kind::skip;
        }
        for (unsigned i=0; i<src.stageCount; ++i) {
            const auto& s = src.pStages[i];
            if (s.stage != VK_SHADER_STAGE_FRAGMENT_BIT || s.module || !s.pNext) continue;
            const auto *meta = static_cast<const VkShaderModuleCreateInfo*>(s.pNext);
            if (meta->sType != VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO ||
                !meta->pCode || !meta->codeSize || meta->codeSize%4) return Kind::skip;
            const auto size = meta->codeSize / sizeof(uint32_t);
            hash = nier::fingerprint(meta->pCode,size);
            if (!nier::known(hash)) return Kind::skip;
            const auto kind = nier::convert(meta->pCode,size,words);
            if (kind == Kind::skip) return kind;
            pipeline = src;
            ms = *m;
            ms.sampleShadingEnable = VK_FALSE;
            ms.minSampleShading = 0.0f;
            pipeline.pMultisampleState = &ms;
            stages.assign(src.pStages, src.pStages+src.stageCount);
            mod = *meta;
            mod.codeSize = words.size()*sizeof(uint32_t);
            mod.pCode = words.data();
            stages[i].pNext = &mod;
            pipeline.pStages = stages.data();
            return kind;
        }
        return Kind::skip;
    }
};

#ifdef NIER_BENCH
#include "../bench/probe.hpp"
#endif

VkResult VKAPI_CALL CreateGraphicsPipelines(VkDevice d, VkPipelineCache c, uint32_t n,
                     const VkGraphicsPipelineCreateInfo *p, const VkAllocationCallbacks *a, VkPipeline *out) {
    auto pass = [&]{return realCreateGraphicsPipelines(d,c,n,p,a,out);};
    if (!active || d!=device || n!=1) return pass();
    Variant alt;
    Kind kind = alt.prepare(*p);
#ifdef NIER_BENCH
    VkResult original = pass();
    if (original != VK_SUCCESS || kind==Kind::skip) return original;
    VkPipeline other = VK_NULL_HANDLE;
    auto result = realCreateGraphicsPipelines(d,c,1,&alt.pipeline,a,&other);
    if (result == VK_SUCCESS) {
        std::lock_guard lock(bindLock);
        alts[*out] = {other,static_cast<int>(kind)};
        ++changes;
    } else ++fallbacks;
    return original;
#else
    if (kind==Kind::skip || static_cast<int>(kind)>level) return pass();
    auto result = realCreateGraphicsPipelines(d,c,1,&alt.pipeline,a,out);
    if (result == VK_SUCCESS) {
        if (changes.fetch_add(1)==0)
            fprintf(stderr,"NieR per-pixel shading: first pipeline enabled (%ux).\n",alt.ms.rasterizationSamples);
        return result;
    }
    // A hard device error is never recoverable by trying another variant.
    if (result == VK_ERROR_DEVICE_LOST || result == VK_ERROR_OUT_OF_HOST_MEMORY ||
        result == VK_ERROR_OUT_OF_DEVICE_MEMORY) return result;
    ++fallbacks;
    return pass();
#endif
}

void VKAPI_CALL DestroyDevice(VkDevice d,const VkAllocationCallbacks *a) {
    if (active && d==device) {
#ifdef NIER_BENCH
        teardown(d);
#endif
        if(shortLoop) {
            fprintf(stderr,"NieR compute changed %u, fallback %u.\n",shortened.load(),rejected.load());
            std::lock_guard lock(computeLock);
            matches.clear();
        }
        fprintf(stderr,"NieR per-pixel shading: %u pipelines changed, %u fallbacks.\n",
            changes.load(),fallbacks.load());
    }
    realDestroyDevice(d,a);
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
    auto create = (PFN_vkCreateInstance)next_i(nullptr,"vkCreateInstance");
    auto r = create(p,a,out);
    if (!r) {
        inst=*out;
        auto mode=getenv("NIER_SHADING");
        level = mode && !strcmp(mode,"full") ? 2 : mode && !strcmp(mode,"solid") ? 1 : 0;
        active = isGame() && level;
        const char* loop=getenv("NIER_SHORT_LOOP");
        shortLoop=active && loop && !strcmp(loop,"1");
    }
    return r;
}
VkResult VKAPI_CALL CreateDevice(VkPhysicalDevice gpu, const VkDeviceCreateInfo *p,
                                  const VkAllocationCallbacks *a, VkDevice *out) {
    auto *l = linkInfo<VkLayerDeviceCreateInfo>(p->pNext,VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO);
    if (!l || !l->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;
    auto gi = l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    next_d = l->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    auto create = (PFN_vkCreateDevice)gi(inst,"vkCreateDevice");
    auto r = create(gpu,p,a,out);
    if (!r && active && !device) {
        device=*out;
        if(shortLoop) { try { tiles=supportsTiles(gpu); } catch(...) { tiles=false; } }
#define GET(name) real##name = (PFN_vk##name)next_d(*out,"vk" #name);
        HOOKS(GET)
#undef GET
        fprintf(stderr,"NieR per-pixel shading: active, mode %d.\n",level);
#ifdef NIER_BENCH
        setup(gpu,p,*out);
#endif
    }
    return r;
}
#define MATCH(name) if (!strcmp(s,"vk" #name)) return (PFN_vkVoidFunction)name;
PFN_vkVoidFunction VKAPI_CALL GetDeviceProcAddr(VkDevice d, const char *s) {
    MATCH(GetDeviceProcAddr)
    auto real = next_d(d,s);
    if (!real) return nullptr;
    if (active && d == device) { HOOKS(MATCH) }
    return real;
}
PFN_vkVoidFunction VKAPI_CALL GetInstanceProcAddr(VkInstance i, const char *s) {
    MATCH(GetInstanceProcAddr) MATCH(GetDeviceProcAddr) MATCH(CreateInstance) MATCH(CreateDevice)
    if (!next_i || !i) return nullptr;
    auto real = next_i(i,s);
    if (!real) return nullptr;
    if (active) { HOOKS(MATCH) }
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
