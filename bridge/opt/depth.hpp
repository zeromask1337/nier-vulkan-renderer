#pragma once

#include <cstdint>
#include <cstring>

namespace nvr::opt {

// Hw::cGraphicContextDx11::CopyDepth, Steam 26534214. This is a dispatch
// slot in the game's read-only image, not a D3D11 interface or code page.
inline constexpr uint32_t depthSlot = 0xdb1798 + 0x98;
inline constexpr uint32_t depthEntry = 0x256250;
inline constexpr uint32_t depthEnd = 0x2562ea;
static_assert(depthSlot % sizeof(void*) == 0);

template<typename T>
T* member(const void* object, size_t offset) {
    T* value;
    std::memcpy(&value, static_cast<const uint8_t*>(object) + offset, sizeof(value));
    return value;
}

constexpr bool sampleDepth(uint32_t count) {
    return count == 1 || count % 256 == 0;
}

// Match the two early exits and acquire in destination / source order.
// GetResource returns an owned reference even when both outputs alias.
// CopySubresourceRegion borrows both. Never retain a view or texture.
template<typename Context, typename View, typename Resource, typename Observe>
uint32_t copyDepth(void* self, void* target, Observe observe) noexcept {
    auto* source = member<View>(self, 0x80);
    auto* context = member<Context>(self, 8);
    if (!source || !context || !target)
        return 0;
    auto* surface = member<void>(target, 0x48);
    if (!surface)
        return 0;
    auto* destination = member<View>(surface, 8);
    if (!destination)
        return 0;
    Resource *dst = nullptr, *src = nullptr;
    destination->GetResource(&dst);
    source->GetResource(&src);
    const bool copied = dst && src;
    if (copied)
        context->CopySubresourceRegion(dst, 0, 0, 0, 0, src, 0, nullptr);
    const auto srcCount = src ? src->Release() : 0;
    const auto dstCount = dst ? dst->Release() : 0;
    observe(copied, srcCount, dstCount);
    return copied;
}

// Publish just one aligned pointer. A racing replacement is never
// overwritten. The caller pins the module before making it reachable.
template<typename Memory, typename Check>
const char* installDepth(Memory& memory, Check matches) noexcept {
    if (!matches())
        return "site_mismatch";
    if (!memory.writable())
        return "protection_failed";
    const bool checked = matches();
    const bool installed = checked && memory.exchange(false);
    if (!memory.restore()) {
        if (installed)
            memory.exchange(true);
        memory.restore();
        return "protection_failed";
    }
    if (!checked) return "site_mismatch";
    return installed ? "verified" : "slot_mismatch";
}

} // namespace nvr::opt
