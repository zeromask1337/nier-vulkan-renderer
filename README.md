<p align="center">
  <img src="assets/nier-vulkan-renderer.png" width="160" height="160" alt="A NieR machine hand giving a thumbs-up from a puddle of lava">
</p>

<h1 align="center">NieR Vulkan Renderer</h1>

Experimental Vulkan rendering and temporal upscaling for **NieR:Automata** on Linux with Steam and Proton. The project includes a DXVK patch set, Vulkan layers, shaders, a launcher and profiling tools.

**Version 3.3** delivers a **+6.32% cross-zone Full 8× MSAA geomean jump** across all 7 measured outdoor and interior zones (up to **+13.98% in Flooded City**) with zero visible artifacts, zero `dxvk-cs` CPU overhead, and full 8× MSAA HDR (`B10G11R11`) preserved: fixed native-vertical compact volumetric fog (`NIER_FOG=compact` default, opt-out `NIER_FOG=full`) that fills the full scene grid during the vertical pass to eliminate the historical row-720 water-horizon seam, extended zero-tint effect vertex clipping including Flooded City's translucent water/mist triangle lists (`NIER_PARTICLES_EXT=2`, opt-out `=1`/`=0`), guarded `t12==t19` fog-LUT cubemap aliasing on matched effect shaders (`NIER_EFFECT_FOG_ALIAS=1`, opt-out `=0`, `99.96%` hit rate), and full opt-in native 4× MSAA support (`NIER_MSAA=4` with in-game FSR Off + 4× MSAA). In steady-state 7-zone interleaved ABBA testing at native 2560×1440 High (Full 8× MSAA, FSR Off, zero v3.3 env vars) on a GTX 980 Ti, v3.3 lifted 14-scenario pooled FPS from **135.20 → 143.40 FPS (+6.07%)** and geomean from **133.21 → 141.63 FPS (+6.32%, mean P99 −0.50 ms)** — 7-zone geomean **133.63 FPS (+6.29%, 5.05× stock)** still and **150.11 FPS (+6.35%, 5.17× stock)** orbiting — led by Flooded City (**+12.34% still `96.17 → 108.03 FPS`, +13.98% orbit `117.45 → 133.88 FPS`**, P99 `−2.20 ms`, GPU `−1,238 µs/frame`), Forest Kingdom (**+8.56% still / +8.63% orbit `138.19 → 150.11 FPS`**), Pascal's Village (**+8.23% still / +8.36% orbit `128.60 → 139.35 FPS`**), Desert Center (**+7.56% still `144.09 → 154.98 FPS` / +7.14% orbit**), City Ruins Center (**+6.65% still `141.74 → 151.16 FPS` / +5.87% orbit `160.28 → 169.69 FPS`**), and Amusement Park (**+3.40% still `179.74 → 185.84 FPS`**, `6.18×` stock, peak `190.15 FPS`) — with **zero sample-shading draws (`0 / 193,760` 8× draws)**, **zero Khronos VVL/SyncVal errors across 6 zones**, and **7/7 clean locked-camera 8× visual diffs**. With in-game **Settings → Screen → AMD FSR 3.1** (`NIER_TEMPORAL=fast`), v3.3 reaches **140.90–154.41 FPS geomean (5.32×–5.33× stock; +3.10% still / +3.38% orbit over v3.2)** in **Native AA** and **190.35–202.75 FPS geomean (6.99×–7.20× stock; up to 240.84 FPS / 8.34× in Desert and 228.42 FPS / 9.01× in Factory)** in **Quality**. FSR remains Off by default out of the box (set `NIER_TEMPORAL=fsr3` for FidelityFX FSR 3.1). See the [temporal implementation](temporal/) and [third-party notices](packaging/NOTICES.md).

## Build from source

Use a Linux x86-64 environment with Bash, Python 3, a C++20 compiler, Vulkan headers, OpenSSL 3 development files, glslc and SPIRV-Tools. The Windows DXVK bridge also needs MinGW-w64, Meson, Ninja, GNU binutils, curl, bsdtar and patch. Its build script downloads pinned upstream sources and verifies their checksums.

```sh
./build.sh
./bridge/build-layer.sh
./bridge/build.sh "$PWD/bridge/bin"
./run.sh
```

The last command prints the Steam launch option for this checkout. You need your own Steam installation of the game. Back up your saves before testing. Remove the launch option to return to the stock game.

For repeated native builds or CPU tests, install ccache and prefix the command
with `NVR_CCACHE=1`. For example, run `NVR_CCACHE=1 ./tests/run.sh` after
preparing the usual test inputs. Both layers and the C++ tests in that script
can reuse compiled objects. The first run populates the cache. Each run still
generates and validates shaders, links the binaries and executes the tests.
Use an absolute `CCACHE_DIR` if overriding ccache's default directory. Leave
the option unset for independent clean builds.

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

