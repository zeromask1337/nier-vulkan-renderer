# NieR Vulkan Renderer 2.2 preview for Proton

This experimental renderer targets the regular 64-bit Steam build of NieR:Automata. It uses a modified DXVK bridge and two Vulkan layers on Linux. It can render the 3D scene at native resolution or reconstruct it to 2560×1440 with AMD FidelityFX Super Resolution 3.1.4. The FSR path renders the gameplay HUD at display resolution. There is no frame generation.

**Tested target** — Steam app 524220, build 26534214, Proton 11.0-3, GTX 980 Ti 6 GB, NVIDIA 580.196.11, 2560×1440 desktop. The device-specific passes are gated to this GPU and driver combination. Keep your original launcher available. A different card, driver, game binary or output size needs new compatibility testing. This is a Proton build. The bundled bridge depends on Linux Vulkan layers.

## Preview changes

This package is optional. It includes the left Super fix from 2.1.1. Set `NIER_KEEP_WINDOW=0` for the older minimize behavior. Only the game window receives this change. Steam, desktop bindings and saves stay separate.

- To try the experimental anti-trailing filter, add `NIER_FSR_REACTIVE=1` before the path in the Balanced example. This weakens FSR history where camera motion and a local luminance discrepancy coincide. It does not change cloth physics. It can trade trails for a noisier edge. The default is off.
- Six intermediate FSR compute dependencies now use compute-only stage masks. Imports, history clears and output handoff retain full synchronization.
- The experimental `NIER_COMPANIONS=1` also requires `NIER_GEOMETRY_CACHE=1`. It can retain up to another 80 MiB of payload each in host and device storage. It reduces repeat uploads but showed no reliable frame-time improvement. Leave it off for play.
- To return to your previous renderer, restore its complete Steam launch line. No installer is needed to remove this version. Optional GPU tests run with `bash tests/gpu.sh` on a supported Vulkan system.

The benchmark numbers below describe earlier 2.1 tests. They do not predict performance on another PC or guarantee a 120 FPS minimum.

## Install alongside your existing setup

