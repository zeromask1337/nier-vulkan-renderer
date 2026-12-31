#pragma once

#include <memory>
#include <type_traits>

#include "../util/util_env.h"
#include "../util/log/log.h"

namespace dxvk::nier_opt {

  inline std::wstring modulePath(HMODULE module) {
    std::wstring path(32768, L'\0');
    DWORD length = GetModuleFileNameW(module, path.data(), DWORD(path.size()));
    if (!length || length >= path.size())
      return {};
    path.resize(length);
    return path;
  }

  inline bool samePath(HMODULE module, const std::wstring& expected) {
    auto actual = modulePath(module);
    return CompareStringOrdinal(actual.c_str(), -1, expected.c_str(), -1, TRUE) == CSTR_EQUAL;
  }

  inline void load() noexcept try {
    if (env::getEnvVar("SteamAppId") != "524220")
      return;
    const auto exe = modulePath(nullptr);
    const auto slash = exe.rfind(L'\\');
    if (slash == std::wstring::npos || exe.substr(slash + 1) != L"NieRAutomata.exe")
      return;

    auto failure = [](const char* reason) {
      Logger::warn(str::format(R"(nier_engine_opt {"schema":1,"initialized":false,"status":")",
                               reason, R"(","active_patches":0})"));
    };
    if (env::getEnvVar("NVR_ENGINE_OPT_STAGED") != "1")
      return failure("not_staged");

    // Load only the sibling staged by the launcher. Never search the current
    // directory, PATH, the Steam library or the companion's WINEPATH.
    const auto directory = exe.substr(0, slash + 1);
    HMODULE dxgi = nullptr;
    if (directory.size() < 3 || directory[1] != L':' || directory[2] != L'\\' ||
        !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&load), &dxgi) ||
        !samePath(dxgi, directory + L"dxgi.dll"))
      return failure("bridge_path_mismatch");
    const auto path = directory + L"nier_engine_opt.dll";
    std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)> host(
        LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), &FreeLibrary);
    if (!host)
      return failure("load_failed");
    using Initialize = const char* (WINAPI*)();
    auto init = reinterpret_cast<Initialize>(GetProcAddress(host.get(), "NvrEngineOptInitializeV1"));
    const char* diagnostic = init && samePath(host.get(), path) ? init() : nullptr;
    if (!diagnostic)
      return failure("initialization_failed");
    // Keep the successful LoadLibrary reference for the process lifetime.
    host.release();
    Logger::info(str::format("nier_engine_opt ", diagnostic));
  } catch (...) {
    // Path handling and logging can both throw. Let swap chain creation continue.
  }

  inline void initialize() noexcept {
    // First non-D3D12 swap chain, outside DllMain. No per-frame work.
    static const bool done = (load(), true);
    (void)done;
  }
}
