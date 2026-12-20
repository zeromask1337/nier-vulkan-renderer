#pragma once
#include <cstdint>

// Keep the render passes and the DXVK scene scheduler on the same tested
// device and raw driver version. A different Vulkan adapter in this process
// must make its own decision. No environment override widens this check.
namespace nier_compat {
  constexpr std::uint32_t nvidia = 0x10de;
  constexpr std::uint32_t gm200 = 0x17c8;
  constexpr std::uint32_t driver = (580u << 22) | (196u << 14) | (11u << 6);

  template<typename Properties>
  constexpr bool supported(const Properties& p, bool preservesFloat) noexcept {
    return p.vendorID == nvidia && p.deviceID == gm200 &&
           p.driverVersion == driver && p.apiVersion >= VK_API_VERSION_1_2 &&
           p.limits.maxUniformBufferRange >= 65536 && preservesFloat;
  }

  template<typename DeviceInfo>
  inline bool supported(const DeviceInfo& device) noexcept {
    return supported(device.core.properties, device.vk12.shaderSignedZeroInfNanPreserveFloat32);
  }
}
