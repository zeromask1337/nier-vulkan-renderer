#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "trampoline.hpp"

namespace nvr::opt {

void ReleasePage::operator()(void* page) const noexcept {
    VirtualFree(page, 0, MEM_RELEASE);
}

namespace {
struct Memory {
    void* reserve(uintptr_t address, size_t size) const {
        return VirtualAlloc(reinterpret_cast<void*>(address), size,
                            MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    }
    bool seal(void* page, size_t size) const {
        DWORD previous;
        return VirtualProtect(page, size, PAGE_EXECUTE_READ, &previous) && previous == PAGE_READWRITE;
    }
    bool flush(void* page, size_t size) const {
        return FlushInstructionCache(GetCurrentProcess(), page, size);
    }
    ReleasePage release;
};
} // namespace

Trampoline makeTrampoline(uintptr_t nextIp, std::span<const uint8_t> code) noexcept {
    SYSTEM_INFO system;
    GetSystemInfo(&system);
    const detail::AddressSpace space{
        reinterpret_cast<uintptr_t>(system.lpMinimumApplicationAddress),
        reinterpret_cast<uintptr_t>(system.lpMaximumApplicationAddress),
        system.dwAllocationGranularity, system.dwPageSize,
    };
    Memory memory;
    return Trampoline(detail::emit(memory, space, nextIp, code));
}
} // namespace nvr::opt
