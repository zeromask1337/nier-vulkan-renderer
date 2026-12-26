#pragma once

#include <cstdint>
#include <string_view>

// The caller owns the environment, device and menu checks. Never infer the
// sample count from the requested option or from another attachment.
namespace dxvk::nier_msaa {
  constexpr bool requested(std::string_view value) {
    return value == "4";
  }

  constexpr bool admitted(uint32_t samples, bool opt4) {
    return samples == 8 || (opt4 && samples == 4);
  }

  constexpr bool paired(uint32_t samples, uint32_t depth, bool opt4) {
    return samples == depth && admitted(samples, opt4);
  }

  constexpr uint32_t liveMask(uint32_t samples, bool opt4) {
    return opt4 && samples == 4 ? 0x0fu : 0xffu;
  }

  constexpr bool covered(uint32_t samples, uint32_t mask, bool opt4) {
    const auto live = liveMask(samples, opt4);
    return (mask & live) == live;
  }
}
