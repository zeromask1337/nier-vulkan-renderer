// Capture user data exactly once. Exercise unaligned sources, signed zeros,
// non-finite bit patterns, the largest accepted allocation, and both layouts.
#include "../bridge/src/nier_geometry.h"
#include <cassert>
#include <cstdio>
#include <random>
#include <vector>

using dxvk::nier::Mesh;

int main() {
  constexpr uint32_t limit = 32u << 20;
  std::mt19937 rng(524220);
  uint8_t sample[28]{};
  assert(!Mesh::capture(nullptr, 28, false));
  assert(!Mesh::capture(sample, 0, true));
  assert(!Mesh::capture(sample, 27, false));
  assert(!Mesh::capture(sample, 27, true));
  assert(!Mesh::capture(sample, limit + 2, true));
  assert(!Mesh::capture(sample, (limit / 28 + 1) * 28, false));
  for (const uint32_t n : {1u, 3u, 28u, 1024u, 1110318u, limit / 28}) {
    std::vector<uint8_t> in(28u * n + 1u);
    for (auto& value : in) value = uint8_t(rng());
    auto p = in.data() + 1;
    const uint32_t bits[] = {0x80000000u, 0x7fc00abcu, 0xff800000u};
    std::memcpy(p, bits, sizeof(bits));
    for (const bool bones : {false, true}) {
      auto mesh = Mesh::capture(p, 28*n, false, bones);
      assert(mesh && mesh->skin.size() == (bones ? n : 0));
      assert(mesh->positions.size() == n && mesh->indices.empty());
      for (size_t j=0; j<n; ++j) {
        assert(!std::memcmp(&mesh->positions[j], p+28*j, 12));
        if (bones) assert(!std::memcmp(&mesh->skin[j], p+28*j+20, 8));
      }
      const uint16_t ids[3]{};
      auto index = Mesh::capture(ids, sizeof(ids), true);
      assert(index && !index->leaf(*mesh, 1, 0, 3)); // non-finite, leave the draw alone
    }
    auto idx = Mesh::capture(p, 28*n, true, true);
    assert(idx && idx->skin.empty() && idx->positions.empty());
    assert(idx->indices.size() == n*28u && !std::memcmp(idx->indices.data(), p, n*28u));
  }
  std::puts("PASS immutable mesh capture, layout and fallback");
}