1. Extract the entire player ZIP into a new directory outside the game and Proton folders. The top-level directory inside the ZIP is `nier-vulkan-2.2-preview`. The examples assume you extracted it under `$HOME/.local/share`.
2. Run `sha256sum --check SHA256SUMS` from the extracted directory. Run `./bridge/setup-highfps.sh` for the separate [AutomataHighFPS timing dependency](https://github.com/Kajcsi/AutomataHighFPS/tree/00415427bbb2bb8e4267c4c597374ac6e5a3e3e9). It downloads two files from the pinned upstream revision, checks SHA-256 and caches them locally. Neither file ships in this ZIP.
3. Save your existing Steam launch options. Run `./run.sh` with no arguments to print the correct quoted absolute path. Replace the old Steam line with one of the following options, using the path you just printed. **Use one launcher at a time.** Local `dxgi.dll`, `d3d11.dll` or `dinput8.dll` overrides cause the launcher to hand control back to your existing setup.
4. Set Proton 11.0-3 and use fullscreen. Under Settings → Screen start with High, set V-Sync off, then apply the resolution and anti-aliasing for the chosen profile. Let the game save its own graphics preferences. Restart after changing profiles.

### FSR Balanced for the 120 FPS target

```sh
NIER_FSR=balanced NIER_FOG=compact NIER_GEOMETRY_CACHE=1 "/absolute/path/to/nier-vulkan-2.2-preview/run.sh" %command%
```

Set the in-game resolution to **1504×848** and Anti-Aliasing to **Off**. The bridge adds the selected internal size to the game's menu and keeps the fullscreen output at 2560×1440. Seeing the lower value in the menu is expected. With MSAA disabled the game displays **Custom**. Our runs kept 16× texture filtering, blur on, shadows High, effects High, ambient occlusion on, global illumination High and FidelityFX CAS off.

| Steam variable | Game resolution | Anti-aliasing | Fullscreen output |
|---|---:|---|---:|
| `NIER_FSR=quality` | 1712×960 | Off | 2560×1440 |
| `NIER_FSR=balanced` | 1504×848 | Off | 2560×1440 |
| `NIER_FSR=performance` | 1280×720 | Off | 2560×1440 |

The game and selected mode must agree. **A scaled window alone does not confirm FSR.** Add `PROTON_LOG=1` before the Steam line for one diagnostic run. In `$HOME/steam-524220.log`, check for `NVR FSR 3.1.4`, the chosen input size, `to 2560x1440`, and increasing `dispatch` and `presents` counts. The log prints during frame recording, so presents normally trails the dispatch count by one. Remove the logging option after diagnosis. Check the actual fullscreen frequency in the same log.

### Changes in 2.1

The bridge reports completed geometry uploads at ordinary submission boundaries. It also keeps up to 128 MiB of eligible idle staging memory for 90 seconds and copies mesh positions in one pass. Three scene optimizations now recognize the smaller single-sample FSR targets. They skip provably irrelevant lights on supported materials, draw selected occluders early with the correct temporal jitter, and filter fog on the chosen grid.

The recommended line above opts into two more changes. Remove `NIER_FOG=compact` for full-resolution fog at the internal scene size. Remove `NIER_GEOMETRY_CACHE=1` if VRAM is tight, or if you see streaming problems. The game still uses the normal asset files.

| Option | Default | Effect |
|---|---|---|
| `NIER_GEOMETRY_CACHE=1` | Off | Reuse immutable vertex and index data only after every byte matches. The pool can retain up to 160 MiB of buffer payload and 160 MiB of CPU snapshots. It clears on a failed VRAM headroom check. |
| `NIER_FOG=compact` | Full | Shade and filter the fog volume at half width and half height, then reconstruct it. Haze and thin edges can change. |
| `NIER_STREAMING=0` | On | Restore the previous upload completion and staging lifetime rules and disable buffer reuse. The one-pass mesh copy remains. |
| `NIER_FSR_LIGHTING=0` | On | Disable the added FSR light-list optimization. |
| `NIER_FSR_DEPTH=0` | On | Disable the added FSR early depth draws. |
| `NIER_FSR_FOG=0` | On | Disable both FSR fog extensions. |
| `NIER_FSR_BATCH=1` | Off | Experimental. Defer weak submission hints below 40 command stream chunks when a gameplay camera was recently recognized. This can increase synchronization waits. |

### Native options

| Profile | Prefix before the quoted launcher | Resolution and AA |
|---|---|---|
| Standard NVR 2.1 | none | 2560×1440, MSAA 8× |
| Optimized coverage | `NIER_FOG=compact NIER_HDR=direct` | 2560×1440, MSAA 8× |
| Native single sample | none | 2560×1440, AA Off |

The optimized profile preserves the multisampled depth and coverage tests. It reconstructs distance from the stored depth, runs fog at half width and half height, and uses a single HDR color sample for eligible draws. It can change fine edges, specular highlights and fog. For independent tests use `NIER_DISTANCE=depth` for depth reconstruction or `NIER_FOG=compact` for fog. `NIER_HDR=direct` enables depth reconstruction automatically. Leave the native HDR and distance overrides unset with FSR. Compact fog works on both paths in 2.1.

### Disabling and recovery

Set the game back to 2560×1440 **before** removing the FSR option. Restore your previous Steam launch line to completely bypass this package. Relaunch the game. You can delete the extracted directory after the game exits. There is no installer in the Steam directory. The launcher creates a temporary local copy of the supported executable and links game data for that run. It never writes save files or changes global driver settings. Normal in-game saves and preferences remain under the game's control.

The launcher defaults to unlimited rendering. `NIER_FPS=stock` skips the separate timing plugin and restores game-controlled timing. Disabling only the scene layers with `NIER_VK_RENDERER=off` still leaves the older DXVK bridge. Remove the Steam launcher for a full rollback.

**Known limits** — The FSR implementation tracks camera movement. Independently animated objects, foliage, particles and transparencies can trail or shimmer. In-game blur remains active when selected. The character motion-blur buffer is unsuitable for complete signed object motion. The renderer does not guarantee frame pacing in every area or correct gameplay speed for every mechanic above 60 FPS. Tests cover a city route and several camera positions, menus and loading. A full story playthrough, every boss, all cutscenes and every camera transition remain unverified.

See [the reconstruction notes](temporal/README.md) for build and integration details. The separate validation archive contains the measured frame logs, replay summaries, report and reproduction commands.
