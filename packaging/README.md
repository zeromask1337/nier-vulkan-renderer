# NieR Vulkan Renderer 2.9

An unofficial performance mod for **NieR:Automata on Steam, Linux x86-64 and Proton**. One download includes the Full profile and an experimental MSAA fallback. No native Windows, Game Pass or console build is included.

## Which profile will I get?

| Profile | Who can try it | What changes |
| --- | --- | --- |
| **Full** | At least one compatible Vulkan 1.3+ GPU, matching Steam build, English UI | Custom DXVK, Vulkan scene and lighting work, geometry caching, compact fog, fast 2-pass temporal upscaler (with opt-in AMD FSR 3.1), native-resolution UI, optional high-FPS timing plugin |
| **MSAA** | Linux/Proton users on the same game build with working DXVK and MSAA | One Vulkan layer changes shading on recognized multisample pipelines. Keeps the existing Proton DXVK, menus, resolution and frame limit. No FSR or timing download. |

**Automatic selection** chooses Full if at least one visible hardware GPU passes the Vulkan check, including on multi-GPU systems. If the check fails, the launcher selects MSAA. CPU renderers are excluded. There is no GPU model or driver version restriction.

The same GPU must support all of the following.

- Vulkan 1.3 or newer
- `maxUniformBufferRange >= 65536` (64 KiB)
- `shaderSignedZeroInfNanPreserveFloat32`
- `vulkanMemoryModelDeviceScope`
- `shaderStorageImageExtendedFormats`
- `shaderStorageImageWriteWithoutFormat`

**Full has only been tested in-game on a GeForce GTX 980 Ti with NVIDIA Linux driver 580.196.11.** Other GPUs are untested and experimental. The test system used Proton 11.0-3, Steam Linux Runtime 4, a Core i5-11400F and 32 GB RAM. Steam Deck, Flatpak, multiple monitors and other languages are untested.

Both profiles require the regular 64-bit executable from Steam AppID 524220, build 26534214. They check the executable SHA-256 and skip the mod if the hash differs or a local dinput8.dll, dxgi.dll or d3d11.dll is present. The compatibility executable is unsupported.

## Install

Use desktop Steam with Proton and working Vulkan. Start the unmodified game once, close it, back up your saves and copy your existing Steam Launch Options somewhere safe. Start with no other rendering or timing mods. Use a writable Linux filesystem under your home directory with executable permissions and normal symlink support. Allow at least 1 GiB free for Full. Avoid installing inside the Steam game or Proton folders.

1. Download **NieR-Vulkan-2.9-Proton.zip** and the adjacent **NieR-Vulkan-2.9-SHA256SUMS**. In the download directory run the following.

   ```bash
   sha256sum -c NieR-Vulkan-2.9-SHA256SUMS
   unzip NieR-Vulkan-2.9-Proton.zip
   cd nier-vulkan-2.9
   ```

2. Choose **one** installation method.

   - **Per user, recommended.** Run `bash install.sh`. This checks the manifest, copies the release to `~/.local/share/nier-vulkan-2.9` (or XDG_DATA_HOME) and prints the Steam command. No sudo. Existing installations are preserved.
   - **Portable.** Keep the extracted folder in a permanent location and run `./run.sh --check` there. If permissions were lost, run `chmod u+x *.sh bridge/*.sh bridge/shading/run.sh packaging/check-gpu` first. The check verifies the package and probes the GPU. It does not launch the game.

3. Copy the printed line, including the quotes and literal `%command%`, into **Steam → Library → NieR:Automata → Properties → General → Launch Options**. Replace the previous options for the first test. Example only, use the actual absolute path printed on your system.

   ```sh
   "/absolute/path/to/nier-vulkan-2.9/run.sh" %command%
   ```

4. Start from Steam. To force the MSAA profile even when the GPU check passes, add `NIER_PROFILE=msaa ` before the opening quote. To require Full and pass through to the ordinary Steam command if its GPU check fails, use `NIER_PROFILE=full `. Keep the wrapper path unchanged. Never launch the internal engine or bridge scripts directly.

