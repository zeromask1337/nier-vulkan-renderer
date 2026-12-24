# NieR Vulkan Renderer

Experimental Vulkan rendering and temporal upscaling for **NieR:Automata** on Linux with Steam and Proton. The project includes a DXVK patch set, Vulkan layers, shaders, a launcher and profiling tools.

**Version 3.1** adds six guarded GPU & layer optimizations enabled by default while preserving full 8× MSAA HDR (`B10G11R11`) and PlatinumGames' art direction: 2×2 coarse tiled GI probe selection with trimmed `40×40×1` compute dispatches (`NIER_C2_COARSE=1 NIER_C2_DISPATCH=1`, edge-fallback `=2`/`=3`, full-res opt-out `=0`), early stationary-pixel `discard` in `R32` motion blur (`NIER_MOTION_DISCARD=1`, opt-out `=0`), seamless direct single-sample shadow masks skipping the 16 `R11` diagonal repair draws and `X1` resolve (`NIER_SHADOW_SEAMLESS=1`, opt-out `=0`), aligned 4-read cascade shadow filtering with `SAFE9` fallback (`NIER_CASCADE_FAST=3`, v3.0 `=1`, `SAFE9` `=2`, v2.7 `=0`), and bit-exact adaptive 7/13/17-tap bloom blur (`NIER_BLOOM_OPT=1`, opt-out `=0`). In interleaved ABBA testing at native 2560×1440 High (Full 8× MSAA, FSR Off) on a GTX 980 Ti with zero v3.1 environment variables set, v3.1 lifted pooled throughput from **165.63 → 182.06 FPS (+16.44 FPS / +9.93%, 7.18× stock 25.38 FPS; both pairs improved: +14.00 and +18.88 FPS; peak 182.63 FPS in B1 and 185.25 FPS / 7.30× stock in Sweep #6)**, slashed P99 frame intervals by **−1.03 ms** (`8.14 → 7.11 ms`), cut Non-R32 GPU time by **−0.414 ms/frame** (`5.728 → 5.314 ms`; Whole frame `6.516 → 5.856 ms`, `−0.661 ms`: `C2` `−222.3 µs`, `R26` `−52.5 µs`, `R10+R11+X1` `−127.8 µs`, dense `R32` motion draw 0 `−41.8 µs`, barriers `67.72 → 64.13`), and kept CPU flat (`Render` `3.47 → 3.47 ms`, `Main` `1.44 → 1.43 ms`, `dxvk-cs` `2.76 → 2.77 ms`) — with zero sample-shading draws (`0/518,774`), zero residual GPU ticks (`0/260`), zero Khronos VVL/SyncVal errors or SyncVal hazards, and visually indistinguishable lossless 2× comparison crops. FSR remains Off by default out of the box (select Native AA/Quality/Balanced anytime in **Settings → Screen → AMD FSR 3.1**; set `NIER_TEMPORAL=fsr3` for FidelityFX FSR 3.1). See the [temporal implementation](temporal/) and [third-party notices](packaging/NOTICES.md).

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
| `NIER_CASCADE_FAST=0` | Restore the v2.7 filter (default `3` uses aligned 4-read `C4` with `SAFE9` fallback; `1` restores v3.0 `SAFE9_BOTH`; `2` forces `SAFE9`). |
| `NIER_C2_COARSE=0` | Restore full-resolution tiled lighting (`80×80×1` groups; default `1` shares a 2×2 top-left sample; `2` uses 2-group depth-edge fallback; `3` evaluates all 4 edge pixels). |
| `NIER_C2_DISPATCH=0` | Keep the `80×80×1` grid and let unused groups exit in the shader (default `1` trims matching direct C2 dispatches to `40×40×1`). |
| `NIER_MOTION_DISCARD=0` | Restore the v3.0 motion blur shader (default `1` discards stationary pixels early in `R32`). |
| `NIER_SHADOW_SEAMLESS=0` | Restore the 8× diagonal `R11` repair draws and `X1` 16-region resolve (default `1` keeps the direct single-sample shadow mask). |
| `NIER_BLOOM_OPT=0` | Restore the original bloom blur (default `1` uses a bit-exact adaptive 7/13/17-tap filter). |
| `NIER_POST_OPT=0` | Disable guarded `R50` LUT reuse, `R14/R15` unit-step AO blur, and `R13` batched LOD0 SSAO rewrites (default `11`). |
| `NIER_SEED_EXT=0` | Disable extended near compact rigid depth-only occluder seeds in `R07` (default `1`). |
| `NIER_DISTANCE=color` | Restore the 8× R32_SFLOAT distance buffer (default `depth` reconstructs distance from D24). |
| `NIER_FAST_AREA=0` | Restore full-screen R18 and R25 resolves (default `1` crops skin resolves to the tracked region). |
| `NIER_FOLD_CLEARS=0` | Issue separate clears (default `2` folds R02→R09, R03→R26, R04+R05→R17 and lazily drops unread R01 clears; `1` drains R01 each frame). |
| `NIER_DR_FAST=0` | Average all eight depth samples (default `2` uses samples 0 and 1, exact for uniform depth; `1` uses sample 0). |
| `NIER_JOIN_RELEASE=0` | Keep separate release and transition barriers (`=1` uses v2.9 joins; default `2` also combines eligible adjacent restores). |
| `NIER_SEED_ONCE=0` | Repeat rigid draws already used for early depth (default `1` skips verified duplicates in `R07`). |
| `NIER_WIND_QUERY=0` | Draw wind foliage directly (default `1` uses delayed same-frame visibility queries for the matching 89-instance draw). |
| `NIER_SHADOW_SLICE=0` | Refresh the full shadow atlas every frame (`=1` alternates C2/C3; default `2` refreshes C2 every 2nd and C3 every 4th frame with paired R10 matrices). |
| `NIER_AO_V3=0` | Disable linear AO filtering (`=1` enables R14/R15 LIN4, `=2` enables full-depth R16 upsample; default `3` enables both). |
| `NIER_AO_TAPS=0` | Restore v2.9 R13 taps (`=1` uses 8+1, `=2` uses 7+1; default `3` uses 7+1 with interleaved gradient noise). |
| `NIER_R26_FAST=0` | Restore original compact lighting readers (default `6` combines guarded `d²*rsqrt(d²)` + shared CB divides on material 4 [bit `2`] and the GI tangent-frame bypass [bit `4`]). |
| `NIER_AO_FAST=0` | Restore original R16 ambient occlusion upsample (default `1` cancels a common reciprocal, ≤ 1 R8 code diff). |
| `NIER_CONTOUR_FAST=0` | Restore original contour filter when `NIER_CONTOUR=1` (default `1` enables early exit + fused R50 LUT reuse; contour remains off by default). |

