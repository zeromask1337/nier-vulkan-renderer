#pragma once

#include "nier_msaa.h"

#include <cstdint>
#include <string_view>
#include <vulkan/vulkan_core.h>

namespace dxvk::nvr_sync {

  constexpr uint32_t MsaaAndAtlas = 1 | 2 | 4 | 8;
  constexpr uint32_t DelayRestore = 16;
  constexpr uint32_t SingleSampleRT = 32;

  inline bool delayRestore(uint32_t mask, uint32_t bit) {
    return (mask & DelayRestore) && (mask & bit & MsaaAndAtlas);
  }

  inline uint32_t layoutMask(std::string_view value) {
    constexpr uint32_t all = MsaaAndAtlas | DelayRestore | SingleSampleRT;
    if (value.empty())
      return all;

    uint32_t result = 0;
    for (char c : value) {
      if (c < '0' || c > '9')
        return 0;
      result = 10 * result + uint32_t(c - '0');
      if (result > all)
        return 0;
    }
    return result;
  }

  template<typename Info>
  uint32_t targetBit(const Info& i, bool opt4 = false) {
    if (i.type != VK_IMAGE_TYPE_2D || i.tiling != VK_IMAGE_TILING_OPTIMAL ||
        i.extent.depth != 1 || i.mipLevels != 1 || i.numLayers != 1 ||
        i.shared || i.transient || i.layout == VK_IMAGE_LAYOUT_PRESENT_SRC_KHR ||
        i.layout == VK_IMAGE_LAYOUT_SHARED_PRESENT_KHR ||
        (i.flags & (VK_IMAGE_CREATE_ALIAS_BIT | VK_IMAGE_CREATE_SPARSE_BINDING_BIT |
                    VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT | VK_IMAGE_CREATE_SPARSE_ALIASED_BIT |
                    VK_IMAGE_CREATE_PROTECTED_BIT | VK_IMAGE_CREATE_DISJOINT_BIT)) ||
        (i.usage & (VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT |
                    VK_IMAGE_USAGE_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT)))
      return 0;

    const bool depth = i.format == VK_FORMAT_D24_UNORM_S8_UINT || i.format == VK_FORMAT_D32_SFLOAT;
    if (!(i.usage & (depth ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)))
      return 0;

    if (nier_msaa::admitted(i.sampleCount, opt4) &&
        (i.sampleCount == VK_SAMPLE_COUNT_8_BIT || (i.extent.width == 2560 && i.extent.height == 1440))) {
      switch (i.format) {
        case VK_FORMAT_D24_UNORM_S8_UINT: return 1;
        case VK_FORMAT_R32_SFLOAT: return 2;
        case VK_FORMAT_B10G11R11_UFLOAT_PACK32: return 4;
        default: break;
      }
    }

    if (i.sampleCount != VK_SAMPLE_COUNT_1_BIT)
      return 0;

    if (i.extent.width == 2048 && i.extent.height == 2048 &&
        (i.format == VK_FORMAT_D32_SFLOAT || i.format == VK_FORMAT_R32_SFLOAT))
      return 8;

    switch (i.format) {
      case VK_FORMAT_R32_SFLOAT:
      case VK_FORMAT_B10G11R11_UFLOAT_PACK32:
      case VK_FORMAT_R8G8B8A8_UNORM:
      case VK_FORMAT_R8G8B8A8_SRGB:
      case VK_FORMAT_R8_UNORM:
      case VK_FORMAT_R16G16B16A16_SFLOAT:
      case VK_FORMAT_D24_UNORM_S8_UINT:
      case VK_FORMAT_D32_SFLOAT:
        return SingleSampleRT;
      default:
        return 0;
    }
  }

  inline bool whole(const VkImageSubresourceRange& r, VkImageAspectFlags aspects) {
    return r.aspectMask == aspects && !r.baseMipLevel && r.levelCount == 1 &&
           !r.baseArrayLayer && r.layerCount == 1;
  }

  inline bool attachmentLayout(VkImageLayout layout) {
    return layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL ||
           layout == VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  }

  inline bool orderedAcquire(bool exec, bool initBarriers, bool alreadyUsed) {
    return exec || (initBarriers && !alreadyUsed);
  }

  inline bool needTransition(VkImageLayout src, VkImageLayout dst, bool reuse) {
    return src != dst || reuse;
  }

  // The authoritative layout is DxvkImage's global layout for a whole
  // one-mip, one-layer image. Never infer it from the view's default.
  inline VkImageLayout discardSource(VkImageLayout tracked, VkImageLayout dst,
      const VkImageSubresourceRange& range, VkImageAspectFlags aspects, bool ordered) {
    if (!ordered || !whole(range, aspects) || !attachmentLayout(dst))
      return VK_IMAGE_LAYOUT_UNDEFINED;

    switch (tracked) {
      case VK_IMAGE_LAYOUT_GENERAL:
      case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
      case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
      case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
      case VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL:
      case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
      case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
        return tracked;
      default: return VK_IMAGE_LAYOUT_UNDEFINED;
    }
  }
}
