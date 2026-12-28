// CPU reference for the fixed 2:1 grid and premultiplied edge reconstruction.
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdio>

static void checkAxis(int size) {
    for (int p = 0; p < size; ++p) {
        const int c = p | 1;
        const int n = std::clamp(c + (p & 1) * 4 - 2, 1, size - 1);
        const auto limit = [size](int i) { return std::clamp(i, 0, size / 2 - 1); };
        // Independently derive the two taps of the normalized linear sampler.
        const double x = (p + 0.5) * 0.5 - 0.5;
        const int lo = static_cast<int>(std::floor(x));
        const double f = x - lo;
        assert(c == 2 * limit(f < 0.5 ? lo : lo + 1) + 1);
        assert(n == 2 * limit(f < 0.5 ? lo + 1 : lo) + 1);
        assert(std::min(f, 1.0 - f) == 0.25);
        assert(c / 2 == p / 2 && n >= 1 && n < size && (n & 1));
    }
}

using Four = std::array<float, 4>; // owner, horizontal, vertical, diagonal
static Four weights(float guide, Four depth) {
    const float tolerance = std::max(1e-6f, std::abs(guide) / 64);
    auto match = [&](int i) { return std::abs(depth[i] - guide) <= tolerance; };
    if (match(0) && match(1) && match(2) && match(3)) return {9.f/16, 3.f/16, 3.f/16, 1.f/16};
    if (match(0) && match(1)) return {.75f, .25f, 0, 0};
    if (match(0) && match(2)) return {.75f, 0, .25f, 0};
    if (match(2) && match(3)) return {0, 0, .75f, .25f};
    if (match(1) && match(3)) return {0, .75f, 0, .25f};
    int nearest = -1;
    for (int i = 0; i < 4; ++i)
        if (depth[i] <= guide + tolerance &&
            (nearest < 0 || std::abs(depth[i] - guide) < std::abs(depth[nearest] - guide)))
            nearest = i;
    Four w{};
    if (nearest >= 0) w[nearest] = 1;
    return w;
}

int main() {
    checkAxis(2560);
    checkAxis(1440);
    constexpr float front = .001f, back = .05f;
    // Every possible foreground silhouette, including a one-pixel occluder
    // absent from all four source texels.
    for (unsigned mask = 0; mask < 16; ++mask) {
        Four z{};
        for (int i = 0; i < 4; ++i) z[i] = mask & (1u << i) ? front : back;
        const auto w = weights(front, z);
        float total = 0;
        for (int i = 0; i < 4; ++i) {
            if (z[i] == back) assert(w[i] == 0);
            total += w[i];
        }
        assert(total == (mask ? 1.f : 0.f));
    }
    assert((weights(.5f, {.5f, .501f, .502f, .503f}) == Four{9.f/16, 3.f/16, 3.f/16, 1.f/16}));
    assert((weights(front, {back, front, back, front}) == Four{0, .75f, 0, .25f}));
    assert((weights(front, {back, back, front, front}) == Four{0, 0, .75f, .25f}));
    assert((weights(.5f, {.2f, .3f, .4f, .35f}) == Four{0, 0, 1, 0}));
    // Two source-over particles accumulated into transparent RGBA. A single
    // composite must have the same HDR value as direct ordered blending.
    const auto over = [](float src, float alpha, float dst) { return src + (1 - alpha) * dst; };
    const float color = over(4.f * .25f, .25f, 2.f * .5f);
    const float alpha = over(.25f, .25f, .5f);
    assert(over(color, alpha, .5f) == over(4.f * .25f, .25f, over(2.f * .5f, .5f, .5f)));
    std::puts("PASS half particle grid, depth edges and premultiplied HDR composite");
}
