> Historical measurements from the earlier renderer. For the current profiles see the [NVR 2 guide](../README.md) and the separate validation archive.

# NieR Automata • Uncapped results and the missing 5.764 ms

**On this PC, 1600×900 Low averaged 147.7 FPS at the Park Ruins access point and 154.2 FPS while running near it.** For a sharper image, 1920×1080 Low averaged 122.4 FPS at the access point. 1600×900 with High settings and SMAA averaged 122.1 FPS. Frame times still exceeded 8.33 ms often enough that none of these measurements establishes a 120 FPS floor.

The new compute optimization raised uncapped throughput from **51.38 to 58.65 FPS (+14.14%)** at 2560×1440 High 8× MSAA with the earlier graphics fixes active. The high frame rates below also depend on lowering the rendering workload. The timing plug-in is a separate change that removes the original speed limit and adjusts simulation timing.

## Uncapped settings sweep

The hardware was an Intel Core i5-11400F and GeForce GTX 980 Ti 6 GB with driver 580.196.11. The tests used the standard Steam build 26534214, Proton 11.0-3, Steam Linux Runtime 4 and a private copy of the game prefix. Each window used the same loaded Park save in an isolated Gamescope session, with the timing target unlimited, V-Sync disabled and an immediate Vulkan swapchain. These numbers measure presented game frames. The physical screen can display fewer distinct frames.

| Resolution and settings | Mean FPS | 1% low FPS | p99 frame time | GPU busy |
| --- | ---: | ---: | ---: | ---: |
| 2560×1440 High, SMAA | 75.1 | 49.0 | 18.80 ms | 99.6% |
| 1920×1080 High, SMAA | 105.6 | 65.9 | 13.18 ms | 99.8% |
| 1920×1080 Medium | 110.3 | 65.7 | 13.67 ms | 99.4% |
| 1920×1080 Low | 122.4 | 66.8 | 12.48 ms | 99.2% |
| 1600×900 High, SMAA | 122.1 | 70.4 | 12.52 ms | 99.1% |
| 1600×900 Low | 147.7 | 79.8 | 10.28 ms | 98.4% |
| 1280×720 Low | 148.2 | 76.5 | 10.37 ms | 88.3% |
| 1600×900 Low, courtyard view | 163.4 | 76.2 | 10.11 ms | 97.9% |
| 1600×900 Low, repeated movement | 154.2 | 85.2 | 10.28 ms | 95.8% |

Each row is one contiguous 20-second gameplay sample. The first seven rows share the access-point view. High with SMAA means changing only AA after selecting High. Medium and Low used their preset values with AA off. The final rows use another view and six short left/right runs nearby. A lightweight Vulkan observer recorded individual presents. Each window had a stable immediate swapchain, sequential successful presents, at least 500 indexed draws and four dispatches per frame. Mean FPS is the number of frame intervals divided by elapsed time. The 1% low is the reciprocal of the arithmetic mean of the slowest 1% of intervals. The GPU column uses simultaneous whole-device NVML readings.

The near-flat result at 720p is a reason to check CPU submission, game updates and presentation pacing. It does not isolate a cause. No tested gameplay window averaged 200 FPS. A 200 FPS frame has 5 ms for the whole critical path. The improved pass alone still took about 3.08 ms at native resolution in this scene.

## Isolating the new compute shader

All four release launches below used an unlimited target, immediate mode, 2560×1440 High 8× MSAA, the same access-point save and camera, and earlier per-pixel, resolve and five lighting fixes. Only `NIER_SHORT_LOOP` changed. Each run covered 1,440 frames after loading and the camera transition. Timing used 12 consecutive increments of the DXVK 120-frame log counter without the Vulkan observer or profiler. A full desktop workload and other processes could still affect the GPU.

| Run | Compute loop | FPS | GPU busy |
| --- | --- | ---: | ---: |
| 04 | Original | 51.30 | 99.94% |
| 05 | Shortened | 58.30 | 99.70% |
| 06 | Shortened | 59.00 | 99.83% |
| 07 | Original | 51.46 | 99.92% |