For v3.0 rendering paths, prefix the launch command with `NIER_C2_COARSE=0 NIER_C2_DISPATCH=0 NIER_MOTION_DISCARD=0 NIER_SHADOW_SEAMLESS=0 NIER_CASCADE_FAST=1 NIER_BLOOM_OPT=0`.

For v2.9 rendering paths, prefix the launch command with `NIER_C2_COARSE=0 NIER_C2_DISPATCH=0 NIER_MOTION_DISCARD=0 NIER_SHADOW_SEAMLESS=0 NIER_CASCADE_FAST=1 NIER_BLOOM_OPT=0 NIER_JOIN_RELEASE=1 NIER_SEED_ONCE=0 NIER_WIND_QUERY=0 NIER_SHADOW_SLICE=0 NIER_AO_V3=0 NIER_AO_TAPS=0`.

To restore **v2.8 strict behavior**, prefix the Steam launcher path with:

```sh
NIER_C2_COARSE=0 NIER_C2_DISPATCH=0 NIER_MOTION_DISCARD=0 NIER_SHADOW_SEAMLESS=0 NIER_CASCADE_FAST=1 NIER_BLOOM_OPT=0 NIER_SEED_ONCE=0 NIER_WIND_QUERY=0 NIER_SHADOW_SLICE=0 NIER_AO_V3=0 NIER_AO_TAPS=0 NIER_DISTANCE=color NIER_FAST_AREA=0 NIER_FOLD_CLEARS=0 NIER_DR_FAST=0 NIER_JOIN_RELEASE=0 NIER_R26_FAST=0 NIER_AO_FAST=0 NIER_CONTOUR_FAST=0 "/absolute/path/to/nier-vulkan-3.1/run.sh" %command%
```

For a complete return to the stock game, clear the NVR launcher from Steam launch options. The normal game settings remain in effect. The previous renderer can also be restored separately.

## Verification

Run `./tests/run.sh` for the CPU, shader and launch guard tests. Set `NVR_TEST_EXE` to a matching Steam executable to include the in-memory image and English UI checks. Run `./tests/gpu.sh` for synthetic Vulkan tests on a compatible system. See [the reconstruction notes](temporal/README.md) and [the bridge](bridge/README.md) for the architecture, dependencies and attribution.
