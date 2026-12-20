#pragma once
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace dxvk::nier {

  // One complete 16x16 RGBA16F mip chain per cube face. No hash collisions
  // or quantization. Padding in the source is not part of the texel data.
  class ProbeCache {
    static constexpr unsigned layers = 768, levels = 5;
    static constexpr unsigned stride = 2728;
    static constexpr unsigned start[] = {0, 2048, 2560, 2688, 2720};
    std::array<std::byte, layers * stride> data;
    std::bitset<layers * levels> known;

  public:
    ProbeCache() noexcept = default;

    bool unchanged(unsigned subresource, const void* src, unsigned pitch) noexcept {
      if (subresource >= known.size())
        return false;
      const unsigned level = subresource % levels;
      const unsigned rows = 16u >> level;
      const unsigned bytes = rows * 8u;
      if (!src || pitch < bytes) {
        forget(subresource);
        return false;
      }
      auto dst = data.data() + (subresource / levels) * stride + start[level];
      auto p = static_cast<const std::byte*>(src);
      bool match = known[subresource];
      if (pitch == bytes) {
        if (match && !std::memcmp(dst, p, bytes * rows))
          return true;
        std::memcpy(dst, p, bytes * rows);
        match = false;
      } else {
        for (unsigned y = 0; y < rows; y++) {
          auto row = p + size_t(y) * pitch;
          match = match && !std::memcmp(dst, row, bytes);
          if (!match)
            std::memcpy(dst, row, bytes);
          dst += bytes;
        }
      }
      known[subresource] = true;
      return match;
    }

    void forget(unsigned subresource) noexcept {
      if (subresource < known.size())
        known[subresource] = false;
    }
  };

}
