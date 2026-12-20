#include <vulkan/vulkan.h>
#include "../bridge/src/nier_device.h"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>

struct Adapter {
    VkPhysicalDeviceProperties2 core{};
    VkPhysicalDeviceVulkan12Properties vk12{};
};
static unsigned cases = 0;
static void check(const Adapter& a, bool expect) {
    ++cases;
    if (nier_compat::supported(a) != expect ||
        nier_compat::supported(a.core.properties,a.vk12.shaderSignedZeroInfNanPreserveFloat32) != expect) {
        std::fprintf(stderr, "Device guard failed on case %u\n",cases);
        std::abort();
    }
}

int main() {
    Adapter reference;
    auto& p = reference.core.properties;
    p.deviceType = VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
    p.apiVersion = VK_API_VERSION_1_2;
    p.deviceID = 0x17c8;
    p.vendorID = 0x10de;
    p.limits.maxUniformBufferRange = 65536;
    p.driverVersion = (580u<<22) | (196u<<14) | (11u<<6);
    reference.vk12.shaderSignedZeroInfNanPreserveFloat32 = VK_TRUE;
    check({}, false);
    check(reference, true);
    for (auto vendor : {0x10deu, 0x1002u, 0x8086u}) {
        auto gpu = reference;
        gpu.core.properties.vendorID = vendor;
        gpu.core.properties.deviceID = 0x744cu;
        gpu.core.properties.driverVersion = 0x01020304u;
        check(gpu, true);
    }
    {
        auto cpu = reference;
        cpu.core.properties.deviceType = VK_PHYSICAL_DEVICE_TYPE_CPU;
        check(cpu, false);
        cpu.core.properties.deviceType = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
        check(cpu, true);
    }
    auto other = reference;
    other.core.properties.apiVersion = VK_API_VERSION_1_2 - 1;
    check(other, false);
    other.core.properties.apiVersion = VK_API_VERSION_1_3;
    check(other, true);
    other.core.properties.limits.maxUniformBufferRange = 65535;
    check(other, false);
    other.core.properties.limits.maxUniformBufferRange = 131072;
    check(other, true);
    other.vk12.shaderSignedZeroInfNanPreserveFloat32 = VK_FALSE;
    check(other, false);
    std::printf("PASS renderer and bridge agree on %u device cases\n",cases);
}
