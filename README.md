# NieR Vulkan Renderer

Experimental Vulkan rendering and temporal upscaling for **NieR:Automata** on Linux with Steam and Proton. The project includes a DXVK patch set, Vulkan layers, shaders, a launcher and profiling tools.

**Version 2.9** adds eight guarded GPU optimizations enabled by default while preserving full 8× MSAA HDR (`B10G11R11`) and PlatinumGames' art direction: default D24 depth reconstruction (`NIER_DISTANCE=depth`, opt-out `=color`), 2-sample depth reconstruction (`NIER_DR_FAST=2`, opt-out `=0`), cropped skin resolves (`NIER_FAST_AREA=1`, opt-out `=0`), render-pass clear folding and unread `R01` atlas clear elision (`NIER_FOLD_CLEARS=2`, opt-out `=0`), adjacent release-barrier coalescing (`NIER_JOIN_RELEASE=1`, opt-out `=0`), guarded `R26` compact lighting math + 48-instruction GI tangent-frame bypass (`NIER_R26_FAST=6`, opt-out `=0`), `R16` AO upsample reciprocal cancellation (`NIER_AO_FAST=1`, opt-out `=0`), and fast fused contour filtering when `NIER_CONTOUR=1` (`NIER_CONTOUR_FAST=1`, opt-out `=0`). In interleaved ABBA testing at native 2560×1440 High (Full 8× MSAA, FSR Off) on a GTX 980 Ti, v2.9 lifted throughput from **146.06 → 158.50 FPS (+12.44 FPS / +8.52%, 6.25× stock 25.38 FPS; peak 159.75 FPS / 6.30× stock in B2; opt-in `NIER_HDR=direct NIER_CONTOUR=0` hit 164.25 FPS / 6.47× stock)**, cut Non-R32 GPU time by **−0.639 ms/frame** (`6.786 → 6.147 ms`; `−0.638 ms` dense; Whole frame `7.324 → 6.400 ms`, `−0.924 ms` including `−0.285 ms` R32 effects variance), eliminated **−2,787 `vkCmdPipelineBarrier2` calls per 100 frames**, and reduced P99 frame intervals (`7.98 → 7.44 ms`) with zero sample-shading draws (`0/356,512`) and zero new gameplay Vulkan validation signatures. Set `NIER_TEMPORAL=fsr3` for FidelityFX FSR 3.1. The in-game menu retains the FSR label for both backends. See the [temporal implementation](temporal/) and [third-party notices](packaging/NOTICES.md).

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
| `NIER_DISTANCE=color` | Restore the 8× R32_SFLOAT distance buffer (default `depth` reconstructs distance from D24). |
| `NIER_FAST_AREA=0` | Restore full-screen R18 and R25 resolves (default `1` crops skin resolves to the tracked region). |
| `NIER_FOLD_CLEARS=0` | Issue separate clears (default `2` folds R02→R09, R03→R26, R04+R05→R17 and lazily drops unread R01 clears; `1` drains R01 each frame). |
| `NIER_DR_FAST=0` | Average all eight depth samples (default `2` uses samples 0 and 1, exact for uniform depth; `1` uses sample 0). |
| `NIER_JOIN_RELEASE=0` | Keep separate release and transition barriers (default `1` coalesces eligible adjacent barriers). |
| `NIER_R26_FAST=0` | Restore original compact lighting readers (default `6` combines guarded `d²*rsqrt(d²)` + shared CB divides on material 4 [bit `2`] and the GI tangent-frame bypass [bit `4`]). |
| `NIER_AO_FAST=0` | Restore original R16 ambient occlusion upsample (default `1` cancels a common reciprocal, ≤ 1 R8 code diff). |
| `NIER_CONTOUR_FAST=0` | Restore original contour filter when `NIER_CONTOUR=1` (default `1` enables early exit + fused R50 LUT reuse; contour remains off by default). |

To restore **v2.8 strict behavior**, prefix the Steam launcher path with:

```sh
NIER_DISTANCE=color NIER_FAST_AREA=0 NIER_FOLD_CLEARS=0 NIER_DR_FAST=0 NIER_JOIN_RELEASE=0 NIER_R26_FAST=0 NIER_AO_FAST=0 NIER_CONTOUR_FAST=0 "/absolute/path/to/nier-vulkan-2.9/run.sh" %command%
```

For a complete return to the stock game, clear the NVR launcher from Steam launch options. The normal game settings remain in effect. The previous renderer can also be restored separately.

## Verification

Run `./tests/run.sh` for the CPU, shader and launch guard tests. Set `NVR_TEST_EXE` to a matching Steam executable to include the in-memory image and English UI checks. Run `./tests/gpu.sh` for synthetic Vulkan tests on a compatible system. See [the reconstruction notes](temporal/README.md) and [the bridge](bridge/README.md) for the architecture, dependencies and attribution.
