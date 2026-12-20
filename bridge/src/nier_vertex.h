#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// The game binds a position/UV/index/weight stream to one pass expecting
// position/index/weight/normal. D3D11 allows the converted register bits to be
// reinterpreted. Vulkan requires agreement before that reinterpretation. Keep
// the stream, default components, stride and byte offsets unchanged.
namespace dxvk::nier_vertex {

  inline constexpr char shader[] = "3ee30501cd74680641bcc4b67342b63d4d00cd3c";
  inline constexpr size_t bytes = 14196;

  inline bool stream(const VkPipelineVertexInputStateCreateInfo& vi) {
    if (vi.vertexAttributeDescriptionCount != 4 || !vi.pVertexAttributeDescriptions ||
        vi.vertexBindingDescriptionCount != 1 || !vi.pVertexBindingDescriptions ||
        vi.pVertexBindingDescriptions[0].binding ||
        vi.pVertexBindingDescriptions[0].inputRate != VK_VERTEX_INPUT_RATE_VERTEX)
      return false;
    constexpr VkFormat formats[4] = { VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R16G16_SFLOAT,
      VK_FORMAT_R8G8B8A8_UINT, VK_FORMAT_R8G8B8A8_UNORM };
    constexpr uint32_t offsets[4] = { 0, 16, 20, 24 };
    for (uint32_t i = 0; i < 4; i++) {
      const auto& a = vi.pVertexAttributeDescriptions[i];
      if (a.location != i || a.binding || a.offset != offsets[i] || a.format != formats[i])
        return false;
    }
    return true;
  }

  template<typename Digest>
  inline bool convert(const uint32_t* code, size_t size, Digest digest, std::vector<uint32_t>& out) {
    if (!code || size != bytes || code[0] != spv::MagicNumber || code[3] != 577 ||
        digest(code, size) != shader)
      return false;
    std::vector<uint32_t> b(code, code + 5);
    b.reserve(size / 4 + 320);
    unsigned edits = 0, casts = 0, checked = 0;
    uint32_t id = code[3], valid = id++, zero = id++;
    bool declarations = false;
    auto op = [&](spv::Op opcode, std::initializer_list<uint32_t> args) {
      b.push_back(uint32_t(opcode) | (uint32_t(args.size() + 1) << 16));
      b.insert(b.end(), args);
    };
    for (size_t p = 5; p < size / 4; ) {
      auto a = code + p;
      uint32_t n = a[0] >> 16;
      auto kind = spv::Op(a[0] & 0xffffu);
      if (!n || n > size / 4 - p)
        return false;
      if (kind == spv::OpFunction && !declarations) {
        op(spv::OpTypeBool, { valid });
        op(spv::OpConstantNull, { 4, zero });
        declarations = true;
      }
      if (kind == spv::OpTypePointer && n == 4 && (a[1] == 26 || a[1] == 28)) {
        op(spv::OpTypePointer, { a[1], a[2], a[1] == 26 ? 4u : 24u });
        edits++;
      } else if (kind == spv::OpAccessChain && n == 5 && (a[3] == 25 || a[3] == 27)) {
        bool index = a[3] == 25;
        op(spv::OpAccessChain, { index ? 111u : 98u, a[2], a[3], a[4] });
        edits++;
      } else if (kind == spv::OpLoad && n == 4 &&
                 (a[3] == 99 || a[3] == 101 || a[3] == 103 || a[3] == 105 ||
                  a[3] == 112 || a[3] == 134 || a[3] == 147 || a[3] == 160)) {
        uint32_t temp = id++;
        op(spv::OpLoad, { a[1] == 9 ? 5u : 9u, temp, a[3] });
        op(spv::OpBitcast, { a[1], a[2], temp });
        casts++;
      } else if (kind == spv::OpAccessChain && n == 6 && a[3] == 13) {
        // A reinterpreted float can index beyond cb11's 4096 vectors.
        // Match a robust zero read without forming an out-of-range pointer.
        auto load = a + n;
        if (p + n + 4 > size / 4 || load[0] != ((4u << 16) | uint32_t(spv::OpLoad))
         || load[1] != 4 || load[3] != a[2])
          return false;
        uint32_t inside = id++, address = id++, temp = id++;
        op(spv::OpULessThan, { valid, inside, a[5], 10 });
        op(spv::OpSelect, { 9, address, inside, a[5], 33 });
        op(spv::OpAccessChain, { a[1], a[2], a[3], a[4], address });
        op(spv::OpLoad, { 4, temp, a[2] });
        op(spv::OpSelect, { 4, load[2], inside, temp, zero });
        n += 4;
        checked++;
      } else {
        b.insert(b.end(), a, a + n);
      }
      p += n;
    }
    if (!declarations || edits != 10 || casts != 8 || checked != 12)
      return false;
    b[3] = id;
    out.swap(b);
    return true;
  }
}
