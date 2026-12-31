# NieR Vulkan Renderer 3.3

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

Full also stages `nier_engine_opt.dll` in the temporary launch directory. This read-only component reports a single `nier_engine_opt` entry in DXGI logging. It enables zero engine patches, even with `NVR_OPT_STATE_FLUSH=1`. A `hash_mismatch` on the temporary Screen menu image is expected and does not affect rendering. Use `NIER_FSR_MENU=0` to check the stock executable. The package includes no XInput proxy.

## Install

Use desktop Steam with Proton and working Vulkan. Start the unmodified game once, close it, back up your saves and copy your existing Steam Launch Options somewhere safe. Start with no other rendering or timing mods. Use a writable Linux filesystem under your home directory with executable permissions and normal symlink support. Allow at least 1 GiB free for Full. Avoid installing inside the Steam game or Proton folders.

1. Download **NieR-Vulkan-3.3-Proton.zip** and the adjacent **NieR-Vulkan-3.3-SHA256SUMS**. In the download directory run the following.

   ```bash
   sha256sum -c NieR-Vulkan-3.3-SHA256SUMS
   unzip NieR-Vulkan-3.3-Proton.zip
   cd nier-vulkan-3.3
   ```

2. Choose **one** installation method.

   - **Per user, recommended.** Run `bash install.sh`. This checks the manifest, copies the release to `~/.local/share/nier-vulkan-3.3` (or XDG_DATA_HOME) and prints the Steam command. No sudo. Existing installations are preserved.
   - **Portable.** Keep the extracted folder in a permanent location and run `./run.sh --check` there. If permissions were lost, run `chmod u+x *.sh bridge/*.sh bridge/shading/run.sh packaging/check-gpu` first. The check verifies the package and probes the GPU. It does not launch the game.

3. Copy the printed line, including the quotes and literal `%command%`, into **Steam → Library → NieR:Automata → Properties → General → Launch Options**. Replace the previous options for the first test. Example only, use the actual absolute path printed on your system.

   ```sh
   "/absolute/path/to/nier-vulkan-3.3/run.sh" %command%
   ```

4. Start from Steam. To force the MSAA profile even when the GPU check passes, add `NIER_PROFILE=msaa ` before the opening quote. To require Full and pass through to the ordinary Steam command if its GPU check fails, use `NIER_PROFILE=full `. Keep the wrapper path unchanged. Never launch the internal engine or bridge scripts directly.

The launcher requires Bash, GNU coreutils, x86-64 Vulkan, libcrypto.so.3 and a recent C++ runtime. The prebuilt Full layer uses GLIBC_2.34 and CXXABI_1.3.15. Full additionally needs Python 3 and curl for the first uncapped launch. It creates private temporary copies of the game executable and English UI archive, removing them on normal exit. An interrupted launch can leave a hidden `bridge/.run.*` directory. Never share that directory or re-upload a used installation.

## Settings and trade-offs

**Full** starts with FSR Off, compact fog and geometry caching. Choose **Settings → Screen → Resolution** for display size and **AMD FSR 3.1** for reconstruction. Confirm Yes to save, or decline or wait for the timeout to revert. The confirmed preset in `fsr-mode.txt` takes precedence over the launcher default. Normal game settings and saves still use their usual location. Legacy NVR inputs of 1504×848 and 1712×960 initially map to 1440p output.

**Temporal reconstruction applies only to 3D gameplay.** By default (`NIER_TEMPORAL=fast`), NVR 3.3 uses a lightweight 2-pass temporal upscaler (fused 1-pass in Native AA) that cuts GPU upscaling cost by 4.4×–6.3× on Maxwell-class GPUs compared to FSR 3.1.4 while reducing VRAM usage and ghosting; prefix `NIER_TEMPORAL=fsr3 ` to switch back to AMD FSR 3.1.4. The title screen, settings and pause menus, and HUD always render at native output resolution without jitter or upscaling. At 2560×1440 with Balanced, for example, the 3D scene renders at 1504×848 while the UI stays at 2560×1440.

| FSR preset | 3D scene at 2560×1440 | 3D scene at 1920×1080 |
| --- | --- | --- |
| Off | 2560×1440 | 1920×1080 |
| Native AA | 2560×1440 | 1920×1080 |
| Quality | 1712×960 | 1280×720 |
| Balanced | 1504×848 | 1136×640 |
| Performance | 1280×720 | 960×540 |
| Ultra Perf. | 848×480 | 640×360 |

