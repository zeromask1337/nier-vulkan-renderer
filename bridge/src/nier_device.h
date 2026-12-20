#pragma once

namespace nier_compat {
  template<typename Properties>
  constexpr bool supported(const Properties& p, bool preservesFloat) noexcept {
    return p.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU &&
           p.apiVersion >= VK_API_VERSION_1_2 &&
           p.limits.maxUniformBufferRange >= 65536 && preservesFloat;
  }

  template<typename DeviceInfo>
  inline bool supported(const DeviceInfo& device) noexcept {
    return supported(device.core.properties, device.vk12.shaderSignedZeroInfNanPreserveFloat32);
  }
}
