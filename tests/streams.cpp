#include "../bridge/src/nier_stream.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <random>
#include <vector>

using dxvk::nier::StreamTail;

int main() {
  StreamTail mirror;
  std::mt19937 gen(524220);
  unsigned count = 0;
  for (uint32_t stride : {64u,96u,112u,128u,160u,256u}) {
    const uint32_t size = stride * 4000;
    assert(StreamTail::matches(size, stride));
    assert(!StreamTail::matches(size - stride, stride));
    std::vector<uint8_t> in(size, 0), out(size, 0x55);
    auto step = [&]() {
      const auto bytes = mirror.update(in.data(), size);
      assert(bytes <= size && bytes % 4 == 0);
      std::copy_n(in.begin(), bytes, out.begin());
      assert(out == in);
      count++;
      return bytes;
    };
    assert(step() == size);
    assert(step() == 0);
    for (uint32_t p : {0u, 1u, 2u, 510u, 511u, 512u, 513u, 32767u, 32768u,
          size-32769, size-32768, size-32767, size-513, size-512, size-511, size-2, size-1}) {
      in[p] ^= 0x80;
      assert(step()>p);
      assert(step()==0);
    }
    for (unsigned i=0;i<384;i++) {
      if (!(i%13)) {
        mirror.forget();
        out[gen()%size] ^= 0x20;
      }
      for (unsigned j=0;j<i%5;j++)
        in[gen()%size] ^= uint8_t(1u<<(gen()%8));
      const auto n=step();
      if (!(i%13)) assert(n==size);
    }
    assert(mirror.update(nullptr, size)==size);
    assert(step()==size);
    assert(mirror.update(in.data(), 0)==0);
    assert(step()==size);
  }
  assert(!StreamTail::matches(0,0));
  assert(!StreamTail::matches(320000,80));
  assert(!StreamTail::matches(0xfffffff0u,0xffffffffu));
  std::printf("PASS %u full, unchanged, scattered, tail and invalidated stream updates\n",count);
}