Pooled throughput uses 2,880 frames divided by the combined time per arm. The wall-clock difference is 2.41 ms per frame. Direct GPU markers isolated a smaller 1.52 ms reduction in the targeted dispatch. Run variation and downstream effects can contribute to the difference. Only two launches per arm were sampled. Whole-device memory use was close to the 6 GB capacity. Eviction was not measured.

The separate uncapped pilot, run 03, reached 61.98 FPS with the optimized shader. It preceded the matched sequence and is excluded from that comparison. Runs 01–02 retained the game's original limiter during initial validation and are excluded from all throughput claims.

## What occupied the 5.764 ms interval

The two-marker instrument reproduced a median of **5.765 ms** after the first R32 resolve in the Park. With detailed markers the median was 5.795 ms across 240 intervals. The calibrated CPU submission returned a median 49.83 ms before the first GPU timestamp, with a minimum lead of 47.62 ms. Most of the interval is identifiable GPU work. There is little evidence for the CPU starving this particular section of the queue.

| Component | Median GPU time |
| --- | ---: |
| Second compute dispatch, spatial record selection | 4.589 ms |
| D24S8 depth copy | 0.669 ms |
| First compute dispatch | 0.267 ms |
| Barrier spans | 0.144 ms |
| R32 color copy | 0.104 ms |
| Residual | 0.011 ms |

The component medians are independent. Timestamp insertion can affect overlap. Barrier spans describe observed elapsed time and cannot all be recovered by deleting barriers.

RenderDoc event 4324 launched 80×80 workgroups of 32×18 threads. The shader appears to select two nearby spatial records per pixel. The observed descriptor held 128 records, with the first 23 active. The optimized loop finds the last active record once per workgroup, preserves the original test and iteration order within that bound and skips only the inactive tail. It handles holes, NaNs, signed zero, partial edge groups and a last active record at the end. Descriptors over 576 records retain the old bound. Selection semantics beyond the observed shader remain an inference.

| Matched GPU spans | Frames per arm | Original | Shortened | Saved |
| --- | ---: | ---: | ---: | ---: |
| 1440p High 8×, access point | 360 | 4.596 ms | 3.078 ms | 1.518 ms |
| 1440p High 8×, second view | 240 | 4.680 ms | 3.137 ms | 1.543 ms |
| 1080p High 8×, access point | 144 | 2.943 ms | 1.753 ms | 1.190 ms |

The main dispatch improved by 33.0% at native resolution. The corresponding interval fell from 5.789 to 4.265 ms. The shader saved time in all 13 paired span measurements. This earlier diagnostic series was used for GPU timing only.

## Validation and limits

A RenderDoc replay compared the full 117,964,800-byte output after the captured dispatch. The original, optimized and restored versions matched exactly. A deliberately broken bound changed 36,645,387 bytes. Separately, a Vulkan harness on the GTX 980 Ti compared 2,256,192 bytes across 33 synthetic cases with zero differences and no validation errors. The negative control changed data in 22 cases. The shipping hooks were tested for changed inputs, disabled mode, unsupported pipelines, errors and module lifetime. These checks cover one captured workload and synthetic data. They cannot establish correctness in every scene.

The [pinned AutomataHighFPS build](https://github.com/Kajcsi/AutomataHighFPS/tree/00415427bbb2bb8e4267c4c597374ac6e5a3e3e9) reported an unlimited target and an active time-step patch. Eight complete standing jumps were logged with 190 ms inputs. One extra recording began midair and was excluded. Median airborne times at roughly 66, 123 and 154 FPS were 0.648, 0.652 and 0.647 seconds. Median rises were 2.082, 2.082 and 2.051 game units. Integrated time agreed with elapsed time within 1 ms in each sample. These short checks give no sign of gross speed-up, though the highest-rate median rise was about 1.5% lower. All timing samples used the unlocker. A full reference-physics comparison remains open.

The timing plug-in applied 1,172 patches and skipped `SW2_LightTransitionGate`, `CAM_ROLL_EXT_LERP` and `FISH_BobberJitterTick` because their expected bytes differed. Light transitions, camera roll and fishing deserve additional tests. Combat, scripted sequences and full-game simulation remain unverified. See the [launcher instructions](README.md) for rollback and independent switches.
