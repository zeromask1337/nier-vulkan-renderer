#pragma once
#include <cstdlib>
#include <cstring>
#include <cstdint>

namespace dxvk::nvr_fsr {
struct Mode {
    uint32_t w,h;
    explicit operator bool() const { return w!=0 && h!=0; }
    bool matches(uint32_t x,uint32_t y) const { return w==x && h==y && w!=0; }
};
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
}
