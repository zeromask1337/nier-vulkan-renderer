#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>

namespace dxvk::nier {

  // CPU shadow of the last complete upload to one structured buffer. The
  // game's six 4000-element streams rotate through distinct resources.
  // Never rely on cross-frame order or equality between different buffers.
  class StreamTail {
    std::unique_ptr<std::byte[]> mirror;
    uint32_t capacity = 0;
    bool valid = false;

  public:
    static bool matches(uint32_t size, uint32_t stride) noexcept {
      switch (stride) {
        case 64: case 96: case 112: case 128: case 160: case 256:
          return size == stride * 4000u;
        default: return false;
      }
    }

    void forget() noexcept { valid = false; }

    uint32_t update(const void* src, uint32_t bytes) noexcept {
      if (!bytes || !src || bytes > 1024000) {
        forget();
        return bytes;
      }
      if (capacity != bytes) {
        valid = false;
        mirror.reset(new (std::nothrow) std::byte[bytes]);
        capacity = mirror ? bytes : 0;
        if (!mirror)
          return bytes;
      }
      // A suffix may only be retained after comparing every byte. Even
      // an isolated change in the last record forces a complete upload.
      const auto* in = static_cast<const std::byte*>(src);
      uint32_t end = bytes;
      if (valid) {
        while (end >= 32768 && !std::memcmp(mirror.get()+end-32768, in+end-32768, 32768))
          end -= 32768;
        while (end >= 512 && !std::memcmp(mirror.get()+end-512, in+end-512, 512))
          end -= 512;
        if (end < 512 && end && !std::memcmp(mirror.get(), in, end))
          end = 0;
      }
      if (end)
        std::memcpy(mirror.get(), in, end);
      valid = true;
      return end;
    }
  };

}
