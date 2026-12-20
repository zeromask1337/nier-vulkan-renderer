#include <vulkan/vulkan.h>
#include "../bridge/src/nier_device.h"

#include <cstdio>
#include <cstdlib>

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
    p.apiVersion = VK_API_VERSION_1_2;
    p.deviceID = 0x17c8;
    p.vendorID = 0x10de;
    p.limits.maxUniformBufferRange = 65536;
    p.driverVersion = (580u<<22) | (196u<<14) | (11u<<6);
    reference.vk12.shaderSignedZeroInfNanPreserveFloat32 = VK_TRUE;
    check({}, false);
    check(reference, true);
    for (unsigned i=0; i!=32; ++i) {
        auto wrong = reference;
        wrong.core.properties.vendorID ^= 1u<<i;
        check(wrong, false);
        wrong = reference;
        wrong.core.properties.deviceID ^= 1u<<i;
        check(wrong, false);
        wrong = reference;
        wrong.core.properties.driverVersion ^= 1u<<i;
        check(wrong, false);
        check(reference, true);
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