**Native engine checks.** A rebuilt DXVK bridge stages the [optimizer host](bridge/opt/README.md) in the private launch directory. All options default to off. The experimental `NVR_OPT_DEPTH_COPY=1` balances two COM references in the game's depth-copy method. Use `NIER_FSR_MENU=0` for the exact stock executable check. The host rejects a modified Screen menu image. Check the DXGI log for activation and site checks.

**Ordered sprite batching** is experimental and off by default. To try it, rebuild the DXVK bridge and the native layer, then prefix the Steam launcher command with `NIER_SPRITE_BATCH=pack`. The tested configuration uses native 2560×1440, 8× MSAA, FSR Off and `NIER_HDR=full`. The renderer combines up to 16 adjacent compatible sprites in their original blend order. It retains the original draws if a group cannot be rendered safely. Performance varies by scene. Remove the setting or use `off` to disable it.

For diagnosis, `NIER_SPRITE_BATCH=trace` estimates grouping opportunities. `NIER_SPRITE_BATCH=replay` collects groups and executes their original draws. Neither mode submits packed draws.

**Combined particle preset** is independent of sprite batching. Set `NIER_PARTICLE_PRESET=combined` to request both the early alpha test and the UV optimization together with selective half-resolution fog. This sets defaults of `NIER_PARTICLE_WORK=both` and `NIER_PARTICLE_HALF=all`. Individual overrides take precedence. To use the preset with batching, set `NIER_PARTICLE_PRESET=combined NIER_SPRITE_BATCH=pack`.

**Selective half-resolution particles** are experimental and off by default. For the Full profile at native 2560×1440 with 8× MSAA and FSR Off, set `NIER_HDR=full NIER_PARTICLE_WORK=off NIER_PARTICLE_HALF=all` before the launcher command. Keep `NIER_PARTICLES_EXT=2` at its default. This moves only the matched 36-index fog material to a 1280×720 single-sample surface. The game keeps its full-size scene, HUD and other particles. The separate `NIER_FOG` setting controls volumetric fog.

The renderer blends consecutive matching draws together and uses scene depth to reconstruct the edges. Thin objects can lose some mist or show a halo, and texture detail can change. Set `NIER_PARTICLE_HALF=off` or remove the override to restore full-resolution particles. For diagnostics, `first`, `second` and `third` select a single group per rendering scope. The group numbers can change as the camera moves.

With half-resolution particles enabled, `NIER_PARTICLE_COMPOSITE=tiles` skips transparent 16×16 tiles while keeping a filtering border. This option requires geometry shaders. `quad` lets adjacent pixels share depth reads, and `both` enables both experiments. Unsupported configurations fall back to the available features. Use `full` (the default) to restore the full-screen composite.

