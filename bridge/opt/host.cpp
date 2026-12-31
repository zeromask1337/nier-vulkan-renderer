#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <psapi.h>
#include <array>
#include <cstdlib>
#include <cwchar>
#include <memory>
#include "host.hpp"

namespace {
using namespace nvr::opt;
static_assert(sizeof(void*) == 8);

using Scratch = std::array<wchar_t, 32768>;

bool hashFile(HANDLE file, Digest& digest, Scratch& scratch) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
        return false;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = false;
    if (BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) >= 0) {
        // CreateFileW has consumed the path. Reuse its storage for file bytes.
        constexpr DWORD blockSize = 32 * 1024;
        static_assert(blockSize <= sizeof(scratch));
        auto* block = reinterpret_cast<PUCHAR>(scratch.data());
        DWORD count;
        while (ReadFile(file, block, blockSize, &count, nullptr)) {
            if (!count) {
                ok = BCryptFinishHash(hash, digest.data(), DWORD(digest.size()), 0) >= 0;
                break;
            }
            if (BCryptHashData(hash, block, count, 0) < 0)
                break;
        }
        BCryptDestroyHash(hash);
    }
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return ok;
}

void inspect(Report& report) {
    std::unique_ptr<Scratch, decltype(&std::free)> scratch(
        static_cast<Scratch*>(std::malloc(sizeof(Scratch))), &std::free);
    if (!scratch)
        return;
    HMODULE image = GetModuleHandleW(nullptr);
    MODULEINFO info{};
    auto* path = scratch->data();
    DWORD length = GetModuleFileNameW(nullptr, path, DWORD(scratch->size()));
    if (!length || length >= scratch->size() || !image ||
        !GetModuleInformation(GetCurrentProcess(), image, &info, sizeof(info)) ||
        info.lpBaseOfDll != image)
        return;
    const wchar_t* name = std::wcsrchr(path, L'\\');
    if (!name || std::wcscmp(name + 1, L"NieRAutomata.exe")) {
        report.status = "unsupported_executable";
        return;
    }
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return;
    Digest digest;
    if (hashFile(file, digest, *scratch)) {
        report.verify(digest, info.SizeOfImage, [image](uint32_t rva, uint8_t* out, size_t count) {
            const auto address = reinterpret_cast<uintptr_t>(image) + rva;
            MEMORY_BASIC_INFORMATION region{};
            if (!VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) ||
                region.AllocationBase != image || region.State != MEM_COMMIT || region.Type != MEM_IMAGE ||
                region.Protect != PAGE_EXECUTE_READ || count > region.RegionSize ||
                address - reinterpret_cast<uintptr_t>(region.BaseAddress) > region.RegionSize - count)
                return false;
            // ReadProcessMemory can fail safely if protection changed after VirtualQuery.
            SIZE_T read = 0;
            return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                                     out, count, &read) && read == count;
        });
    } else {
        report.status = "hash_failed";
    }
    CloseHandle(file);
}

INIT_ONCE once = INIT_ONCE_STATIC_INIT;
char diagnostic[1024];

BOOL CALLBACK initialize(PINIT_ONCE, PVOID, PVOID*) {
    Report report;
    if (auto* env = GetEnvironmentStringsW()) {
        for (auto* p = env; *p; p += std::wcslen(p) + 1)
            report.options.read(p);
        FreeEnvironmentStringsW(env);
    } else {
        report.options.unavailable = true;
    }
    inspect(report);
    return report.format(diagnostic, sizeof(diagnostic), GetCurrentProcessId());
}
} // namespace

// No custom DllMain. DXGI calls this after loading the DLL, outside loader
// lock. The returned storage belongs to this module and lives until unload.
extern "C" __declspec(dllexport) const char* WINAPI NvrEngineOptInitializeV1() {
    return InitOnceExecuteOnce(&once, initialize, nullptr, nullptr) ? diagnostic : nullptr;
}
