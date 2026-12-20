#pragma once
// Shared dispatch setup for the private single-device replay tests.
// Included inside the caller's anonymous namespace, which ends below.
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
