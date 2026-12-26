#pragma once
#include <cstdlib>
#include <cstring>
#include <vulkan/vulkan.h>

namespace nvr {
// The switch only widens former 8x admissions on an actual native 4x
// pipeline. It does not choose a menu mode or change the raster count.
inline bool requested4x() {
    const char* s=std::getenv("NIER_MSAA");
    const char* fsr=std::getenv("NIER_FSR");
    return s && !std::strcmp(s,"4") && (!fsr || !std::strcmp(fsr,"off"));
}
inline bool nativeMsaa(VkSampleCountFlagBits samples,bool opt4) {
    return samples==VK_SAMPLE_COUNT_8_BIT || (opt4 && samples==VK_SAMPLE_COUNT_4_BIT);
}
}