The launcher requires Bash, GNU coreutils, x86-64 Vulkan, libcrypto.so.3 and a recent C++ runtime. The prebuilt Full layer uses GLIBC_2.34 and CXXABI_1.3.15. Full additionally needs Python 3 and curl for the first uncapped launch. It creates private temporary copies of the game executable and English UI archive, removing them on normal exit. An interrupted launch can leave a hidden `bridge/.run.*` directory. Never share that directory or re-upload a used installation.

## Settings and trade-offs

**Full** starts at Balanced with compact fog and geometry caching. Choose **Settings → Screen → Resolution** for display size and **AMD FSR 3.1** for reconstruction. Confirm Yes to save, or decline or wait for the timeout to revert. The confirmed preset in `fsr-mode.txt` takes precedence over the launcher default. Normal game settings and saves still use their usual location. Legacy NVR inputs of 1504×848 and 1712×960 initially map to 1440p output.

**Temporal reconstruction applies only to 3D gameplay.** By default (`NIER_TEMPORAL=fast`), NVR 2.9 uses a lightweight 2-pass temporal upscaler (fused 1-pass in Native AA) that cuts GPU upscaling cost by 4.4×–6.3× on Maxwell-class GPUs compared to FSR 3.1.4 while reducing VRAM usage and ghosting; prefix `NIER_TEMPORAL=fsr3 ` to switch back to AMD FSR 3.1.4. The title screen, settings and pause menus, and HUD always render at native output resolution without jitter or upscaling. At 2560×1440 with Balanced, for example, the 3D scene renders at 1504×848 while the UI stays at 2560×1440.

| FSR preset | 3D scene at 2560×1440 | 3D scene at 1920×1080 |
| --- | --- | --- |
| Off | 2560×1440 | 1920×1080 |
| Native AA | 2560×1440 | 1920×1080 |
| Quality | 1712×960 | 1280×720 |
| Balanced | 1504×848 | 1136×640 |
| Performance | 1280×720 | 960×540 |
| Ultra Perf. | 848×480 | 640×360 |

Native AA uses all output pixels. Select Off to re-enable the game's regular AA choices. FSR uses camera motion and has no frame generation. Fine fabric, moving characters and foliage may leave trails. Try Quality, Native AA or Off. Compact fog trades detail for speed. Prefix `NIER_FOG=full` to restore full-resolution fog or `NIER_GEOMETRY_CACHE=0` to reduce retained geometry. Use `NIER_KEEP_WINDOW=0` to disable the left Super focus workaround.

