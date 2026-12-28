#pragma once
#include <cstdlib>
#include <cstring>
#include <vulkan/vulkan.h>

namespace nvr::particle_half {

inline constexpr unsigned tileSide=16;
inline constexpr unsigned tileCount=(2560/tileSide)*(1440/tileSide);
static_assert(2560%tileSide==0 && 1440%tileSide==0);

inline bool wantsTiles() noexcept {
    const char* mode=std::getenv("NIER_PARTICLE_COMPOSITE");
    return mode && (!std::strcmp(mode,"tiles") || !std::strcmp(mode,"both"));
}
inline bool wantsQuad() noexcept {
    const char* mode=std::getenv("NIER_PARTICLE_COMPOSITE");
    return mode && (!std::strcmp(mode,"quad") || !std::strcmp(mode,"both"));
}

struct Composite {
    bool tiles{},quad{};
    unsigned vertices() const noexcept {return tiles?tileCount:3;}
    VkPipelineStageFlags2 reads() const noexcept {
        return VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | (tiles?VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT:0);
    }
};

// The device must already support geometry shaders. A tile may neither
// overlap its neighbour nor leave a crack. On the standard eight-sample
// grid the nearest sample is 1/16 pixel from an integer boundary. Reserve
// up to 1/32 pixel for rasterizer snapping, plus viewport arithmetic error.
inline bool tileLimits(const VkPhysicalDeviceLimits& l) noexcept {
    return l.standardSampleLocations==VK_TRUE && l.subPixelPrecisionBits>=5 &&
        l.subTexelPrecisionBits>=4;
}

} // namespace nvr::particle_half
