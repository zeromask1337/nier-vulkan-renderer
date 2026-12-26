#pragma once

#include "nier_msaa.h"

#include <atomic>
#include <cstdint>
#include <string_view>
#include <vulkan/vulkan_core.h>

namespace dxvk::nier_graph {
  inline uint32_t mode(std::string_view s) {
    return s.empty() || s == "2" ? 2u : s == "1" ? 1u : 0u;
  }

  inline std::atomic<uint64_t> joinRelHeld{0}, joinRelJoined{0}, joinRelDrained{0};

  inline bool candidate(VkFormat format, uint32_t samples, VkExtent3D size,
      VkImageAspectFlags clear, VkImageAspectFlags discard, bool opt4 = false) {
    if (discard || !clear || size.depth != 1) return false;
    if (size.width == 2048 && size.height == 2048 && samples == 1)
      return (format == VK_FORMAT_D32_SFLOAT && clear == VK_IMAGE_ASPECT_DEPTH_BIT) ||
             (format == VK_FORMAT_R32_SFLOAT && clear == VK_IMAGE_ASPECT_COLOR_BIT);
    if (size.width != 2560 || size.height != 1440) return false;
    if (format == VK_FORMAT_B10G11R11_UFLOAT_PACK32)
      return (samples == 1 || nier_msaa::admitted(samples, opt4)) && clear == VK_IMAGE_ASPECT_COLOR_BIT;
    return nier_msaa::admitted(samples, opt4) && format == VK_FORMAT_D24_UNORM_S8_UINT &&
      !(clear & ~(VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT));
  }

  enum class Action { Keep, Fold, Materialize };
  inline Action firstUse(bool unchanged, bool hazard, bool overlap,
      bool exact, bool full, bool writable) {
    if (!unchanged || hazard) return Action::Materialize;
    if (!overlap) return Action::Keep;
    return exact && full && writable ? Action::Fold : Action::Materialize;
  }

  inline bool black(const VkClearColorValue& v) {
    return !v.uint32[0] && !v.uint32[1] && !v.uint32[2];
  }
}
