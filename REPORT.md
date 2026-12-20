# NVR 2.3 — Separate display and FSR controls

On this Steam build, **Settings → Screen → AMD FSR 3.1** now has its own six-value selector. The Resolution menu contains display sizes. To use every pixel of a 2560×1440 output, select Native AA. Quality renders a 1712×960 scene at that output. Balanced preserves the tested 1504×848 input with a 2560×1440 output. Neither mode sets the monitor to its input grid.

[FSR selector at 1440p](results/menu/screen-1440p.png) · [Resolution selector with Quality active](results/menu/resolution.png) · [User guide](README.md)

## Live verification

I used a private Proton prefix, 144 Hz Gamescope display, audio sink and copy of the user's settings. The first launch used the existing Balanced profile. The second used a copy of the staged player with the first session's saved preferences. The regular Steam launch still requests Balanced.

| Display output | Off | Native AA | Quality | Balanced | Performance | Ultra Perf. |
| --- | --- | --- | --- | --- | --- | --- |
| 2560×1440 | 2560×1440 | 2560×1440 | 1712×960 | 1504×848 | 1280×720 | 848×480 |
| 1920×1080 | 1920×1080 | 1920×1080 | 1280×720 | 1136×640 | 960×540 | 640×360 |

The cells are observed scene sizes. For each FSR cell I verified the actual gameplay presentation, beyond the selection and creation of a device buffer. With Off the game used native sizing and retired temporal reconstruction. Across 108 fullscreen mode settings the only requested scanout sizes were those two display outputs at 144 Hz. That count includes repeated requests during individual transitions.

- I changed just the display resolution in each direction while retaining Quality and while returning Balanced from 1080p to 1440p. I also switched between Native AA and Off without changing the device dimensions.
- I rejected a change from Off to Quality and let an attempted change from Ultra Performance to Balanced time out. Both restored the previous device size and preference. A confirmed 1080p Quality choice survived a full restart over the Balanced launch default. The private settings file differed from its starting copy at just the four bytes encoding the two dimensions. The last private session returned to 1440p Balanced.
- One failed prototype temporarily requested a scene-sized monitor mode during switches. The final player keeps output and scene lookups separate, including while the old swapchain is retired. Another prototype bypassed temporal reconstruction at 1:1. The final player retains its composition draw in this case.
- [First session](results/menu/renderer-228.log) and [restart](results/menu/renderer-228r.log) contain filtered renderer logs. Run `python3 -B tests/verify_gameplay.py` from this directory. The earlier 227 log is retained only to diagnose the superseded switching behavior.

## How the menu works

The first approach used the game's resolution enumeration as a shortcut because the old launcher read the desired scene size from that slot. It made a rendering choice look like a monitor setting. That implementation has been removed.

The launcher verifies the original executable hash and the menu payload before adding a new row and an independent option handler to a launch-private copy. The Screen table now has 16 rows, with all original controls preserved. It uses the game's own navigation, confirmation, timeout and scrolling. A read/execute section carries the new code, with writable state in separate reserved space. Eight extra English messages are inserted in a private copy of the UI archive, using the existing font glyphs. The [MCD format reference](https://github.com/WoefulWolf/Automata_MCD_Patcher) informed the message-table work. No game assets or executables are part of the player update.

The settings record holds the output size. The device sees the aligned scene size. DXGI selects the display mode separately. On confirmation, the preset name is atomically saved beside the launcher in `fsr-mode.txt`. A 1504×848 or 1712×960 legacy profile is interpreted as 1440p output during startup. The previous player directory is kept as a rollback copy. Steam launch options and saved graphics files are left untouched during installation. While FSR is active, ordinary antialiasing is disabled to keep single-sample color and depth. Selecting Off restores access to the game's antialiasing control.

The tested interface is English, fullscreen, keyboard controls, regular Steam executable and Proton 11 on a GTX 980 Ti. Other languages, resolutions, refresh rates, windowed modes, controllers and multi-monitor transitions have less or no live coverage. The menu supports arbitrary display sizes from the game's list, with device and resource limits still applying. No guarantee is made for every combination.

## The GPU experiments

I measured the four recommended changes at the southern overlook, with FSR Balanced at 1440p, compact fog and geometry caching. Each comparison alternated variants inside one diagnostic process, using short warmed windows and boundary-only NVML sampling. There was no renderer compilation, thermal throttling or NVML polling in the retained timing windows. The scene was stationary, with small camera motion and ongoing game animation. The baseline already included earlier renderer work.

| Experiment | First test, mean ms saved | Follow-up, mean ms saved | Decision |
| --- | ---: | ---: | --- |
| Skip additional depth seed | 0.00063 | — | Keep current behavior |
| Simplify depth shaders | −0.05100 | — | Exclude |
| Sample HDR and depth directly | 0.10267 | 0.12575 | Enable with copy fallback |
| Single-sample lighting attenuation with direct inputs active | 0.08252 | 0.05849 | Enable on matching pipelines |
| Combined change versus control | 0.12800 | Won 6 of 6 pairs | Keep both |

