# Proton bridge for NieR Vulkan Renderer 2

**Use the parent [launcher and installation guide](../README.md).** This subdirectory supplies the DXVK patch set, shader interception layer and separate timing installer. Running the inner launcher directly omits the parent layer and its profile checks.

**The default target is unlimited.** This launcher combines Kajcsi’s [AutomataHighFPS](https://github.com/Kajcsi/AutomataHighFPS/tree/00415427bbb2bb8e4267c4c597374ac6e5a3e3e9) time-step fixes with an optimized compute shader, per-pixel shading, resolve reuse and five lighting changes. It requests immediate presentation and disables DXVK’s limiter for this game process. External limiters, driver settings or a compositor may still affect delivery.

The launch scripts require Bash, curl, coreutils and libcrypto.so.3. F11 toggles the timing plugin’s optional 60 FPS fallback for that session. It starts disabled. Uncapped rendering can produce tearing and high power draw in menus.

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

The tiled search is scoped to the GTX 980 Ti (10de 17c8) on NVIDIA 580.196.11. The previous short-loop path remains available on other hardware. The exact shader and float behavior were tested on this driver. Changing devices or compilers may affect rounding.

The lighting path assumes the targeted scratch images only feed their paired resolves. Check unfamiliar scenes for trails. The compute path only accepts the audited input and transformed shader hashes. Each switch applies on the next launch.

## Files and builds

The bridge build also produces [nier_engine_opt.dll](opt/README.md), a standalone Win64 host with exact game image and instruction checks. DXGI initializes it once from the private launch directory. The experimental depth-copy ownership fix requires explicit opt-in via `NVR_OPT_DEPTH_COPY=1`. All engine options default to off. The DLL has no dependency on the development XInput companion.

The launcher copies the executable and DXVK pair into a private temporary directory and links the installed game data and Steam API there. It removes the temporary directory after a normal exit. The Steam game directory and shared Proton installation stay untouched. An interrupted launch can leave a hidden `.run.*` directory. Keep those directories private.

The [timing source](https://github.com/Kajcsi/AutomataHighFPS/blob/00415427bbb2bb8e4267c4c597374ac6e5a3e3e9/src/timing.cpp) and prebuilt DLL come from Kajcsi. The archive excludes that DLL and its configuration. The setup script verifies both upstream files by SHA-256, caches them under `deps/` and refuses to replace modified copies. The hashes establish which build ran. They provide no independent security audit. For a fresh install, run `sha256sum -c SHA256SUMS` from the parent directory before setup.

The original GLSL implementation is in [tiles.comp](shading/src/tiles.comp). The layer includes the generated words. To regenerate them, run `./rebuild-shader.sh` with glslc and SPIRV-Tools. It requires the tested output digest. `./build-layer.sh` rebuilds the Vulkan layer using a C++17 compiler, Vulkan and SPIR-V headers, and OpenSSL development files. `./build.sh` fetches the pinned DXVK sources, checks their hashes and builds all three DLLs in `rebuilt/` using MinGW-w64 with C++20 support, bsdtar, patch, Meson, Ninja and shader build tools. The DXVK patches, generated headers and upstream license files are included. Keep this directory alongside ../temporal when rebuilding. The separate validation archive contains the profiler and measurements. No game executable, original game modules, saves, captures or screenshots are distributed.

[Earlier tiled measurements](RESULTS.md) · [DXVK notices](licenses/DXVK.txt) · [Dependency checksums](setup-highfps.sh)

## Faster development builds

To reuse MinGW objects across fresh DXVK staging directories, install ccache and run
the following command from the project root.

```sh
NVR_BRIDGE_CCACHE=1 CACHE_DIR="$HOME/.cache/nvr/archives" ./bridge/build.sh
```

`CACHE_DIR` holds upstream archives. Their checksums are verified on each build.
ccache stores compiler outputs separately and honors `CCACHE_DIR`. The first
build fills the cache. Later builds still apply all patches, generate shaders,
link and strip the DLLs. The MinGW wrappers exist only for this invocation.

For edits in one checkout, setting `BUILD_DIR` to a dedicated persistent directory
also lets Ninja reuse its build tree. Omit `NVR_BRIDGE_CCACHE` and `BUILD_DIR`
for an independent clean build. Set `CCACHE_DISABLE=1` as well if your system
already wraps the cross compilers with ccache.
