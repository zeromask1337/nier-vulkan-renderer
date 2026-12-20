// Run outside the game, before selecting a launch path or editing a menu.
// Build with g++ -std=c++17 -O2 check-gpu.cpp -l:libvulkan.so.1 -o check-gpu
#include <vulkan/vulkan.h>
#include <cstdio>
#include "../bridge/src/nier_device.h"

int main() {
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.apiVersion = VK_API_VERSION_1_3;
    app.pApplicationName = "NVR device check";
    VkInstanceCreateInfo ci{};
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    VkInstance instance{};
    if (vkCreateInstance(&ci, nullptr, &instance) != VK_SUCCESS) {
        std::fprintf(stderr, "NVR could not start a Vulkan 1.3 instance.\n");
        return 2;
    }
    VkPhysicalDevice list[32]{};
    uint32_t count = 32, adapters = 0;
    bool accepted = false;
    if (vkEnumeratePhysicalDevices(instance, &count, list) == VK_SUCCESS) {
        for (uint32_t i=0; i<count; ++i) {
            VkPhysicalDeviceProperties p{};
            vkGetPhysicalDeviceProperties(list[i], &p);
            if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) continue;
            ++adapters;
            std::fprintf(stderr, "NVR GPU %s [%04x:%04x], raw driver 0x%08x\n",
                         p.deviceName, p.vendorID, p.deviceID, p.driverVersion);
            if (p.apiVersion < VK_API_VERSION_1_3) continue;
            VkPhysicalDeviceVulkan12Properties fp{};
            fp.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES;
            VkPhysicalDeviceProperties2 props{};
            props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
            props.pNext = &fp;
            vkGetPhysicalDeviceProperties2(list[i], &props);
            if (!nier_compat::supported(props.properties, fp.shaderSignedZeroInfNanPreserveFloat32))
                continue;

            VkPhysicalDeviceVulkan12Features vk12{};
            vk12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
            VkPhysicalDeviceFeatures2 features{};
            features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
            features.pNext = &vk12;
            vkGetPhysicalDeviceFeatures2(list[i], &features);
            if (vk12.vulkanMemoryModelDeviceScope &&
                features.features.shaderStorageImageExtendedFormats &&
                features.features.shaderStorageImageWriteWithoutFormat)
                accepted = true;
        }
    }
    vkDestroyInstance(instance,nullptr);
    if (accepted) return 0;
    std::fprintf(stderr, "NVR Full requires at least one hardware GPU with Vulkan 1.3 or newer, "
                         "maxUniformBufferRange >= 65536, shaderSignedZeroInfNanPreserveFloat32, "
                         "vulkanMemoryModelDeviceScope, shaderStorageImageExtendedFormats, "
                         "and shaderStorageImageWriteWithoutFormat.\n");
    return adapters ? 1 : 2;
}
