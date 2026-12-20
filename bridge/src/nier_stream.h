#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <immintrin.h>
#include <memory>
#include <new>

namespace dxvk::nier {

  // CPU shadow of the last complete upload to one structured buffer. The
  // game's six 4000-element streams rotate through distinct resources.
  // Never rely on cross-frame order or equality between different buffers.
  class StreamTail {
    static constexpr std::align_val_t alignment{32};
    struct FreeMirror {
      void operator()(std::byte* p) const noexcept {
        ::operator delete[](p, alignment);
      }
    };

    std::unique_ptr<std::byte[], FreeMirror> mirror;
    uint32_t capacity = 0;
    bool valid = false;

    static void prefetch(const std::byte* old, const std::byte* in, std::size_t end) noexcept {
      // Bring both sides of the backward scan into cache a KiB ahead.
      if (end >= 1024) {
        __builtin_prefetch(old + end - 1024);
        __builtin_prefetch(in + end - 1024);
      }
    }

    // Only the mirror is aligned. UpdateSubresource supplies the application's
    // own pointer, which can start at any byte offset.
    __attribute__((target("avx2")))
    static __m256i equal32(const std::byte* old, const std::byte* in, std::size_t pos) noexcept {
      return _mm256_cmpeq_epi8(
        _mm256_load_si256(reinterpret_cast<const __m256i*>(old + pos)),
        _mm256_loadu_si256(reinterpret_cast<const __m256i*>(in + pos)));
    }

    __attribute__((target("avx2")))
    static uint32_t scanAvx2(const std::byte* old, const std::byte* in, std::size_t end) noexcept {
      while (end) {
        prefetch(old, in, end);
        const auto hi = _mm256_and_si256(equal32(old, in, end - 32), equal32(old, in, end - 64));
        const auto lo = _mm256_and_si256(equal32(old, in, end - 96), equal32(old, in, end - 128));
        if (_mm256_movemask_epi8(_mm256_and_si256(hi, lo)) != -1)
          break;
        end -= 128;
      }
      return static_cast<uint32_t>(end);
    }

    static __m128i equal16(const std::byte* old, const std::byte* in, std::size_t pos) noexcept {
      return _mm_cmpeq_epi8(
        _mm_load_si128(reinterpret_cast<const __m128i*>(old + pos)),
        _mm_loadu_si128(reinterpret_cast<const __m128i*>(in + pos)));
    }

    static uint32_t scanSse2(const std::byte* old, const std::byte* in, std::size_t end) noexcept {
      while (end) {
        prefetch(old, in, end);
        const auto hi = _mm_and_si128(equal16(old, in, end - 16), equal16(old, in, end - 32));
        const auto lo = _mm_and_si128(equal16(old, in, end - 48), equal16(old, in, end - 64));
        if (_mm_movemask_epi8(_mm_and_si128(hi, lo)) != 0xffff)
          break;
        end -= 64;
      }
      return static_cast<uint32_t>(end);
    }

    static uint32_t prefix(const std::byte* old, const std::byte* in, uint32_t bytes) noexcept {
      // All six streams are multiples of 128. Peel a partial group for other
      // sizes so neither vector loop reads past the end or before the start.
      const uint32_t aligned = bytes & ~127u;
      for (uint32_t i = bytes; i > aligned; --i)
        if (old[i - 1] != in[i - 1])
          return bytes;

      static const bool avx2 = __builtin_cpu_supports("avx2");
      uint32_t end = avx2 ? scanAvx2(old, in, aligned) : scanSse2(old, in, aligned);

      // Keep exactly the old 512-byte boundaries counted from the end.
      // Only a partial final group can shift a boundary inside a SIMD group.
      if (aligned != bytes)
        while (end && old[end - 1] == in[end - 1])
          --end;
      return end ? end + (bytes - end) % 512u : 0;
    }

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
        mirror.reset(static_cast<std::byte*>(::operator new[](bytes, alignment, std::nothrow)));
        capacity = mirror ? bytes : 0;
        if (!mirror)
          return bytes;
      }
      // A suffix may only be retained after comparing every byte. Even
      // an isolated change in the last record forces a complete upload.
      const auto* in = static_cast<const std::byte*>(src);
      const uint32_t end = valid ? prefix(mirror.get(), in, bytes) : bytes;
      if (end)
        std::memcpy(mirror.get(), in, end);
      valid = true;
      return end;
    }
  };

}
