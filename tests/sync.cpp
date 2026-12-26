#include "nier_sync.h"
#include "nier_graph.h"
#include "nier_transform_cache.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <string>

using namespace dxvk::nvr_sync;
using namespace dxvk::nier;

static void masks() {
    // DXVK returns an empty string for both absent and empty variables.
    assert(layoutMask({}) == 63 && layoutMask("") == 63 && layoutMask("0") == 0);
    for (unsigned mask = 0; mask <= 63; ++mask) {
        assert(layoutMask(std::to_string(mask)) == mask);
        for (unsigned bit : {0, 1, 2, 4, 8, 32}) {
            bool delay = bit <= 8 && (mask & 16) && (mask & bit);
            assert(delayRestore(mask, bit) == delay);
        }
    }
    for (auto bad : {"64", "127", "256", "99999999999999999999", "abc", "1x",
                     " 1", "1 ", "+1", "-1", "1.0", "0x20"})
        assert(layoutMask(bad) == 0);
    assert(layoutMask(std::string_view("1\0x", 3)) == 0);
}

struct Info {
    VkImageType type = VK_IMAGE_TYPE_2D;
    VkImageTiling tiling = VK_IMAGE_TILING_OPTIMAL;
    VkExtent3D extent{2560, 1440, 1};
    unsigned mipLevels = 1, numLayers = 1;
    bool shared = false, transient = false;
    VkImageLayout layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkImageCreateFlags flags = 0;
    VkImageUsageFlags usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VkFormat format = VK_FORMAT_R32_SFLOAT;
    VkSampleCountFlagBits sampleCount = VK_SAMPLE_COUNT_1_BIT;
};

