// Simulate the quad exchanges with unique depth texel addresses. Matching
// addresses in the same order preserve the reference edge filter for every
// possible depth image, including ties and one-pixel foreground silhouettes.
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>

namespace {
constexpr int w = 2560, h = 1440;
using Quad = std::array<uint32_t, 4>;

uint32_t site(int x, int y) {
    assert(x >= 0 && x < w && y >= 0 && y < h);
    return uint32_t(x) | (uint32_t(y) << 16);
}

Quad original(int x, int y) {
    int cx = x | 1, cy = y | 1;
    int nx = std::clamp(cx + (x & 1) * 4 - 2, 1, w - 1);
    int ny = std::clamp(cy + (y & 1) * 4 - 2, 1, h - 1);
    return {site(cx,cy), site(nx,cy), site(cx,ny), site(nx,ny)};
}

void check(int left, int top) {
    Quad guide{}, side{}, diagonal{};
    std::array<bool, 4> readX{};
    for (int i = 0; i < 4; ++i) {
        int x = left + (i & 1), y = top + (i >> 1);
        int nx = std::clamp(x + (x & 1) * 3 - 1, 1, w - 1);
        int ny = std::clamp(y + (y & 1) * 3 - 1, 1, h - 1);
        guide[i] = site(x,y);
        readX[i] = ((x ^ y) & 1) == 0;
        side[i] = readX[i] ? site(nx,y | 1) : site(x | 1,ny);
        diagonal[i] = site(nx,ny);
    }
    for (int i = 0; i < 4; ++i) {
        const Quad direct = original(left + (i & 1), top + (i >> 1));
        Quad z{guide[3], readX[i] ? side[i] : side[i ^ 2],
               readX[i] ? side[i ^ 1] : side[i], diagonal[i]};
        bool share = guide[3] == (guide[i] | 0x00010001u);
        assert(share == (((left | top) & 1) == 0));
        if (!share) std::copy_n(direct.begin(), 3, z.begin());
        assert(z == direct);
    }
}
}

int main() {
    // Interior and clamped neighbors, with all four possible quad origins.
    for (int x = 0; x + 1 < w; ++x)
        for (int y : {0, 1, 718, 719, h - 3, h - 2}) check(x,y);
    for (int y = 0; y + 1 < h; ++y)
        for (int x : {0, 1, 1278, 1279, w - 3, w - 2}) check(x,y);
    for (unsigned m = 0; m < 16; ++m) {
        Quad occupied{}, row{};
        for (int i = 0; i < 4; ++i) occupied[i] = (m >> i) & 1;
        for (int i = 0; i < 4; ++i) row[i] = occupied[i] | occupied[i ^ 1];
        for (int i = 0; i < 4; ++i) {
            const bool fetch = row[i] | row[i ^ 2];
            assert(fetch == (m != 0));
            assert((fetch && occupied[i]) == bool((m >> i) & 1));
        }
    }
    std::puts("PASS quad particle depth sites, fallback and sparse masks");
}