Native AA uses all output pixels. Select Off to re-enable the game's regular AA choices. FSR uses camera motion and has no frame generation. Fine fabric, moving characters and foliage may leave trails. Try Quality, Native AA or Off. Prefix `NIER_FOG=full` for full-resolution fog or `NIER_GEOMETRY_CACHE=0` to reduce retained geometry. Use `NIER_KEEP_WINDOW=0` to disable the left Super focus workaround.

**Full defaults to uncapped.** It fetches [Kajcsi's AutomataHighFPS](https://github.com/Kajcsi/AutomataHighFPS/tree/00415427bbb2bb8e4267c4c597374ac6e5a3e3e9) and its INI from a pinned GitHub revision on first use and verifies both SHA-256 values before use. To avoid the download and keep stock timing, prefix the Steam command with `NIER_FPS=stock `. With the plugin active, F11 toggles its 60 FPS fallback. Three patch patterns did not match in testing. Fishing, camera behavior, transitions and other gameplay can be timing-sensitive. Whole-game simulation parity is unverified. External limiters and the compositor can still affect delivery.

**MSAA** needs the game's own MSAA enabled. Try 4× first. It targets excess per-sample shading while retaining multisample coverage. It has no expected benefit with AA Off or SMAA. A different Proton shader compiler may produce no matches. Try `NIER_SHADING=solid` if thin edges or foliage look worse. For diagnosis, temporarily prefix `PROTON_LOG=1 ` and search the Proton log for `NieR per-pixel shading: first pipeline enabled`. A loaded layer alone does not establish a match.

## New defaults in NVR 3.3

Full starts with `NIER_FSR=off` and `NIER_TEMPORAL=fast`. Put any overrides before the quoted launcher path in Steam Launch Options.

| Default | What it enables | Opt-out |
| --- | --- | --- |
| `NIER_FOG=compact` | Render fog volume and horizontal filtering at half width and height. The vertical pass fills the full scene grid, and reconstruction reads the corresponding even pixels. | `NIER_FOG=full` restores full-resolution fog. `NIER_FOG=half` remains available. |
| `NIER_PARTICLES_EXT=2` | Clip zero-tint effects for the three original shader pairs and a Flooded City triangle list. Both matching fog variants are recognized. Additive effects keep their original pipeline. | `NIER_PARTICLES_EXT=1` limits clipping to the three v3.2 pairs. `NIER_PARTICLES_EXT=0` disables extended clipping. |
| `NIER_EFFECT_FOG_ALIAS=1` | Reuse a fog lookup on two matched effect shaders only when texture slots `t12` and `t19` refer to the same view and the live sampler and draw state match. | `NIER_EFFECT_FOG_ALIAS=0` keeps both lookups. |

**Native 4× MSAA is opt-in.** For the Full profile at 2560×1440, choose **FSR Off** in Screen and **4× MSAA** in Graphics, then prefix the command with `NIER_MSAA=4`. This enables the matching depth, resolve, lighting and effect paths without changing the game's sample count. Leaving the variable unset or setting `NIER_MSAA=0` keeps the existing behavior. The 8× path is unchanged.

To restore the v3.2 defaults, remove any `NIER_MSAA=4` override and use this prefix.

```sh
NIER_FOG=full NIER_PARTICLES_EXT=1 NIER_EFFECT_FOG_ALIAS=0
```

### Other Full profile defaults

| Default | What it enables | Opt-out |
| --- | --- | --- |
| `NIER_SHADING_EXT=2` | Convert four additional 8× sample-shading shaders. Mode `1` covers the three solid shaders. Mode `3` also tries a guarded structural match. | `NIER_SHADING_EXT=0` uses only the v3.1 shader list. |
| `NIER_R26_EXT=2` | Optimize five additional R26 lighting shaders for both 8× MSAA and 1× Fast TAAU. Mode `1` extends only MSAA. The native 4× path requires `NIER_MSAA=4`. | `NIER_R26_EXT=0` restores v3.1 lighting matches. |
| `NIER_FSR_OPTS=1` | Accept matching 1× D24S8 layouts for R10 C4 shadows and R16 upsampling. Scale AO blur and upsampling to the scene size, including Quality at 1712×960. | `NIER_FSR_OPTS=0` restores v3.1 layout and resolution checks. |
| `NIER_SHADOW_SLICE_EXT=1` | With `NIER_SHADOW_SLICE=2`, refresh matching R32F and D32 shadow atlas quadrants together. R10 and volumetric fog reuse the same verified b10 matrices. Mode `2` keeps depth-only slicing and logs diagnostics. | `NIER_SHADOW_SLICE_EXT=0` restores v3.1 depth-only slicing. |

To restore the v3.1 rendering paths, prefix the Steam launch command with the following settings.

```sh
NIER_FOG=full NIER_EFFECT_FOG_ALIAS=0 NIER_MSAA=0 NIER_SHADING_EXT=0 NIER_R26_EXT=0 NIER_FSR_OPTS=0 NIER_PARTICLES_EXT=0 NIER_SHADOW_SLICE_EXT=0
```

## Full profile controls in 3.3

The following optimizations are enabled by default when their inputs match. Prefix the launch command with an individual setting to isolate a problem.

| Steam variable | Effect |
| --- | --- |
| `NIER_DISTANCE=color` | Restore the multisampled R32_SFLOAT distance buffer. The default `depth` reconstructs distance from D24. Coverage and Direct HDR require depth reconstruction and mixed-sample support. |
| `NIER_FAST_AREA=0` | Restore full-screen R18 and R25 resolves. The default `1` restricts the resolve area when the untouched region is known. Packed HDR rounding can differ. |
| `NIER_FOLD_CLEARS=0` | Issue separate clears. Mode `1` folds R02 into R09, R03 into R26 and R04 plus R05 into R17. The default `2` also carries the unread 2048×2048 R32F atlas clear (R01) across Present and drops it on a verified overwrite. |
| `NIER_DR_FAST=0` | Average all four or eight depth samples. The default `2` uses samples 0 and 1, preserving the full average for uniform depth. Mode `1` uses sample 0 alone. Mixed-depth edges can differ. |
| `NIER_JOIN_RELEASE=0` | Keep separate release and transition barriers. Mode `1` uses v2.9 joins. The default `2` also combines eligible adjacent restores. |
| `NIER_SEED_ONCE=0` | Repeat rigid draws already used for early depth. The default `1` skips verified duplicates. |
| `NIER_WIND_QUERY=0` | Draw wind foliage directly. The default `1` uses same-frame visibility queries for the matching 89-instance draw. |
| `NIER_SHADOW_SLICE=0` | Refresh the full shadow atlas. Mode `1` alternates distant slices. The default `2` refreshes the farthest slice less often. |
| `NIER_C2_COARSE=0` | Restore full-resolution tiled lighting (80×80×1 groups). The default `1` shares a top-left sample across each 2×2 block. At depth edges, `2` uses two groups and `3` evaluates all four pixels. |
| `NIER_C2_DISPATCH=0` | Keep the original grid and let unused groups exit in the shader. The default `1` trims matching direct C2 dispatches to 40×40×1. Disabling trimming or coarse lighting removes all four dispatch hooks. |
| `NIER_MOTION_DISCARD=0` | Restore the v3.0 motion blur shader. The default `1` discards stationary pixels early. |
| `NIER_SHADOW_SEAMLESS=0` | Restore the multisample diagonal repair draws and 16-region resolve. The default `1` keeps the single-sample mask on verified direct shadow draws. Pixels along the diagonal can differ. |
| `NIER_CASCADE_FAST=0` | Restore the v2.7 filter. The default `3` uses four aligned reads (C4) with a nine-gather fallback (SAFE9). Mode `1` restores v3.0 with verified native depth. Mode `2` forces SAFE9. |
| `NIER_BLOOM_OPT=0` | Restore the original blur. The default `1` uses an adaptive 7-, 13- or 17-tap filter on the verified bloom shaders and layout. |
| `NIER_AO_V3=0` | Disable linear AO filtering. Mode `1` enables R14/R15, mode `2` enables R16 with full-resolution depth, and the default `3` enables both. |
| `NIER_AO_TAPS=0` | Keep the v2.9 R13 taps. Mode `1` uses 8+1, mode `2` uses 7+1, and the default `3` uses 7+1 with interleaved gradient noise. |
| `NIER_R26_FAST=0` | Restore the original compact lighting readers. The default `6` combines guarded distance math and shared constant-buffer divides on material 4 (bit `2`) with a tangent-frame shortcut for indirect lighting (bit `4`). Both Full 8× and Direct HDR support `0`, `2`, `4` and `6`. |
| `NIER_AO_FAST=0` | Restore the original R16 ambient occlusion upsample. The default `1` cancels a common reciprocal for verified inputs. Rounding can differ by one R8 step. |
| `NIER_CONTOUR_FAST=0` | Restore the original contour filter. The default `1` skips unnecessary taps and combines the filter with R50 LUT reuse when enabled and verified. This applies only with `NIER_CONTOUR=1`. Contour remains off by default. |

The six 3.1 settings above are enabled by default on supported paths. Use exact single digits. Empty or malformed values disable coarse lighting, dispatch trimming, motion discard or bloom when supplied for that switch. Invalid cascade values select mode `1`. As with the other bridge toggles, only an exact `0` disables seamless shadows.

For the v3.0 rendering paths, prefix the launch command with `NIER_FOG=full NIER_EFFECT_FOG_ALIAS=0 NIER_MSAA=0 NIER_SHADING_EXT=0 NIER_R26_EXT=0 NIER_FSR_OPTS=0 NIER_PARTICLES_EXT=0 NIER_SHADOW_SLICE_EXT=0 NIER_C2_COARSE=0 NIER_C2_DISPATCH=0 NIER_MOTION_DISCARD=0 NIER_SHADOW_SEAMLESS=0 NIER_CASCADE_FAST=1 NIER_BLOOM_OPT=0`.

For the v2.9 rendering paths, prefix the launch command with `NIER_FOG=full NIER_EFFECT_FOG_ALIAS=0 NIER_MSAA=0 NIER_SHADING_EXT=0 NIER_R26_EXT=0 NIER_FSR_OPTS=0 NIER_PARTICLES_EXT=0 NIER_SHADOW_SLICE_EXT=0 NIER_C2_COARSE=0 NIER_C2_DISPATCH=0 NIER_MOTION_DISCARD=0 NIER_SHADOW_SEAMLESS=0 NIER_CASCADE_FAST=1 NIER_BLOOM_OPT=0 NIER_JOIN_RELEASE=1 NIER_SEED_ONCE=0 NIER_WIND_QUERY=0 NIER_SHADOW_SLICE=0 NIER_AO_V3=0 NIER_AO_TAPS=0`.

To restore **v2.8 strict behavior**, put these settings before the quoted launcher path in Steam Launch Options. Keep the same graphics settings for both runs. Select FSR Off and 8× MSAA in the game for native 8× testing.

```sh
NIER_FOG=full NIER_EFFECT_FOG_ALIAS=0 NIER_MSAA=0 NIER_SHADING_EXT=0 NIER_R26_EXT=0 NIER_FSR_OPTS=0 NIER_PARTICLES_EXT=0 NIER_SHADOW_SLICE_EXT=0 NIER_C2_COARSE=0 NIER_C2_DISPATCH=0 NIER_MOTION_DISCARD=0 NIER_SHADOW_SEAMLESS=0 NIER_CASCADE_FAST=1 NIER_BLOOM_OPT=0 NIER_SEED_ONCE=0 NIER_WIND_QUERY=0 NIER_SHADOW_SLICE=0 NIER_AO_V3=0 NIER_AO_TAPS=0 NIER_DISTANCE=color NIER_FAST_AREA=0 NIER_FOLD_CLEARS=0 NIER_DR_FAST=0 NIER_JOIN_RELEASE=0 NIER_R26_FAST=0 NIER_AO_FAST=0 NIER_CONTOUR_FAST=0 "/absolute/path/to/nier-vulkan-3.3/run.sh" %command%
```

The earlier defaults remain `NIER_KEEP_LAYOUT=63`, `NIER_CPU_OPT=1`, `NIER_POST_OPT=11` and `NIER_SEED_EXT=1`. Set any one to `0` to disable layout reuse, transform caching, the R50/R14/R15/R13 rewrites or extra early depth draws, respectively.

## What was measured?

Across seven outdoor & interior zones (Amusement Park, City Ruins Center, Desert Center, Flooded City, Forest Kingdom, Pascal's Village, Abandoned Factory) and Park Ruins on a GTX 980 Ti with 2560×1440 uncapped output (Core i5-11400F, driver 580.196.11, Proton 11.0-3):

- **In-game v3.3 (7-zone steady-state ABBA — Full 8× MSAA High preset, FSR Off, all 3 new defaults active with zero v3.3 env vars):** Pooled across steady-state interleaved ABBA windows (`A1-B1-B2-A2`, 6 s per location/motion, 140/140 GPU-guarded windows passed on attempt 1), 14-scenario pooled throughput rose **135.20 → 143.40 FPS (+6.07%)** and geomean rose **133.21 → 141.63 FPS (+6.32%, mean P99 −0.50 ms)**: 7-zone geomean Full 8× MSAA climbed from **125.72 → 133.63 FPS (+6.29%, 5.05× stock 26.45 FPS; P99 9.06 → 8.65 ms)** still and **141.14 → 150.11 FPS (+6.35%, 5.17× stock 29.01 FPS; P99 9.85 → 9.26 ms)** orbiting (`orbit360`), led by Flooded City (**+12.34% still `96.17 → 108.03 FPS`, +13.98% orbit `117.45 → 133.88 FPS`**, P99 `13.14 → 10.94 ms` / −2.20 ms, GPU `−1,238 µs/frame`), Forest Kingdom (**+8.56% still `105.25 → 114.25 FPS`, +8.63% orbit `138.19 → 150.11 FPS`**), Pascal's Village (**+8.23% still `117.26 → 126.91 FPS`, +8.36% orbit `128.60 → 139.35 FPS`**, GPU `−714 µs/frame`), Desert Center (**+7.56% still `144.09 → 154.98 FPS`, +7.14% orbit `140.80 → 150.86 FPS`**), City Ruins Center (**+6.65% still `141.74 → 151.16 FPS`, +5.87% orbit `160.28 → 169.69 FPS`**), and Amusement Park (**+3.40% still `179.74 → 185.84 FPS`**, `6.18×` stock, peak `190.15 FPS`, `+0.86%` orbit `168.58 → 170.03 FPS`). Fixed native-vertical `NIER_FOG=compact` eliminated the historical Flooded City row-720 waterfall seam (`+0.15` vs v3.2 full-fog `+1.20`) with zero `dxvk-cs` CPU overhead (`−0.03` to `+0.05 ms`), while `NIER_PARTICLES_EXT=2` + `NIER_EFFECT_FOG_ALIAS=1` collapsed Flooded City's translucent effect draws (`2,306 → 345 µs`, `99.96%` `t12==t19` fog-LUT alias hit rate). Verified **0 Khronos VVL/SyncVal errors across 6 zones**, **0 / 193,760 8× sample-shading draws**, and **7/7 clean locked-camera 8× visual diffs** (opt-in `NIER_MSAA=4` also included for native 4× MSAA at 1440p). With **Fast TAAU (`NIER_TEMPORAL=fast`, selectable in Settings → Screen → AMD FSR 3.1)**, v3.3 lifted 7-zone **Native AA** geomean to **140.90 FPS (+3.10% still, 5.33× stock) / 154.41 FPS (+3.38% orbit360, 5.32× stock; Forest +9.71% `143.16 → 157.06`, Desert +7.46%, Flooded +6.34%, City Ruins +6.19%)** and **Quality (`1712×960 → 1440p`)** to **190.35 FPS (+1.00% still, 7.20× stock) / 202.75 FPS (+1.18% orbit360, 6.99× stock; Desert 240.84 FPS / 8.34× stock, Factory 228.42 FPS / 9.01× stock, Park 212.27 FPS, Flooded 203.18 FPS)**.
- **In-game v3.2 (7-zone multi-zone expansion — Full 8× MSAA High preset, FSR Off, all 5 new defaults active with zero v3.2 env vars):** Pooled across steady-state interleaved ABBA windows (`A1-B1-B2-A2`, 6 s per location/motion, 140/140 GPU-guarded windows passed on attempt 1), 7-zone geomean Full 8× MSAA rose from **125.72 → 126.85 FPS (+0.90%, 4.80× stock 26.45 FPS; P99 9.05 → 8.98 ms)** still and **140.10 → 142.75 FPS (+1.89%, 4.92× stock 29.01 FPS; P99 9.81 → 9.70 ms)** orbiting (`orbit360`), led by Forest Kingdom orbit (**127.08 → 137.91 FPS / +8.52%**, P99 `11.36 → 10.93 ms`), Amusement Park still (**181.08 → 186.00 FPS / +2.72%**, `6.19×` stock, P99 `6.62 → 6.48 ms`), Pascal's Village orbit (**128.22 → 131.54 FPS / +2.59%**), Abandoned Factory still (**114.69 → 117.11 FPS / +2.10%**), City Ruins Center still (**141.03 → 143.71 FPS / +1.90%**), and Desert Center still (**142.71 → 145.30 FPS / +1.82%**). Eliminated **all remaining 8× sample shading across all 7 zones (`0 / 191,903` 8× draws**: Forest `1,132 → 0`, Pascal `1,128 → 0`, Factory `24 → 0`)**, unlocked paired `R32F+D32` shadow slicing across all volumetric zones (**R09 −81 to −136 µs/frame**), clipped zero-tint particles (**R32E −147 to −762 µs/frame**), kept native 1440p `R12–R16` AO flat (`−0.3 to −3.1 µs`) via dual native/scaled AO pipelines, and verified **0 Khronos VVL/SyncVal errors across 6 zones** with **7/7 clean locked-camera 2× visual diffs** (full-resolution fog stays default). With **Fast TAAU (`NIER_TEMPORAL=fast`, selectable in Settings → Screen → AMD FSR 3.1)**, v3.2 lifted 7-zone **Native AA** geomean to **136.66 FPS (+2.52% still, 5.17× stock; Flooded City +7.90% `105.48 → 113.81`, R10 `−18 to −95 µs`, AO `−23 to −31 µs`) / 149.36 FPS (+1.58% orbit360, 5.15× stock)** and ran **Quality (`1712×960 → 1440p`)** at **188.46–200.38 FPS geomean (6.91×–7.12× stock; Desert 228.80 FPS / 7.92×, Factory 227.59 FPS / 8.98×–9.46×, Park 214.64 FPS, City Ruins 207.14 FPS)**.
- **Fast 2-pass TAAU vs FSR 3.1.4 (standalone GPU benchmark):** upscaler cost dropped from 4.33 → 0.69 ms (Native AA), 2.80 → 0.62 ms (Quality), 2.52 → 0.56 ms (Balanced), 2.25 → 0.51 ms (Performance), and 1.87 → 0.43 ms (Ultra Perf.).
- **In-game v3.1 (Full 8× MSAA High preset, FSR Off, all 6 new defaults active with zero v3.1 env vars):** Pooled across interleaved 8-second ABBA windows (`A1-B1-B2-A2`), native 1440p High 8× MSAA rose from **165.63 → 182.06 FPS** (**+16.44 FPS / +9.93%** over v3.0, **7.18× stock 25.38 FPS**; both pairs improved: `+14.00` and `+18.88 FPS`; peak `182.63 FPS` / `7.20×` stock in B1 and `185.25 FPS` / `7.30×` stock in Sweep #6; mean 6.04 → 5.49 ms, median 5.99 → 5.45 ms, P99 8.14 → 7.11 ms / −1.03 ms smoother, Render CPU 3.47 → 3.47 ms, Main CPU 1.44 → 1.43 ms, `dxvk-cs` CPU 2.76 → 2.77 ms). On the 100-frame GPU timeline, **Non-R32 GPU time fell −0.414 ms/frame** (`5.728 → 5.314 ms` mean / `−0.408 ms` P50; `−0.405 ms` dense; Whole frame `6.516 → 5.856 ms`, `−0.661 ms` including `−0.246 ms` R32 reduction): `C2` tiled GI probe selection **339.5 → 117.1 µs (−222.3 µs)** and `R26` main shading **1,950.3 → 1,897.8 µs (−52.5 µs)** via 2×2 coarse probe layout with trimmed `40×40×1` dispatches (`NIER_C2_COARSE=1 NIER_C2_DISPATCH=1`, 298 readers, 0 fallbacks; edge-fallback `=2`/`=3` and full-res `=0` available), `R10+R11+X1` shadow chain **307.0 → 179.2 µs (−127.8 µs)** via aligned 4-read cascade (`NIER_CASCADE_FAST=3`, `R10` `215.3 → 179.2 µs`) and seamless direct single-sample shadows (`NIER_SHADOW_SEAMLESS=1`, removing all 16 `R11` repair draws and explicit `X1` resolves, **−3.59 `vkCmdPipelineBarrier2` calls/frame** `67.72 → 64.13`), dense `R32` motion draw 0 **147.3 → 105.5 µs (−41.8 µs)** via stationary-pixel early discard (`NIER_MOTION_DISCARD=1`), and adaptive 7/13/17-tap bloom blur (`NIER_BLOOM_OPT=1`, 780/780 draws active, `25.9 → 23.2 µs` dense / `25.9 → 22.8 µs` primary P50). Full 8× `B10G11R11` HDR preserved, zero sample-shading draws (`0/518,774`), zero residual GPU ticks (`0/260`), zero Khronos VVL/SyncVal errors or SyncVal hazards (verified in Sweep #6 VVL run with all 6 features active), and visually indistinguishable lossless 2× comparison crops across silhouettes, GI, grass/haze, shadows, and the `9x+16y=23040` diagonal.
- **In-game v3.0 (Full 8× MSAA High preset, FSR Off, all 6 new defaults active with zero v3.0 env vars):** Pooled across interleaved 8-second ABBA windows (`A1-B1-B2-A2`), native 1440p High 8× MSAA rose from **152.13 → 169.44 FPS** (**+17.31 FPS / +11.38%** over v2.9, **6.68× stock 25.38 FPS**; both pairs improved: `+11.75` and `+22.88 FPS`; peak `172.50 FPS` / `6.80×` stock in B2; mean 6.57 → 5.90 ms, median 6.54 → 5.87 ms, P99 8.06 → 7.37 ms / −0.69 ms smoother, `dxvk-cs` CPU 2.79 → 2.78 ms, Main CPU 1.45 → 1.43 ms, Render CPU 3.44 → 3.47 ms). On the 100-frame GPU timeline, **Non-R32 GPU time fell −0.694 ms/frame** (`6.435 → 5.740 ms` mean, `−0.620 ms` P50; `−0.705 ms` dense; Whole frame `6.932 → 6.099 ms`, `−0.832 ms` including `−0.138 ms` R32 variance): `R09` shadow atlas **550.2 → 265.6 µs (−284.5 µs)** via temporal cascade slicing with paired R10 matrix latching (`NIER_SHADOW_SLICE=2`, exact `100/100/50/25` C0/C1/C2/C3 cadence & partial clears), `R07` early depth **812.4 → 666.0 µs (−146.4 µs)** via stateless duplicate-seed elision (`NIER_SEED_ONCE=1`, 130/130 unsplit prefixes, −23.14 logical draws/frame), `R26` main shading **2,102.6 → 1,995.5 µs (−107.1 µs)** via same-frame wind visibility queries (`NIER_WIND_QUERY=1`, 130/130 indirect draws), `R13–R16` AO stack **−112.6 µs mean / −131.1 µs P50** (`R13` **295.2 → 223.8 µs / −71.4 µs P50** via 7+1 IGN `NIER_AO_TAPS=3`, `R14+R15` **74.3 → 39.6 µs / −34.7 µs P50** via 4-tap bilinear blur + `R16` **107.7 → 82.8 µs / −25.0 µs P50** via full-depth bilinear upsample `NIER_AO_V3=3`), and **−15.62 `vkCmdPipelineBarrier2` calls/frame** (`83.46 → 67.84`, `−17.03` dense) via extended barrier coalescing (`NIER_JOIN_RELEASE=2`). Full 8× `B10G11R11` HDR preserved, zero sample-shading draws (`0/354,094`), zero residual GPU ticks (`0/260`), zero Khronos VVL/SyncVal gameplay errors or SyncVal hazards (verified in Sweep #5C VVL run with all 6 features active), and visually indistinguishable lossless 2× comparison crops.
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
