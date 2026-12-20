#pragma once
#include <cstdlib>
#include <cstring>
#include <cstdint>

namespace dxvk::nvr_fsr {
struct Mode {
    uint32_t w,h;
    explicit operator bool() const { return w!=0 && h!=0; }
    bool matches(uint32_t x,uint32_t y) const { return w==x && h==y && w!=0; }
    // The title also creates 1440p UI images and a 2048-square atlas.
    // The earlier renderer handled native images, including MSAA. Only add
    // the selected single-sample scene grid. All other draw checks still apply.
    template<typename Info>
    bool scene(const Info& i,bool extend) const {
        return (i.extent.width==2560 && i.extent.height==1440) ||
               (extend && i.sampleCount==1 && matches(i.extent.width,i.extent.height));
    }
};
inline bool enabled(const char* key) {
    const char* value=std::getenv(key);
    return !value || !std::strcmp(value,"1");
}
inline Mode select() {
    const char* app=std::getenv("SteamAppId");
    const char* value=std::getenv("NIER_FSR");
    const char* scene=std::getenv("NIER_SCENE");
    if(scene && !std::strcmp(scene,"1") && app && !std::strcmp(app,"524220") && value) {
        if(!std::strcmp(value,"quality"))return {1712,960};
        if(!std::strcmp(value,"balanced"))return {1504,848};
        if(!std::strcmp(value,"performance"))return {1280,720};
    }
    return {};
}
inline const Mode mode=select();
inline const bool lights=enabled("NIER_FSR_LIGHTING");
inline const bool seed=enabled("NIER_FSR_DEPTH");
// Fewer submissions can also increase readback stalls on this GPU.
// Keep this independent experiment explicit, including in the FSR profiles.
inline bool batching(const Mode& selected) {
    const char* value=std::getenv("NIER_FSR_BATCH");
    return selected && value && !std::strcmp(value,"1");
}
inline const bool batch=batching(mode);

// Use the caller's DXVK enum and limit so a future renumbering cannot
// silently turn submission hints into synchronization requests.
template<typename Hint>
constexpr bool defer(Hint request, Hint pending, uint64_t cost, uint64_t maxCost,
                     uint32_t frame, uint32_t cameraFrame,
                     uint64_t chunks, uint32_t minimum) {
    return request==Hint::ImplicitWeakHint &&
           (pending==Hint::None || pending==Hint::ImplicitWeakHint) &&
           cost<maxCost && cameraFrame!=~0u &&
           frame-cameraFrame<=1u && chunks<minimum;
}
}
