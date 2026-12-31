#pragma once

#include <cstdint>
#include <cstring>
#include <memory>
#include <span>

namespace nvr::opt {

struct ReleasePage {
    void operator()(void* page) const noexcept;
};
using Trampoline = std::unique_ptr<void, ReleasePage>;

// nextIp is the address immediately AFTER the proposed rel32 instruction.
// The owner must keep the page alive for as long as anything can refer to it.
// Nothing in the Phase 0 initialization path calls this function.
[[nodiscard]] Trampoline makeTrampoline(uintptr_t nextIp, std::span<const uint8_t> code) noexcept;

namespace detail {
static_assert(sizeof(uintptr_t) == 8);

struct AddressSpace {
    uintptr_t minimum, maximum; // inclusive
    uintptr_t granularity, pageSize;
};

inline constexpr uintptr_t reach = uintptr_t(INT32_MAX) + 1;

constexpr bool inRange(uintptr_t nextIp, uintptr_t target) {
    return target < nextIp ? nextIp - target <= reach : target - nextIp < reach;
}

template<typename Memory>
void* emit(Memory& memory, AddressSpace space, uintptr_t nextIp, std::span<const uint8_t> code) noexcept {
    const auto [low, high, step, size] = space;
    if (!low || nextIp < low || nextIp > high || !size || step < size || step > reach ||
        code.empty() || code.size() > size)
        return nullptr;

    // Probe only allocation-granularity boundaries, alternating directions.
    // Reserve at the exact address so a concurrent allocation just skips a slot.
    auto reserve = [&](uintptr_t address) -> void* {
        if (address < low || address > high || size - 1 > high - address ||
            !inRange(nextIp, address) || !inRange(nextIp, address + (size - 1)))
            return nullptr;
        auto* page = memory.reserve(address, size);
        if (page && reinterpret_cast<uintptr_t>(page) != address) {
            memory.release(page);
            return nullptr;
        }
        return page;
    };
    const auto base = nextIp - nextIp % step;
    for (uintptr_t distance = 0; distance <= reach; distance += step) {
        void* page = distance <= base ? reserve(base - distance) : nullptr;
        if (!page && distance && distance <= high - base)
            page = reserve(base + distance);
        if (!page) continue;

        std::memcpy(page, code.data(), code.size());
        if (memory.seal(page, size) && memory.flush(page, code.size()))
            return page;
        memory.release(page);
        return nullptr;
    }
    return nullptr;
}
} // namespace detail
} // namespace nvr::opt
