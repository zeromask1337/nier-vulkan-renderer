#pragma once
#include "../util/util_env.h"
#include <commctrl.h>

namespace dxvk::nier_window {
  // The Steam build minimizes itself from WM_KEYDOWN(VK_LWIN). Hyprland has
  // already received the input. Leave actual focus/size changes and other
  // shortcuts alone, including Alt+Enter and explicit minimize commands.
  inline LRESULT CALLBACK filter(HWND window, UINT message, WPARAM key, LPARAM info,
                                 UINT_PTR id, DWORD_PTR) {
    if (message == WM_KEYDOWN && key == VK_LWIN) {
      static std::atomic<bool> reported{false};
      if (!reported.exchange(true))
        Logger::info("NVR window: ignored game minimize on left Super");
      return 0;
    }
    if (message == WM_NCDESTROY)
      RemoveWindowSubclass(window, filter, id);
    return DefSubclassProc(window, message, key, info);
  }

  inline void protect(HWND window) {
    if (env::getEnvVar("NIER_KEEP_WINDOW") != "1" ||
        env::getEnvVar("SteamAppId") != "524220" ||
        env::getExeName() != "NieRAutomata.exe")
      return;
    DWORD pid = 0;
    DWORD tid = GetWindowThreadProcessId(window, &pid);
    if (!tid || pid != GetCurrentProcessId() || tid != GetCurrentThreadId()) {
      Logger::warn("NVR window: cannot install filter off the window thread");
      return;
    }
    constexpr UINT_PTR id = 524220;
    DWORD_PTR data = 0;
    if (GetWindowSubclass(window, filter, id, &data))
      return;
    // The callback lifetime is the window's, not that of any swap chain.
    HMODULE module = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&filter), &module) ||
        !SetWindowSubclass(window, filter, id, 0)) {
      Logger::warn("NVR window: unable to protect fullscreen");
      return;
    }
    Logger::info("NVR window: left Super minimize guard active");
  }
}