The independent numbers cannot be added. In the combined test, 12 windows of about 6.1 seconds yielded **4,900 control and 4,986 treatment frames**. Mean throughput went from **134.02 to 136.36 FPS** and mean frame time from 7.46149 to 7.33349 ms. P99 went from **8.705 to 8.541 ms**, and frames over 8.333 ms fell from 2.41% to 1.52%. This is evidence for a mean improvement at that viewpoint. It does not demonstrate uninterrupted 120 FPS. Individual lighting trials had mixed effects on the tail. The mask switches, logging and diagnostic counters add overhead. These are development comparisons, separate from the final player menu checks. There was no new moving A/B.

Recompute with `python3 -B lab/compare_stationary.py results/south/*`. [The combined run](results/south/v218Both/summary.csv) and [the lab guide](lab/README.md) include order, window details and procedure.

### Image and synchronization checks

The direct path avoids two full scene copies by sampling compatible HDR and R32 views. An immutable descriptor snapshot is retained with the command list until completion. The previous path remains a fallback. The Vulkan tests compared motion, depth and HDR across reset, replacement and fallback. The six tested size pairs gave bit-identical direct and copied inputs under synchronization validation. These included full-size AA, two different output sizes sharing the same 1280×720 input, and Ultra Performance.

For the lighting change, RenderDoc replay compared the HDR attachment with and without the shader rewrite. All four comparisons were byte-identical across 25 replaced shader variants per replay. Marker controls changed at least 1.22 million pixels apiece. The new paired-layout replays restored the corresponding compute writers and lighting readers. These checks cover captured frames, not all surfaces or time-dependent effects.

[Road](results/visual/city200road.csv) · [Lane](results/visual/city200lane.csv) · [Balanced paired layout](results/visual/paired1504.csv) · [Quality paired layout](results/visual/paired1712.csv)

The test suite also covered shader validation, CPU sanitizers, resource retirement, mode guards, menu assembly and the English archive. The installed player contains only runtime and build dependencies, player tests and guides. The lab logs stay here. No distributable archive was built.

## Why so many walking tests failed

The previous controller and evaluator targeted **different recordings**. In [the historical audit](results/route/historical.txt), every post-bend steering series checked followed the v193Bmove targets, across 86 earlier 2.1 walks and 70 in 2.2. The benchmark scored them against v197Steer_01. Just 48 of the 70 2.2 walks passed.

Even perfect playback of the old target would fail. At the same elapsed times it differs from the scored reference by 2.807 m at the 95th percentile, 3.083 m at maximum and 6.355° at the 95th percentile for yaw. The ordinary thresholds were 2 m, 3 m and 4°. This explains why the benchmark could reject a walk even when it tracked its commanded path. It does not explain every individual miss.

The replacement controller projects a point ahead of the camera onto a local arc of the scored route. It adjusts lateral direction and releases movement keys closer to the intended turn points. Its score is still calculated at the original wall-clock times. Partial walks are retained as failures. A 2.5 m live stop would have interrupted 36 previously rejected walks in the two archives, without interrupting an accepted walk in that replay. These are retrospective estimates.

Early pilots hit the stop at the bank and during 180° turns. Long mouse corrections alone failed to control the turn. The current controller gives a 57 ms diagonal movement input at each reversal, so the character starts turning on the intended side. The chosen reference, route and position reader are recorded in [the controller manifest](results/route/controllers/arc235.sha256). The build scripts use a shared lock while measurements take an exclusive lock. Compiler activity detected outside cooperating builds also rejects a trial.

The pilots used one player build, profile and route. I did not compare renderer performance on these walks. [The lab guide](lab/README.md) describes the setup and [the route audit](lab/route_audit.py) recomputes the original mismatch.

### Fixed controller results

**19 of 20 consecutive starts passed** with the same controller, reaching the 95% qualification threshold exactly. The initial six prototype controllers passed just one of seven attempts. Their separate results and all failures are in [the score log](results/route/review.txt). There is no moving FPS claim here.

- Attempts 00–09 passed. Attempt 10 stopped at 6.075 s with a 2.891 m deviation. A window check found the Body Report screen. I kept that failure. Repositioning could not restore gameplay so I closed the private process, loaded the same private checkpoint and returned to the starting position. A positioning attempt without a movement start is recorded separately in [the session notes](results/route/sessions.md).
- Attempts 11–19 passed after the restart. The approach to the starting point required manual corrections outside the measured path. These are two gameplay sessions. The result measures paths after reaching the start, not unattended startup reliability.
- The [independent camera check](results/route/dense.csv) verifies **10,788 samples** from the 19 completed paths. The largest displacement across these samples was **1.957 m**. The incomplete path is counted as a failure. A synthetic test also verifies that a 2.501 m excursion between ordinary 100 ms samples fails this check.

Twenty starts with one interruption leave uncertainty about future route repeatability. Keep the 2.5 m early stop, repeat the check on other profiles, and reject a failed comparison block in full.

## Installed copy and limitations


This version does not use frame generation. The game still supplies camera motion without complete motion for deforming meshes, so the reported trail on the dress may still appear. The fixed-view measurements cannot establish simulation timing, input latency, or a 120 FPS minimum during traversal. A future moving comparison should first qualify the route with the chosen settings, then compare the two GPU changes in alternating order with compiler and telemetry guards in place.
