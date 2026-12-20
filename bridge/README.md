# NieR Automata • Tiled nearest-two search for Proton

**The default target is unlimited.** This launcher combines Kajcsi’s [AutomataHighFPS](https://github.com/Kajcsi/AutomataHighFPS/tree/00415427bbb2bb8e4267c4c597374ac6e5a3e3e9) time-step fixes with an optimized compute shader, per-pixel shading, resolve reuse and five lighting changes. It requests immediate presentation and disables DXVK’s limiter for this game process. External limiters, driver settings or a compositor may still affect delivery.

## Play

1. Keep the complete extracted directory together in a writable location under your home directory. If installing from the archive, run `./setup-highfps.sh` there once to download the pinned timing files. The launcher can also do this on first use. Bash, curl, coreutils and libcrypto.so.3 are required. The install on this PC is already prepared.
2. In Steam → NieR Automata → Properties → General, save any current Launch Options, then replace them with the line below. If you extracted elsewhere, run `./run.sh` without arguments to print the correct line. Use a single wrapper.
3. To match the test, choose 2560×1440, High, MSAA 8× and V-Sync off. The launcher leaves the saved graphics settings alone. The goal is 120 FPS. This build averaged 77–78 FPS in paired tests on the GTX 980 Ti.

```text
"$HOME/.local/share/nier-tiled/run.sh" %command%
```

To undo the whole change, restore the original Launch Options and restart the game. To undo just the timing changes, put `NIER_FPS=stock` before the line above. F11 toggles the upstream mod’s temporary 60 FPS fallback during a session. It starts off. The uncapped mode can show tearing and higher power consumption, including in menus.

## Compatibility and controls

Tested on Steam app 524220, build 26534214, regular 64-bit executable, Proton 11.0-3, Steam Linux Runtime 4 and a GTX 980 Ti. The launcher passes through to the original command on another executable hash or an app-local dinput8, dxgi or d3d11 DLL. Those cases can retain the original limit. Avoid stacking other wrappers or timing mods. If you have an external frame limiter, check it separately.

The timing plug-in applied 1,172 patches and skipped three byte-pattern mismatches on this build. A light transition, camera roll and fishing bobber jitter may still depend on FPS. Short jump tests checked timing and height. Combat, cutscenes, fishing, all routes and long play sessions remain unverified. Keep a backup of your saves. Normal play uses your usual save location. The benchmarks used an isolated copy.

| Optional prefix | Purpose |
| --- | --- |
| `NIER_TILES=0` | Return to the previous short-loop search with all other changes intact |
| `NIER_SHORT_LOOP=0` | Restore the original selection shader while keeping unlimited FPS and earlier fixes |
| `NIER_FILTERS=0` | Disable five targeted 1440p 8× lighting changes if trails or lighting artifacts appear |
| `NIER_RESOLVE=off` | Disable resolve optimization and the lighting changes |
| `NIER_SHADING=off` | Disable the entire Vulkan shading layer, including the shortened loop |
| `NIER_FPS=stock` | Omit the timing DLL and the DXVK sync and frame rate overrides |

The new tiled search is scoped to the GTX 980 Ti (10de 17c8) on NVIDIA 580.196.11. The previous short-loop path remains available on other hardware. The exact shader and float behavior were tested on this driver. Changing devices or compilers may affect rounding.

The lighting path assumes the targeted scratch images only feed their paired resolves. Check unfamiliar scenes for trails. The new compute path only accepts the audited input and transformed shader hashes. Each switch applies on the next launch.

## Files and builds

The launcher copies the executable and DXVK pair into a private temporary directory and links the installed game data and Steam API there. It removes the temporary directory after a normal exit. The Steam game directory and shared Proton installation stay untouched. An interrupted launch can leave a hidden `.run.*` directory. Keep those directories private.

The [timing source](https://github.com/Kajcsi/AutomataHighFPS/blob/00415427bbb2bb8e4267c4c597374ac6e5a3e3e9/src/timing.cpp) and prebuilt DLL come from Kajcsi. The archive excludes that DLL and its configuration. The setup script verifies both upstream files by SHA-256, caches them under `deps/` and refuses to replace modified copies. The hashes establish which build ran. They provide no independent security audit. For a fresh install, run `sha256sum -c SHA256SUMS` from the extracted directory before setup.

The original GLSL implementation is in [tiles.comp](shading/src/tiles.comp). The layer includes the generated words. To regenerate them, run `./rebuild-shader.sh` with glslc and SPIRV-Tools. It requires the tested output digest. `./build-layer.sh` rebuilds the Vulkan layer using a C++17 compiler, Vulkan and SPIR-V headers, and OpenSSL development files. `./build.sh` fetches the pinned DXVK sources, checks their hashes and builds both DLLs in `rebuilt/` using MinGW-w64, bsdtar, patch, Meson, Ninja and shader build tools. Both DXVK patches and upstream license files are included. The separate validation archive contains the profiler and measurements. No game executable, original game modules, saves, captures or screenshots are distributed.

[Measurements and limitations](RESULTS.md) · [DXVK notices](licenses/DXVK.txt) · [Dependency checksums](setup-highfps.sh)
