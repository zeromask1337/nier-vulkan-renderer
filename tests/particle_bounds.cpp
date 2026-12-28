#include "particle_bounds.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <cmath>

using namespace nvr::particle_half;

static void controls() {
    unsetenv("NIER_PARTICLE_COMPOSITE");
    assert(!wantsTiles());
    for(auto mode:{"","off","Tiles","tile","both ","1","fast"}){
        setenv("NIER_PARTICLE_COMPOSITE",mode,1);
        assert(!wantsTiles());
    }
    for(auto mode:{"tiles","both"}){
        setenv("NIER_PARTICLE_COMPOSITE",mode,1);
        assert(wantsTiles());
        assert(wantsQuad()==(std::strcmp(mode,"both")==0));
    }
    setenv("NIER_PARTICLE_COMPOSITE","quad",1);
    assert(!wantsTiles() && wantsQuad());
    setenv("NIER_PARTICLE_COMPOSITE","full",1);
    assert(!wantsTiles() && !wantsQuad());
    unsetenv("NIER_PARTICLE_COMPOSITE");

    VkPhysicalDeviceLimits limits{};
    assert(!tileLimits(limits));
    limits.subPixelPrecisionBits=5;
    limits.subTexelPrecisionBits=4;
    limits.standardSampleLocations=VK_TRUE;
    assert(tileLimits(limits));
    auto l=limits;
    l.standardSampleLocations=VK_FALSE;assert(!tileLimits(l));
    l=limits;l.subPixelPrecisionBits=4;assert(!tileLimits(l));
    l=limits;l.subTexelPrecisionBits=3;assert(!tileLimits(l));
}

// Check every tile boundary. Even with viewport snapping, no
// edge can cross the nearest standard MSAA sample on either side.
static void raster(int extent,bool flip,int side) {
    for(int edge=0;edge<=extent;edge+=side){
        const float h=float(edge/2);
        const float k=flip?-1.f:1.f;
        const float halfSize=float(extent)/2;
        for(float ndc:{h*(2*k/halfSize)-k,std::fma(h,2*k/halfSize,-k)}){
            float screen=std::fma(ndc,k*halfSize,halfSize);
            assert(std::abs(screen-edge)+1.f/32<1.f/16);
        }
    }
}

// A 16-pixel output span touches eight half-grid centres and one extra
// texel on either side. Each gather addresses (boundary - 1, boundary)
// with CLAMP_TO_EDGE. Verify all centres, including the screen perimeter.
static int gatherFirst(int boundary,int extent) {
    const float uv=float(boundary)*(1.f/float(extent));
    float x=uv*float(extent)-0.5f;
    assert(std::floor(x-1.f/16)==boundary-1 && std::floor(x+1.f/16)==boundary-1);
    return int(std::floor(x));
}

static int texel(int pos,int extent) {
    return std::clamp(pos,0,extent-1);
}

static void coverage() {
    static_assert(tileSide==16 && tileCount==14400);
    for(unsigned vertex=0;vertex<tileCount;++vertex){
        int x=int(vertex%160)*8,y=int(vertex/160)*8;
        // One bit per possible isolated nonzero half texel in the tile
        // including the four corner halos. Rows use offsets from (x-1,y-1).
        std::array<unsigned,10> seen{},needed{};
        for(int j=0;j<=8;j+=2){
            int top=gatherFirst(y+j,720);
            for(int i=0;i<=8;i+=2){
                int left=gatherFirst(x+i,1280);
                for(int k=0;k<4;++k){
                    int u=texel(left+(k&1),1280), v=texel(top+k/2,720);
                    seen[v-y+1]|=1u<<(u-x+1);
                }
            }
        }
        // Independent, normalized linear sampling reference for every
        // output pixel. The edge filter can select any one of these taps.
        for(int py=2*y;py<2*y+16;++py){
            int top=int(std::floor((py+0.5)*720/1440-0.5));
            for(int px=2*x;px<2*x+16;++px){
                int left=int(std::floor((px+0.5)*1280/2560-0.5));
                for(int k=0;k<4;++k){
                    int u=texel(left+(k&1),1280), v=texel(top+k/2,720);
                    needed[v-y+1]|=1u<<(u-x+1);
                }
            }
        }
        assert(seen==needed);
    }
}

int main() {
    controls();
    raster(2560,false,tileSide);
    raster(1440,true,tileSide);
    coverage();
    std::puts("PASS particle tile limits, 14400 cell footprints and 8x sample edges");
}
