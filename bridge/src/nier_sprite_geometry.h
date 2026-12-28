#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <utility>

namespace dxvk::nier_sprite {

// Only populated at creation for immutable IA buffers. Keep a private copy
// of the initial data, never a pointer to driver or application memory.
class GeometrySource {
  std::unique_ptr<uint8_t[]> m_data;
  uint32_t m_size = 0;
public:
  static constexpr uint32_t limit = 4096;

  bool capture(const void* src, uint32_t length) noexcept {
    if (src && length && length <= limit) {
      std::unique_ptr<uint8_t[]> bytes(new (std::nothrow) uint8_t[length]);
      if (bytes) {
        std::memcpy(bytes.get(), src, length);
        m_data = std::move(bytes);
        m_size = length;
        return true;
      }
    }
    m_data.reset();
    m_size = 0;
    return false;
  }

  const uint8_t* data() const noexcept { return m_data.get(); }
  uint32_t size() const noexcept { return m_data ? m_size : 0; }
};

struct Quad {
  static constexpr uint32_t maxStreams = 8, capacity = 512;
  struct Stream {
    uint32_t slot, stride, offset;
  };

  uint32_t count = 0, size = 0;
  std::array<Stream, maxStreams> streams{};
  // Four stride-sized rows per stream in the original strip's index order.
  alignas(16) std::array<uint8_t, capacity> bytes{};

  // The caller must separately match the input layout, including formats.
  bool sameLayout(const Quad& other) const noexcept {
    if (!count || count > maxStreams || count != other.count || size != other.size)
      return false;
    for (uint32_t i = 0; i < count; ++i) {
      const auto& a = streams[i];
      const auto& b = other.streams[i];
      if (a.slot != b.slot || a.stride != b.stride || a.offset != b.offset)
        return false;
    }
    return true;
  }
};

// Match the D3D11 IA state and VkDrawIndexedIndirectCommand. The native
// tests exercise the same code without depending on Wine SDK headers.
template<class IA, class Draw>
bool extract(const IA& ia, const Draw& draw, Quad& out) noexcept {
  constexpr uint32_t strip = 5, immutable = 1, perVertex = 0;
  constexpr uint32_t r16Uint = 57, r32Uint = 42; // DXGI_FORMAT values
  const auto* layout = ia.inputLayout.ptr();
  const auto& ib = ia.indexBuffer;
  if (!layout || ia.primitiveTopology != strip || draw.indexCount != 4 ||
      draw.instanceCount != 1 || draw.firstInstance || !ib.buffer ||
      ib.buffer->Desc()->Usage != immutable)
    return false;
  const uint32_t width = ib.format == r16Uint ? 2 : ib.format == r32Uint ? 4 : 0;
  if (!width || ib.offset % width)
    return false;
  const auto& index = ib.buffer->spriteSource;
  const uint64_t start = uint64_t(ib.offset) + uint64_t(draw.firstIndex) * width;
  if (start + 4 * width > index.size())
    return false;
  uint32_t ids[4]{};
  for (uint32_t i = 0; i < 4; ++i) {
    // Both DXGI index formats are little-endian on the supported host.
    uint32_t id = 0;
    std::memcpy(&id, index.data() + start + i * width, width);
    if (id == (width == 2 ? 0xffffu : 0xffffffffu))
      return false; // Strip restart cannot be represented by four vertices.
    const int64_t vertex = int64_t(id) + draw.vertexOffset;
    if (vertex < 0 || vertex > UINT32_MAX)
      return false;
    ids[i] = uint32_t(vertex);
  }

  const auto count = layout->GetBindingCount();
  if (!count || count > Quad::maxStreams)
    return false;
  Quad q;
  uint32_t seen = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const auto binding = layout->GetInput(layout->GetAttributeCount() + i).binding();
    const auto slot = binding.binding;
    if (binding.inputRate != perVertex || slot >= 32 || slot >= ia.vertexBuffers.size() ||
        (seen & (1u << slot)))
      return false;
    seen |= 1u << slot;
    const auto& vb = ia.vertexBuffers[slot];
    if (!vb.buffer || vb.buffer->Desc()->Usage != immutable || !binding.extent ||
        binding.extent > vb.stride || vb.stride > (Quad::capacity - q.size) / 4)
      return false;
    const auto& source = vb.buffer->spriteSource;
    q.streams[q.count++] = {slot, vb.stride, q.size};
    for (uint32_t id : ids) {
      const uint64_t pos = uint64_t(vb.offset) + uint64_t(id) * vb.stride;
      if (pos + binding.extent > source.size())
        return false;
      // DXVK's extent includes each used attribute's offset and full element
      // width. The last row need not contain the padding after that extent.
      std::memcpy(q.bytes.data() + q.size, source.data() + pos, binding.extent);
      q.size += vb.stride;
    }
  }
  out = q;
  return true;
}

}
