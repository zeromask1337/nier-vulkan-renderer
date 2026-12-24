// Compile the patched GLSL arithmetic as FP32 against an instrumented fetch.
#include <array>
#include <bit>
#include <cassert>
#include <cstdint>
#include <cstdio>

int c_samples = 8, c_distance, c_mode = 2, s_image, gl_Layer;
struct ivec3 { ivec3(int, int) {} };
struct vec4 { float x, y, z, w; } o_color;
struct { int xy; } gl_FragCoord{};
struct { int offset; } u_info{};
std::array<float, 8> depth;
unsigned reads;
vec4 texelFetch(int, ivec3, int sample) {
    assert(unsigned(sample) == reads && reads < 8);
    return {depth[reads++], 0, 0, 1};
}
vec4 resolve_color(ivec3, int, int) { return {-1, 0, 0, 1}; }
#define precise
#include "dr.inc"

static float run(int encoder, unsigned count) {
    reads = 0;
    c_distance = encoder;
    shaderMain();
    assert(reads == count && o_color.y == 0 && o_color.z == 0 && o_color.w == 1);
    return o_color.x;
}
static float oracle(float q) {
    if (q == 1.f) return 1.f;
    float eye = 0.10000099986791611f / (1.0000100135803223f - q);
    return (eye - .1f) * (1.f / 9999.9f);
}
static uint32_t bits(float z) { return std::bit_cast<uint32_t>(z); }

int main() {
    unsigned rounded = 0;
    for (unsigned i = 0; i != 1u << 24; ++i) {
        float q = float(i) / 16777215.f;
        depth.fill(q);
        const float d = oracle(q);
        float sum = 0;
        for (int j = 0; j < 8; ++j) sum += d;
        const auto ref = bits(sum * .125f);
        rounded += bits(d) != ref;
        assert(bits(run(2, 8)) == ref && bits(run(4, 1)) == ref && bits(run(8, 2)) == ref);
    }
    assert(run(4, 1) == 1.f && run(8, 2) == 1.f && run(2, 8) == 1.f);
    for (unsigned i = 0; i < 65536; ++i) {
        float q = float(i) / 65535.f;
        depth = {q, 1.f, 0.f, 1.f, q, 0.f, 1.f, 0.f};
        float sum = 0.f;
        for (float v : depth) sum += oracle(v);
        assert(bits(run(2, 8)) == bits(.125f * sum));
        assert(bits(run(8, 2)) == bits(.5f * (oracle(q) + 1.f)));
        depth.fill(q);
        assert(bits(run(4, 1)) == bits(run(2, 8)));
    }
    c_samples = 4;
    for (int mode : {2, 4, 8}) assert(run(mode, 0) == -1.f);
    c_samples = 8;
    assert(run(0, 0) == -1.f);
    std::printf("PASS 16777216 uniform D24 values, zero bit differences, %u raw rounding differences, "
                "exact far sentinel, 65536 edge cases and 8/1/2 ordered reads\n", rounded);
}
