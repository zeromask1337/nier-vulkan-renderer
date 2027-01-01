#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <bcrypt.h>
#include <d3d11.h>
#include "depth.hpp"
#include <psapi.h>
#include <array>
#include <atomic>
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

// The optional audit is a process-private diagnostic file. No companion
// API, loader callbacks or work on the default path. Sample Release results
// after returning both references, without a balancing probe of our own.
std::atomic<HANDLE> audit{INVALID_HANDLE_VALUE};
LONG calls = 0;
LONG failures = 0;

void observeDepth(bool copied, ULONG src, ULONG dst) {
    const auto log = audit.load(std::memory_order_acquire);
    if (log == INVALID_HANDLE_VALUE)
        return;
    const auto count = DWORD(copied ? InterlockedIncrement(&calls) : InterlockedCompareExchange(&calls, 0, 0));
    const auto failed = copied ? InterlockedCompareExchange(&failures, 0, 0) : InterlockedIncrement(&failures);
    if (!sampleDepth(copied ? count : DWORD(failed)))
        return;
    char line[256];
    const int size = std::snprintf(line, sizeof(line),
        "{\"pid\":%lu,\"ms\":%llu,\"copies\":%lu,\"failed\":%ld,\"src\":%lu,\"dst\":%lu}\n",
        GetCurrentProcessId(), GetTickCount64(), count, failed, src, dst);
    DWORD written;
    if (size > 0 && size_t(size) < sizeof(line))
        WriteFile(log, line, DWORD(size), &written, nullptr);
}

uint32_t WINAPI depthCopy(void* self, void* target) noexcept {
    return copyDepth<ID3D11DeviceContext, ID3D11DepthStencilView, ID3D11Resource>(self, target, observeDepth);
}

struct Dispatch {
    void** slot;
    void* original;

    bool writable() const {
        DWORD old;
        if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &old))
            return false;
        if (old == PAGE_READONLY)
            return true;
        DWORD ignored;
        VirtualProtect(slot, sizeof(*slot), old, &ignored);
        return false;
    }
    bool restore() const {
        DWORD ignored;
        return VirtualProtect(slot, sizeof(*slot), PAGE_READONLY, &ignored);
    }
    bool exchange(bool undo) const {
        auto* hook = reinterpret_cast<void*>(&depthCopy);
        void* expected = undo ? hook : original;
        return InterlockedCompareExchangePointer(slot, undo ? original : hook, expected) == expected;
    }
};

template<typename Read>
void enableDepth(Report& report, HMODULE image, HANDLE file, Read read, Scratch& scratch) {
    if (report.options.requests[depthFeature] != Request::on || std::strcmp(report.status, "verified"))
        return;

    report.status = "site_mismatch";
    report.depthCheck = "unreadable";
    const auto base = reinterpret_cast<uintptr_t>(image);
    Dispatch dispatch{reinterpret_cast<void**>(base + depthSlot), reinterpret_cast<void*>(base + depthEntry)};
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(dispatch.slot, &region, sizeof(region)) || region.AllocationBase != image ||
        region.State != MEM_COMMIT || region.Type != MEM_IMAGE || region.Protect != PAGE_READONLY)
        return;

    // Compare the entire relocation-free method with the same open, hashed
    // file. The pinned .text starts at RVA 0x1000 and file offset 0x400.
    std::array<uint8_t, depthEnd - depthEntry> expected;
    constexpr DWORD offset = depthEntry - 0x1000 + 0x400;
    DWORD length;
    if (SetFilePointer(file, offset, nullptr, FILE_BEGIN) != offset ||
        !ReadFile(file, expected.data(), DWORD(expected.size()), &length, nullptr) || length != expected.size())
        return;

    auto matches = [&]() noexcept {
        void* current = nullptr;
        SIZE_T bytes = 0;
        report.depthCheck = "slot_mismatch";
        if (!ReadProcessMemory(GetCurrentProcess(), dispatch.slot, &current, sizeof(current), &bytes) ||
            bytes != sizeof(current) || current != dispatch.original)
            return false;
        report.depthCheck = "mismatch";
        std::array<uint8_t, depthEnd - depthEntry> actual;
        for (auto site : sites)
            if (site.expected.size() > actual.size() || !read(site.rva, actual.data(), site.expected.size()) ||
                std::memcmp(actual.data(), site.expected.data(), site.expected.size()))
                return false;
        if (!read(depthEntry, actual.data(), actual.size()) || actual != expected)
            return false;
        report.depthCheck = "match";
        return true;
    };
    if (!matches())
        return;
    report.status = "pin_failed";
    HMODULE pin;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&depthCopy), &pin))
        return;

    report.status = installDepth(dispatch, matches);
    if (!std::strcmp(report.status, "slot_mismatch")) {
        report.depthCheck = "slot_mismatch";
        report.status = "site_mismatch";
    }
    report.depthEnabled = !std::strcmp(report.status, "verified");
    if (!report.depthEnabled)
        return;

    // Publish the optional handle only after the slot is protected again.
    // The pinned DLL and the handle then share the process lifetime.
    const DWORD n = GetEnvironmentVariableW(L"NVR_ENGINE_OPT_LOG", scratch.data(), DWORD(scratch.size()));
    if (n && n < scratch.size() && std::wstring_view(scratch.data(), n).ends_with(L"/nier_engine_opt.jsonl"))
        audit.store(CreateFileW(scratch.data(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, CREATE_NEW,
                                FILE_ATTRIBUTE_NORMAL, nullptr), std::memory_order_release);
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
        auto readCode = [image](uint32_t rva, uint8_t* out, size_t count) {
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
        };
        report.verify(digest, info.SizeOfImage, readCode);
        enableDepth(report, image, file, readCode, *scratch);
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