static void checkTarget(const Info& good, unsigned bit) {
    assert(targetBit(good) == bit);
    auto reject = [&](auto field, auto value) {
        auto bad = good;
        bad.*field = value;
        assert(!targetBit(bad));
    };
    reject(&Info::type, VK_IMAGE_TYPE_3D);
    reject(&Info::tiling, VK_IMAGE_TILING_LINEAR);
    reject(&Info::extent, VkExtent3D{good.extent.width, good.extent.height, 2});
    reject(&Info::mipLevels, 2);
    reject(&Info::numLayers, 2);
    reject(&Info::shared, true);
    reject(&Info::transient, true);
    reject(&Info::layout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    reject(&Info::layout, VK_IMAGE_LAYOUT_SHARED_PRESENT_KHR);
    reject(&Info::sampleCount, VK_SAMPLE_COUNT_4_BIT);
    reject(&Info::format, VK_FORMAT_B8G8R8A8_UNORM);
    reject(&Info::usage, VK_IMAGE_USAGE_SAMPLED_BIT);
    reject(&Info::usage, good.usage == VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
        ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    for (auto flag : {VK_IMAGE_CREATE_ALIAS_BIT, VK_IMAGE_CREATE_SPARSE_BINDING_BIT,
                      VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT, VK_IMAGE_CREATE_SPARSE_ALIASED_BIT,
                      VK_IMAGE_CREATE_PROTECTED_BIT, VK_IMAGE_CREATE_DISJOINT_BIT})
        reject(&Info::flags, flag);
    for (auto usage : {VK_IMAGE_USAGE_STORAGE_BIT, VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
                       VK_IMAGE_USAGE_ATTACHMENT_FEEDBACK_LOOP_BIT_EXT, VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT})
        reject(&Info::usage, good.usage | usage);
}

static void targets() {
    for (auto format : {VK_FORMAT_R32_SFLOAT, VK_FORMAT_B10G11R11_UFLOAT_PACK32,
                        VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_R8_UNORM,
                        VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT}) {
        Info i;
        i.format = format;
        if (format == VK_FORMAT_D24_UNORM_S8_UINT || format == VK_FORMAT_D32_SFLOAT) {
            i.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
            i.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
        }
        checkTarget(i, 32);
        i.extent.width = 2048;
        assert(targetBit(i) == 32);
        i.extent.height = 2048;
        checkTarget(i, format == VK_FORMAT_R32_SFLOAT || format == VK_FORMAT_D32_SFLOAT ? 8 : 32);
        i.sampleCount = VK_SAMPLE_COUNT_8_BIT;
        switch (format) {
            case VK_FORMAT_D24_UNORM_S8_UINT: checkTarget(i, 1); break;
            case VK_FORMAT_R32_SFLOAT: checkTarget(i, 2); break;
            case VK_FORMAT_B10G11R11_UFLOAT_PACK32: checkTarget(i, 4); break;
            default: assert(!targetBit(i)); break;
        }
    }
}

static void msaa() {
    using namespace dxvk;
    for (auto s : {"", "0", "04", "4 ", " 4", "4x", "2", "8", "invalid"})
        assert(!nier_msaa::requested(s));
    assert(nier_msaa::requested("4") && !nier_msaa::requested(std::string_view("4\0", 2)));
    for (bool enabled : {false, true}) {
        for (auto n : {1u, 2u, 4u, 8u, 16u}) {
            const bool multi = n == 8 || (enabled && n == 4);
            unsigned live = enabled && n == 4 ? 15u : 255u;
            assert(nier_msaa::admitted(n, enabled) == multi);
            assert(nier_msaa::liveMask(n, enabled) == live);
            for (unsigned mask = 0; mask <= 0x1ff; ++mask)
                assert(nier_msaa::covered(n, mask, enabled) == ((mask & live) == live));
            for (unsigned z : {1u, 2u, 4u, 8u})
                assert(nier_msaa::paired(n, z, enabled) == (multi && n == z));
            for (auto f : {VK_FORMAT_R32_SFLOAT, VK_FORMAT_B10G11R11_UFLOAT_PACK32, VK_FORMAT_D24_UNORM_S8_UINT}) {
                Info i;
                i.format = f;
                i.sampleCount = VkSampleCountFlagBits(n);
                bool depth = f == VK_FORMAT_D24_UNORM_S8_UINT;
                unsigned bit = depth ? 1 : f == VK_FORMAT_R32_SFLOAT ? 2 : 4;
                if (depth) i.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
                assert(targetBit(i, enabled) == (multi ? bit : n == 1 ? 32u : 0u));
                unsigned aspect = depth ? 6 : 1;
                assert(nier_graph::candidate(f, n, i.extent, aspect, 0, enabled) ==
                       (depth ? multi : bit == 4 && (n == 1 || multi)));
                assert(!nier_graph::candidate(f, n, i.extent, aspect, aspect, enabled));
                i.extent.width--;
                assert(!nier_graph::candidate(f, n, i.extent, aspect, 0, enabled));
                if (n == 4) assert(!targetBit(i, enabled));
                i.extent = {2048, 2048, 1};
                assert(nier_graph::candidate(f, n, i.extent, aspect, 0, enabled) == (bit == 2 && n == 1));
                i.extent = {2560, 1440, 1};
                i.shared = true;
                assert(!targetBit(i, enabled));
                i.shared = false;
                i.flags = VK_IMAGE_CREATE_ALIAS_BIT;
                assert(!targetBit(i, enabled));
            }
        }
    }
    std::puts("PASS MSAA exact opt-in, 5120 coverage masks, depth pairs, folded clears and layouts");
}

static void barriers() {
    for (bool used : {false, true}) {
        assert(orderedAcquire(true, false, used));
        assert(orderedAcquire(false, true, used) == !used);
        assert(!orderedAcquire(false, false, used));
    }
    constexpr auto undef = VK_IMAGE_LAYOUT_UNDEFINED;
    constexpr auto color = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    constexpr auto depth = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    constexpr auto read = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    constexpr auto ds = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    constexpr VkImageSubresourceRange full{ds, 0, 1, 0, 1};
    constexpr VkImageSubresourceRange rgb{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    // An Exec discard can see the layout from a first-use InitBarriers acquire.
    auto initial = discardSource(read, color, rgb, rgb.aspectMask, orderedAcquire(false, true, false));
    assert(initial == read && needTransition(initial, color, false));
    auto next = discardSource(color, color, rgb, rgb.aspectMask, orderedAcquire(true, false, true));
    assert(next == color && needTransition(next, color, true) && !needTransition(next, color, false));
    for (auto src : {depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
                     VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL})
        assert(discardSource(src, depth, full, ds, true) == src);
    for (auto src : {undef, VK_IMAGE_LAYOUT_MAX_ENUM, VK_IMAGE_LAYOUT_PREINITIALIZED,
                     VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_SHARED_PRESENT_KHR})
        assert(discardSource(src, depth, full, ds, true) == undef);
    assert(discardSource(depth, depth, full, ds, false) == undef);
    assert(discardSource(read, read, rgb, rgb.aspectMask, true) == undef);
    for (auto partial : {VkImageSubresourceRange{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1},
                         VkImageSubresourceRange{ds, 1, 1, 0, 1}, VkImageSubresourceRange{ds, 0, 2, 0, 1},
                         VkImageSubresourceRange{ds, 0, 1, 1, 1}, VkImageSubresourceRange{ds, 0, 1, 0, 2}})
        assert(discardSource(depth, depth, partial, ds, true) == undef);
}

constexpr Matrix identity = {{{1,0,0,0}, {0,1,0,0}, {0,0,1,0}, {0,0,0,1}}};

static void transforms() {
    const auto saved = _mm_getcsr();
    _mm_setcsr(0x1f80);
    TransformCache cache;
    Transform view;
    assert(view.set(identity));
    assert(!cache.key(false) && !cache.key(true));
    cache.renew(false);
    cache.renew(true);
    auto camera = cache.key(false), shadow = cache.key(true);
    assert(camera && shadow && camera != shadow);
    _mm_setcsr(0x1f81); assert(camera == cache.key(false)); // Sticky status
    _mm_setcsr(0x3f80); assert(camera != cache.key(false)); // Rounding
    _mm_setcsr(0x9f80); assert(camera != cache.key(false)); // Flush to zero
    _mm_setcsr(0x1fc0); assert(camera != cache.key(false)); // Denormals are zero
    _mm_setcsr(0x1f00); assert(!cache.key(true));           // Unmasked invalid operation
    _mm_setcsr(0x1f80);

    unsigned comparisons = 0;
    auto check = [&](uint64_t token, uint64_t cookie, unsigned instance, const Matrix& model, bool wantHit) {
        Transform scratch, world;
        bool hit = false;
        const auto* cached = cache.get(view, token, cookie, instance, model, scratch, &hit);
        assert(hit == wantHit);
        if (!world.set(model)) {
            assert(!cached);
            return;
        }
        const auto expected = view.compose(world);
        assert(cached && !std::memcmp(cached, &expected, sizeof(expected)));
        assert(token || cached == &scratch);
        ++comparisons;
    };
    check(camera, 1, 0, identity, false);
    check(camera, 1, 0, identity, true);
    check(0, 1, 0, identity, false);
    Matrix model = identity;
    model.row[2][1] = -0.0f;
    check(camera, 1, 0, model, false);
    check(camera, 1, 0, model, true);
    check(camera, 33, 0, identity, false); // Colliding cookie evicts the old model.
    check(camera, 1, 0, model, false);
    check(shadow, 1, 0, model, false);
    check(shadow, 1, 0, model, true);
    for (float f : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 1.1e6f}) {
        auto invalid = model;
        invalid.row[2][1] = f;
        check(shadow, 1, 0, invalid, false);
    }
    check(shadow, 1, 0, model, true);
    Matrix moved = identity;
    moved.row[1][3] = 4;
    assert(view.set(moved));
    cache.renew(true);
    assert(cache.key(false) == camera && cache.key(true) != shadow);
    check(cache.key(true), 1, 0, model, false);
    check(cache.key(true), 1, 0, model, true);
    cache.generation[0] = UINT32_MAX;
    cache.renew(false);
    assert(cache.key(false) == camera);
    for (const auto& slot : cache.slots) assert(!slot.key);

    std::mt19937 gen(524220);
    std::uniform_real_distribution<float> val(-200.0f, 200.0f);
    for (unsigned i = 0; i < 10000; ++i) {
        Matrix projection;
        for (auto& row : projection.row) for (auto& x : row) x = val(gen);
        assert(view.set(projection));
        cache.renew(i & 1);
        const auto key = cache.key(i & 1);
        const auto cookie = gen(), instance = gen() % 16;
        const float angle = val(gen), c = std::cos(angle), s = std::sin(angle);
        model = {{{c,-s,0,val(gen)}, {s,c,0,val(gen)}, {0,0,1,val(gen)}, {0,0,0,1}}};
        check(key, cookie, instance, model, false);
        check(key, cookie, instance, model, true);
        model.row[0][3] = std::nextafter(model.row[0][3], 1000.0f);
        check(key, cookie, instance, model, false);
        check(key, cookie, instance, model, true);
        check(0, cookie, instance, model, false);
    }
    _mm_setcsr(saved);
    std::printf("PASS %u bitwise transform comparisons, eviction, camera changes, signed zero, NaN and MXCSR\n",
                comparisons);
}

static void lastLeaf() {
    Transform view;
    assert(view.set(identity));
    Mesh::Bvh tree;
    tree.nodes.resize(3);
    tree.nodes[0].children = 1;
    for (float left : {-3.f, 0.f}) for (float right : {3.f, 0.f}) {
        tree.nodes[1].box = {{left, 0, .5f}, {left, 0, .5f}};
        tree.nodes[2].box = {{right, 0, .5f}, {right, 0, .5f}};
        for (bool z : {false, true}) {
            assert(tree.outside(view, z) == (left != 0 && right != 0));
            assert(tree.outside(view, z, true) == tree.outside(view, z));
        }
    }
}

int main() {
    masks();
    targets();
    msaa();
    barriers();
    std::puts("PASS layout masks 0..63, target exclusions, delayed restores and ordered discards");
    transforms();
    lastLeaf();
    std::puts("PASS BVH last-leaf visibility with depth clipping on and off");
}
