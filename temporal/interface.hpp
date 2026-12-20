#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace nvr::ui {
// The title's animated backdrop has a real perspective camera and an
// R32 prepass. Identify its fixed view in world space. Projection changes
// with the aspect ratio, so deliberately leave it out of the comparison.
inline bool titleView(const std::array<float,32>& camera) {
    constexpr float view[12]={
        .882742f,0.f,-.469857f,.852024f,
        .0476229f,.99485f,.0894712f,-7.76983f,
        .467438f,-.101356f,.878196f,-2.46470f
    };
    for (unsigned i=0;i<12;i++)
        if (!(std::abs(camera[i]-view[i])<.0001f)) return false;
    return true;
}

// Clip both endpoints independently. A rounded origin plus a rounded
// length otherwise loses the last pixel of some menu selection boxes.
inline void scaleSpan(int32_t& offset,uint32_t& length,uint32_t input,uint32_t output) {
    const auto left=std::clamp<int64_t>(offset,0,input);
    const auto right=std::clamp<int64_t>(int64_t(offset)+length,0,input);
    offset=int32_t(left*output/input);
    length=right>left ? uint32_t((right*output+input-1)/input-offset) : 0;
}

// Map the scissored span to the whole output. Keep the viewport extent
// signed so the same transform also preserves DXVK's flipped Y axis.
inline void cropViewportAxis(float& origin,float& extent,int32_t offset,uint32_t length,uint32_t output) {
    const double scale=double(output)/length;
    origin=float((double(origin)-offset)*scale);
    extent=float(extent*scale);
}

// Only the very last display copy is eligible. Rounding FSR inputs to
// multiples of 16 can leave tiny borders on an exact 16:9 output. Keep
// actual letterboxing and all intentional UI clipping intact.
inline bool alignmentBorder(int32_t x,int32_t y,uint32_t w,uint32_t h,
                            uint32_t iw,uint32_t ih,uint32_t ow,uint32_t oh) {
    if (ow*9u!=oh*16u || (iw==ow && ih==oh) || x<0 || y<0 ||
        w>iw || h>ih || !w || !h || iw-w>16 || ih-h>16) return false;
    if (std::abs(2*x-int32_t(iw-w))>2 || std::abs(2*y-int32_t(ih-h))>2) return false;
    return std::abs(int64_t(w)*9-int64_t(h)*16)<=16;
}
}