| Optional Steam variable | Effect |
| --- | --- |
| `NIER_HDR=effects` | Experimental on NVIDIA GPUs with mixed framebuffer samples. At native 2560×1440 with 8× MSAA and FSR Off, keep 8× scene color and depth through lighting. After two frames of dense mist, composite later effects into a single-sample copy of a verified HDR resolve with 8× coverage. Sparse mist or heavy fog sprites return the next frame to full color. Transparent edges and HDR rounding can differ. The default `NIER_HDR=full` keeps multisampled color for effects. |
| `NIER_PARTICLE_WORK=both` | Experimental fragment shader optimizations for matched sprites and fog. Use `alpha` or `grid` to try them separately. The default `off` retains the original shaders. |
| `NIER_FOG=full` | Restore full-resolution volumetric fog (default `compact` renders fog volume and horizontal blur at half width/height while filling the full scene grid vertically; `half` remains available). |
| `NIER_PARTICLES_EXT=0` | Disable extended zero-tint vertex clipping (default `2` clips zero-tint vertices for the three v3.2 particle pairs plus Flooded City's translucent effect triangle lists; `1` limits clipping to the three v3.2 pairs). |
| `NIER_EFFECT_FOG_ALIAS=0` | Disable guarded fog-LUT cubemap aliasing on matched effect shaders (default `1` reuses the fog lookup when `t12` and `t19` share the same view, sampler, and draw state). |
| `NIER_MSAA=4` | Opt-in native 4× MSAA pipeline support at 2560×1440 with in-game FSR Off and 4× MSAA (default `0` leaves the 8× path unchanged). |
| `NIER_SHADING_EXT=0` | Restore the v3.1 8× sample-shading list. Default `2` covers five additional shaders, including the Desert 8× HDR cutout. Mode `1` covers the three solid shaders and `3` enables guarded structural matching. |
| `NIER_R26_EXT=0` | Restore the v3.1 R26 lighting list (default `2` optimizes five additional cross-zone shaders on both 8× MSAA and 1× Fast TAAU; `1` extends 8× MSAA only). |
| `NIER_FSR_OPTS=0` | Restore v3.1 layout and resolution checks (default `1` accepts matching 1× `D24S8` layouts for `R10 C4` and `R16`, and uses fast native pipelines at 1440p plus scene-grid AO pipelines on scaled Fast TAAU). |
| `NIER_SHADOW_SLICE_EXT=0` | Restore v3.1 depth-only shadow slicing (default `1` pairs matching `R32F+D32` shadow atlas quadrants and shares verified `b10` matrices with `R10` and volumetric fog; `2` logs diagnostics only). |
| `NIER_FSR_MENU=0` | Disable the Screen modification and restore the old launch-variable path. Use the matching old input size for the legacy FSR path. |
| `NIER_FSR_DIRECT=0` | Restore the two HDR and depth copies. |
| `NIER_FSR_ATTENUATION=0` | Disable the new single-sample lighting optimization. |
| `NIER_FSR_REACTIVE=1` | Try the experimental motion-gated mask. It may add edge noise. Default off. |
| `NIER_KEEP_WINDOW=0` | Disable the left Super minimize guard inside the game. |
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

For v3.2 defaults, remove any `NIER_MSAA=4` override and prefix the launch command with `NIER_FOG=full NIER_PARTICLES_EXT=1 NIER_EFFECT_FOG_ALIAS=0`.

For v3.1 rendering paths, prefix the launch command with `NIER_FOG=full NIER_EFFECT_FOG_ALIAS=0 NIER_MSAA=0 NIER_SHADING_EXT=0 NIER_R26_EXT=0 NIER_FSR_OPTS=0 NIER_PARTICLES_EXT=0 NIER_SHADOW_SLICE_EXT=0`.

For v3.0 rendering paths, prefix the launch command with `NIER_FOG=full NIER_EFFECT_FOG_ALIAS=0 NIER_MSAA=0 NIER_SHADING_EXT=0 NIER_R26_EXT=0 NIER_FSR_OPTS=0 NIER_PARTICLES_EXT=0 NIER_SHADOW_SLICE_EXT=0 NIER_C2_COARSE=0 NIER_C2_DISPATCH=0 NIER_MOTION_DISCARD=0 NIER_SHADOW_SEAMLESS=0 NIER_CASCADE_FAST=1 NIER_BLOOM_OPT=0`.

For v2.9 rendering paths, prefix the launch command with `NIER_FOG=full NIER_EFFECT_FOG_ALIAS=0 NIER_MSAA=0 NIER_SHADING_EXT=0 NIER_R26_EXT=0 NIER_FSR_OPTS=0 NIER_PARTICLES_EXT=0 NIER_SHADOW_SLICE_EXT=0 NIER_C2_COARSE=0 NIER_C2_DISPATCH=0 NIER_MOTION_DISCARD=0 NIER_SHADOW_SEAMLESS=0 NIER_CASCADE_FAST=1 NIER_BLOOM_OPT=0 NIER_JOIN_RELEASE=1 NIER_SEED_ONCE=0 NIER_WIND_QUERY=0 NIER_SHADOW_SLICE=0 NIER_AO_V3=0 NIER_AO_TAPS=0`.

To restore **v2.8 strict behavior**, prefix the Steam launcher path with:

```sh
NIER_FOG=full NIER_EFFECT_FOG_ALIAS=0 NIER_MSAA=0 NIER_SHADING_EXT=0 NIER_R26_EXT=0 NIER_FSR_OPTS=0 NIER_PARTICLES_EXT=0 NIER_SHADOW_SLICE_EXT=0 NIER_C2_COARSE=0 NIER_C2_DISPATCH=0 NIER_MOTION_DISCARD=0 NIER_SHADOW_SEAMLESS=0 NIER_CASCADE_FAST=1 NIER_BLOOM_OPT=0 NIER_SEED_ONCE=0 NIER_WIND_QUERY=0 NIER_SHADOW_SLICE=0 NIER_AO_V3=0 NIER_AO_TAPS=0 NIER_DISTANCE=color NIER_FAST_AREA=0 NIER_FOLD_CLEARS=0 NIER_DR_FAST=0 NIER_JOIN_RELEASE=0 NIER_R26_FAST=0 NIER_AO_FAST=0 NIER_CONTOUR_FAST=0 "/absolute/path/to/nier-vulkan-3.3/run.sh" %command%
```

For a complete return to the stock game, clear the NVR launcher from Steam launch options. The normal game settings remain in effect. The previous renderer can also be restored separately.

## Verification

To run the CPU, shader and launch guard tests from a source checkout, build the
two native layers and use GNU binutils for the menu payload.

```sh
./build.sh
./bridge/build-layer.sh
NVR_TEST_SOURCE_ONLY=1 ./tests/run.sh
```

This path requires no MinGW toolchain or DXVK downloads. It still checks the
menu payload against its pinned digest and any packaged copy. It skips one
archived route comparison only when both historical captures are absent.
A partial fixture set still fails. Use `./tests/run.sh` for release verification
with `bridge/bin/screen.bin` and both sibling capture directories
(`../nvr22/results/pacing/v197Steer_01` and `../nvr2/results/v193Bmove`).

Set `NVR_TEST_EXE` to a matching Steam executable to include the in-memory image and English UI checks. Run `./tests/gpu.sh` for synthetic Vulkan tests on a compatible system. See [the reconstruction notes](temporal/README.md) and [the bridge](bridge/README.md) for the architecture, dependencies and attribution.