**Full defaults to uncapped.** It fetches [Kajcsi's AutomataHighFPS](https://github.com/Kajcsi/AutomataHighFPS/tree/00415427bbb2bb8e4267c4c597374ac6e5a3e3e9) and its INI from a pinned GitHub revision on first use and verifies both SHA-256 values before use. To avoid the download and keep stock timing, prefix the Steam command with `NIER_FPS=stock `. With the plugin active, F11 toggles its 60 FPS fallback. Three patch patterns did not match in testing. Fishing, camera behavior, transitions and other gameplay can be timing-sensitive. Whole-game simulation parity is unverified. External limiters and the compositor can still affect delivery.

**MSAA** needs the game's own MSAA enabled. Try 4× first. It targets excess per-sample shading while retaining multisample coverage. It has no expected benefit with AA Off or SMAA. A different Proton shader compiler may produce no matches. Try `NIER_SHADING=solid` if thin edges or foliage look worse. For diagnosis, temporarily prefix `PROTON_LOG=1 ` and search the Proton log for `NieR per-pixel shading: first pipeline enabled`. A loaded layer alone does not establish a match.

## Full profile controls in 2.9

The following optimizations are enabled by default when their inputs match. Prefix the launch command with an individual setting to isolate a problem.

| Steam variable | Effect |
| --- | --- |
| `NIER_DISTANCE=color` | Restore the 8× R32_SFLOAT distance buffer. The default `depth` reconstructs distance from D24. Coverage and Direct HDR require depth reconstruction and mixed-sample support. |
| `NIER_FAST_AREA=0` | Restore full-screen R18 and R25 resolves. The default `1` restricts the resolve area when the untouched region is known. Packed HDR rounding can differ. |
| `NIER_FOLD_CLEARS=0` | Issue separate clears. Mode `1` folds R02 into R09, R03 into R26 and R04 plus R05 into R17. The default `2` also carries the unread 2048×2048 R32F atlas clear (R01) across Present and drops it on a verified overwrite. |
| `NIER_DR_FAST=0` | Average all eight depth samples. The default `2` uses samples 0 and 1, preserving the eight-sample result for uniform depth. Mode `1` uses sample 0 alone. Mixed-depth edges can differ. |
| `NIER_JOIN_RELEASE=0` | Keep separate release and transition barriers. The default `1` combines eligible adjacent barriers only for the matching Steam game with legacy descriptors. |
| `NIER_R26_FAST=0` | Restore the original compact lighting readers. The default `6` combines guarded distance math and shared constant-buffer divides on material 4 (bit `2`) with a tangent-frame shortcut for indirect lighting (bit `4`). Both Full 8× and Direct HDR support `0`, `2`, `4` and `6`. |
| `NIER_AO_FAST=0` | Restore the original R16 ambient occlusion upsample. The default `1` cancels a common reciprocal for verified inputs. Rounding can differ by one R8 step. |
| `NIER_CONTOUR_FAST=0` | Restore the original contour filter. The default `1` skips unnecessary taps and combines the filter with R50 LUT reuse when enabled and verified. This applies only with `NIER_CONTOUR=1`. Contour remains off by default. |

To restore **v2.8 strict behavior**, put these eight settings before the quoted launcher path in Steam Launch Options. Keep the same graphics settings for both runs. Select FSR Off and 8× MSAA in the game for native 8× testing.

```sh
NIER_DISTANCE=color NIER_FAST_AREA=0 NIER_FOLD_CLEARS=0 NIER_DR_FAST=0 NIER_JOIN_RELEASE=0 NIER_R26_FAST=0 NIER_AO_FAST=0 NIER_CONTOUR_FAST=0 "/absolute/path/to/nier-vulkan-2.9/run.sh" %command%
```

The earlier defaults remain `NIER_KEEP_LAYOUT=63`, `NIER_CPU_OPT=1`, `NIER_CASCADE_FAST=1`, `NIER_POST_OPT=11` and `NIER_SEED_EXT=1`. Set any one to `0` to disable layout reuse, transform caching, the faster cascade filter, the R50/R14/R15/R13 rewrites or extra early depth draws, respectively.

## What was measured?

At Park Ruins (Attraction Sq.) on a GTX 980 Ti with 2560×1440 uncapped output (Core i5-11400F, driver 580.196.11, Proton 11.0-3):

- **Fast 2-pass TAAU vs FSR 3.1.4 (standalone GPU benchmark):** upscaler cost dropped from 4.33 → 0.69 ms (Native AA), 2.80 → 0.62 ms (Quality), 2.52 → 0.56 ms (Balanced), 2.25 → 0.51 ms (Performance), and 1.87 → 0.43 ms (Ultra Perf.).
- **In-game v2.9 (Full 8× MSAA High preset, FSR Off, all 8 new defaults active):** Pooled across interleaved 8-second ABBA windows (`A1-B1-B2-A2`, all switches unset in outer env), native 1440p High 8× MSAA rose from **146.06 → 158.50 FPS** (**+12.44 FPS / +8.52%** over v2.8, **6.25× stock 25.38 FPS**; both pairs improved: `+9.50` and `+15.38 FPS`; peak `159.75 FPS` / `6.30×` stock in B2; mean 6.85 → 6.31 ms, median 6.85 → 6.31 ms, P99 7.98 → 7.44 ms, Render CPU 3.25 → 3.22 ms, Main CPU 1.40 → 1.39 ms, `dxvk-cs` 2.61 → 2.66 ms). On the 100-frame GPU timeline, **Non-R32 GPU time fell −0.639 ms/frame** (`6.786 → 6.147 ms`; `−0.638 ms` dense; Whole frame `7.324 → 6.400 ms`, `−0.924 ms` including `−0.285 ms` R32 effects variance while R32 motion draw 0 remained level at `147.0` vs `147.4 µs`): `R07` early depth **1,124.8 → 775.6 µs (−349.1 µs)** and `R08 → DR` **193.1 → 166.6 µs (−26.5 µs)** via default depth reconstruction (`NIER_DISTANCE=depth`, `NIER_DR_FAST=2`), `R01–R05` standalone clears **100.4 → 0.0 µs (−100.4 µs)** via clear folding and unread-atlas drop (`NIER_FOLD_CLEARS=2`), `R17–R25` skin/area passes **308.6 → 238.0 µs (−70.6 µs net**; `R18+R25+K1+K2` `156.3 → 23.6 µs`, `−132.7 µs`) via cropped skin resolves (`NIER_FAST_AREA=1`), `Barriers` **166.4 → 130.5 µs (−35.9 µs, −2,787 `vkCmdPipelineBarrier2` calls/100f)** via release-barrier coalescing (`NIER_JOIN_RELEASE=1`), `Gaps` **−20.9 µs**, `R26` main shading **1,993.3 → 1,974.0 µs (−19.3 µs; −24.8 µs dense, 10/10 shaders active)** via guarded `d²*rsqrt(d²)` + GI tangent-frame bypass (`NIER_R26_FAST=6`), and `R16` AO upsample **−2.0 µs** (`NIER_AO_FAST=1`). Full 8× `B10G11R11` HDR preserved, zero sample-shading draws (`0/356,512`), zero new gameplay Khronos VVL/SyncVal signatures, and visually indistinguishable lossless 2× crops (pooled B−A RGB shift `(-0.10, -0.08, -0.03) / 255`). Opt-in `NIER_HDR=direct NIER_CONTOUR=0` additionally reached **164.25 FPS (6.47× stock)** in Sweep #4B.
- **In-game v2.8 (strict unmodified 8× MSAA High preset, FSR Off):** Pooled across interleaved 8-second ABBA windows (`A1-B1-B2-A2`, all three optimizations default-on), native 1440p High 8× MSAA rose from **136.81 → 138.50 FPS** (**+1.69 FPS / +1.23%** over v2.7, **5.46× stock 25.38 FPS**; both pairs improved: `+2.25` and `+1.13 FPS`; mean 7.31 → 7.22 ms, median 7.31 → 7.21 ms, P99 8.73 → 8.61 ms, Render CPU 3.36 → 3.34 ms; peak 145.25 FPS / 5.72× stock in Sweep #3B). On the 100-frame GPU timeline, Non-R32 GPU time fell **−0.137 ms/frame** (7.148 → 7.011 ms; −0.149 ms dense; Whole frame −0.434 ms including −0.297 ms R32 animation/effects variance): `R10` shadow mask **314.7 → 216.5 µs (−98.3 µs / −31.2%)** via bit-exact `SAFE9_BOTH` (`NIER_CASCADE_FAST=1`, `130/130` frames, `0` vertex misses), `R07` early depth **−36.0 µs** via 8–9 extra near rigid occluder seeds (`NIER_SEED_EXT=1`), `R50` tone-mapping **−14.5 µs**, `R13` SSAO **−6.4 µs**, and `R14+R15` AO blur **−2.6 µs** primary / **−14.4 µs** dense (`NIER_POST_OPT=11`). Zero sample-shading draws (`0/355,241`), zero differing bits across all offline/GPU bitwise shader suites, and zero new Khronos VVL/SyncVal gameplay diagnostics.
- **In-game v2.7 (strict unmodified 8× MSAA High preset, FSR Off):** Pooled across interleaved 8-second ABBA windows (`A1-B1-B2-A2`), native 1440p High 8× MSAA rose from **129.13 → 137.44 FPS** (**+8.31 FPS / +6.44%** over v2.6, **5.42× stock 25.38 FPS**; mean 7.74 → 7.28 ms, P99 9.24 → 8.73 ms; peak 139.75 FPS in ABBA and 144.13 FPS in Sweep #2), cutting Non-R32 GPU time by **−0.449 ms/frame** (barriers −0.259 ms / −60.3%: `B-U1.1` 143.8 → 1.46 µs, `B-R01.1` 70.2 → 1.46 µs, five 1× resolve barriers 44.8 → 7.3 µs; early depth `R07` −0.127 ms) and CPU time across all three main threads (`dxvk-cs` −0.068 ms, `Render` −0.064 ms, `Main` −0.010 ms) via default-on persistent render-target layout reuse (`NIER_KEEP_LAYOUT=63`, opt-out `=0`) and exact rigid transform caching (`NIER_CPU_OPT=1`, opt-out `=0`). Zero sample-shading draws (`0/354,167`) and zero new Khronos VVL/SyncVal diagnostics.
- **In-game v2.6 (strict unmodified 8× MSAA High preset, FSR Off):** Pooled across 8 untraced 8-second ABBA windows, native 1440p High 8× MSAA rose from **128.31 → 130.75 FPS** (7.79 → 7.65 ms/frame, **5.15× stock 25.38 FPS**; peak 132.50 FPS), cutting GPU pass time by **0.207 ms/frame** (100-frame live timeline: R26 −0.094 ms, C2 probe selection −0.058 ms / −15.99% standalone, R09 shadows −0.050 ms, R07 depth −0.008 ms) and **−154.3 indexed draws/frame** via bit-exact C2 subgroup depth/constant-pair probe optimization, 9 new conservative frustum culling paths with a lazy `Clip::Inside`-gated 32-triangle rigid BVH (0 false positives across 903,831 replayed triangles), decoupled `t12==t19` cube-sample reuse (+68 allowlisted FNV64 hashes, 0/177,042 sample-shading draws), and default-on exact skin scissors (partial resolves were opt-in in v2.6 via `NIER_FAST_AREA=1`).
- **In-game v2.5 (Fast TAAU + render-thread CPU optimizations):** Quality fast reached **173.39 FPS** (5.77 ms mean, 7.83 ms P99, 84.9% GPU busy) versus 151.15 FPS on v2.4 Quality FSR 3.1.4 and 130.53 FPS on 8× MSAA. Render-thread CPU cost fell ~20–30% (4.77 → 3.25–3.35 ms/frame) across persistent constant-buffer mirroring, cached camera matrices, SSE2 transform/lighting culling, lock-free mesh lookup, AVX2 stream tail scanning, constant-buffer full-range fast-path, and borrowed view pointers.

These are single-machine measurements on one hardware configuration, not a cross-GPU guarantee. The fallback profile has no cross-GPU benchmark.

## Rollback and support

Close the game, restore your previous Steam Launch Options and restart. Remove the extracted or installed version directory only when you no longer need its preferences. This leaves Steam, Proton, your saves and any in-game graphics changes in place. To upgrade, use a fresh directory, then switch the Steam command. Avoid copying old dependencies across releases.

For a bug report include your GPU, exact driver, Proton version, game build, language, profile, output resolution, AA or FSR mode, area and steps to reproduce. Redact personal paths from logs. Do not send game binaries, archives, saves or the private launch directory.

[Third-party credits and notices](NOTICES.md) · [Device check source](packaging/check-gpu.cpp)
