# NieR Vulkan Renderer

Experimental Vulkan rendering and temporal upscaling for **NieR:Automata** on Linux with Steam and Proton. The project includes a DXVK patch set, Vulkan layers, shaders, a launcher and profiling tools.

**Version 2.8** adds three guarded, bit-exact GPU optimizations enabled by default on top of v2.7: guarded `SAFE9_BOTH` cascade shadow-mask filtering with vertex-buffer relocation tracking (`NIER_CASCADE_FAST=1`, opt-out `=0`), guarded post-processing shader rewrites for `R50` LUT reuse, `R14/R15` unit-step bilateral AO blur, and `R13` batched LOD0 SSAO (`NIER_POST_OPT=11`, opt-out `=0`), and extended near rigid depth-only occluder seeds in `R07` (`NIER_SEED_EXT=1`, opt-out `=0`). In interleaved ABBA testing at native 2560×1440 High (strictly unmodified 8× MSAA color, FSR Off) on a GTX 980 Ti, v2.8 lifted throughput from **136.81 → 138.50 FPS (+1.23%, 5.46× stock; peak 145.25 FPS / 5.72× stock in Sweep #3B)**, cut `R10` cascade shadow-mask GPU time by **−31.2%** (`314.7 → 216.5 µs`), cut Non-R32 GPU time by **−0.137 ms/frame** (`7.148 → 7.011 ms`; `−0.149 ms` dense), and reduced P99 frame intervals (`8.73 → 8.61 ms`) with zero sample-shading draws (`0/355,241`) and zero new gameplay Vulkan validation diagnostics. Set `NIER_TEMPORAL=fsr3` for FidelityFX FSR 3.1. The in-game menu retains the FSR label for both backends. See the [temporal implementation](temporal/) and [third-party notices](packaging/NOTICES.md).

## Build from source

Use a Linux x86-64 environment with Bash, Python 3, a C++20 compiler, Vulkan headers, OpenSSL 3 development files, glslc and SPIRV-Tools. The Windows DXVK bridge also needs MinGW-w64, Meson, Ninja, GNU binutils, curl, bsdtar and patch. Its build script downloads pinned upstream sources and verifies their checksums.

```sh
./build.sh
./bridge/build-layer.sh
./bridge/build.sh "$PWD/bridge/bin"
./run.sh
```

The last command prints the Steam launch option for this checkout. You need your own Steam installation of the game. Back up your saves before testing. Remove the launch option to return to the stock game.

This source tree excludes game files, prebuilt executables, local captures and benchmark archives. The [benchmark report](REPORT.md) covers an earlier build. Packaging scripts and lab notes may reference historical releases or external test data.

## Display settings

Open **Settings → Screen → AMD FSR 3.1** on the title screen or during gameplay. Pick a mode and confirm Yes. The game’s own confirmation timer restores the previous settings if you decline or let it expire.

**Resolution** chooses the output size. **AMD FSR 3.1** chooses how to render at that size. The two controls are independent. Screen Mode, monitor, V-Sync, graphics presets and both FidelityFX CAS controls are still present.

| AMD FSR 3.1 | Scene at 2560×1440 output | Scene at 1920×1080 output |
| --- | --- | --- |
| Off | 2560×1440 | 1920×1080 |
| Native AA | 2560×1440 | 1920×1080 |
| Quality | 1712×960 | 1280×720 |
| Balanced | 1504×848 | 1136×640 |
| Performance | 1280×720 | 960×540 |
| Ultra Perf. | 848×480 | 640×360 |

- **Native AA** uses the full pixel count with temporal antialiasing. **Quality** gives the sharpest upscaled image. Choose **Off** to return to the game's antialiasing choices.
- The ordinary Anti-Aliasing slot displays Off and is disabled during FSR. The renderer needs a single-sample color and depth pair. You can pick SMAA or MSAA again with FSR Off. Other graphics controls still work. A custom combination may appear as Custom in Graphics Presets.
- The output is reconstructed before the main gameplay HUD. Menus and videos can follow the game's usual presentation path. FSR uses camera motion vectors. Moving characters, fine fabric and foliage can still show temporal artifacts. This build has no frame generation.
- The FSR choice is saved separately in `fsr-mode.txt` alongside this launcher. A confirmed menu choice takes precedence over the existing Steam launch default. The game stores its ordinary output resolution in its normal settings. No new fields are added to any save. When launching an old 1504×848 or 1712×960 NVR profile the initial output is restored to 2560×1440.
- The English menu is tested on the Steam executable with SHA-256 `09854c2d45d9a72e66357e72f50cee379bb2eafe35b3d64e5e88f4eddc8613fa` and the matching English UI. The mod creates a temporary executable and an edited private copy of the UI archive on each launch. Btrfs can share unchanged data. Other filesystems may need about 900 MiB for that copy. The files in Steam's installation are left intact. Other UI languages are untested and can lack the new strings.

## Launch behavior

This build uses the scene renderer, the verified High FPS dependency, unlimited rendering and the left Super focus fix. It adds no FPS cap. F11 is the timing plugin's manual fallback for sections where high frame rates affect gameplay. Uncapped simulation parity across the whole game is unverified. Keep the game backed up as you would with other mods.

The launch wrapper uses Bash, coreutils, Python 3, libcrypto.so.3 and the existing Proton and Vulkan installation. A clean install may also need curl for the pinned High FPS dependency. The original test system used a GTX 980 Ti. An unrecognized executable or conflicting local DXGI, D3D11 or input DLL passes through without this renderer.

## Controls for diagnosis

| Optional Steam variable | Effect |
| --- | --- |
| `NIER_FSR_MENU=0` | Disable the Screen modification and restore the old launch-variable path. Use the matching old input size for the legacy FSR path. |
| `NIER_FSR_DIRECT=0` | Restore the two HDR and depth copies. |
| `NIER_FSR_ATTENUATION=0` | Disable the new single-sample lighting optimization. |
| `NIER_FSR_REACTIVE=1` | Try the experimental motion-gated mask. It may add edge noise. Default off. |
| `NIER_KEEP_WINDOW=0` | Disable the left Super minimize guard inside the game. |
| `NIER_FOG=full` | Use full scene resolution for fog. Compact fog trades detail for speed. |
| `NIER_GEOMETRY_CACHE=0` | Stop keeping immutable geometry for reuse. |
| `NIER_KEEP_LAYOUT=0` | Disable persistent render-target layout reuse and delayed 8×/atlas restores (default `63`). |
| `NIER_CPU_OPT=0` | Disable the rigid transform cache, shadow-sector reuse, and BVH last-leaf skip (default `1`). |
| `NIER_CASCADE_FAST=0` | Disable guarded `SAFE9_BOTH` cascade shadow-mask filtering (default `1`; `2` forces `SAFE9` without strip fast path). |
| `NIER_POST_OPT=0` | Disable guarded `R50` LUT reuse, `R14/R15` unit-step AO blur, and `R13` batched LOD0 SSAO rewrites (default `11`). |
| `NIER_SEED_EXT=0` | Disable extended near compact rigid depth-only occluder seeds in `R07` (default `1`). |

For a complete return to the stock game, clear the NVR launcher from Steam launch options. The normal game settings remain in effect. The previous renderer can also be restored separately.

## Verification

Run `./tests/run.sh` for the CPU, shader and launch guard tests. Set `NVR_TEST_EXE` to a matching Steam executable to include the in-memory image and English UI checks. Run `./tests/gpu.sh` for synthetic Vulkan tests on a compatible system. See [the reconstruction notes](temporal/README.md) and [the bridge](bridge/README.md) for the architecture, dependencies and attribution.
