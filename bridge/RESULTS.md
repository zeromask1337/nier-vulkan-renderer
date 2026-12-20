> Historical measurements from the earlier renderer. For the current profiles see the [NVR 2 guide](../README.md) and the separate validation archive.

# Uncapped 1440p High on a GTX 980 Ti

The tiled search saved **2.18–2.29 ms per frame** versus the previous short-loop mod. That improved throughput by **16.8–17.9%**. The resulting 12.78–12.97 ms per frame still exceeds the 8.33 ms available at 120 FPS.

## Paired gameplay tests

The game rendered at native 2560×1440 with High, MSAA 8× and V-Sync off. The test used the Steam build 26534214, Proton 11.0-3, NVIDIA 580.196.11 and a 144 Hz Gamescope session. The timing mod was uncapped. The swapchain used immediate presentation. Both arms had the same per-pixel, resolve and lighting fixes.

| Amusement Park view | Previous mod | Tiled search | Gain | Old → new GPU search |
|---|---:|---:|---:|---:|
| Gate | 66.01 FPS | 77.09 FPS | 16.79% | 3.079 → 0.911 ms |
| Courtyard | 66.39 FPS | 78.26 FPS | 17.88% | 3.117 → 0.787 ms |

Each view had six counterbalanced pairs, switching compute pipelines in the same live process. The FPS figures use 486 present intervals per arm per view without GPU timestamps. Separate marked bursts measured 486 complete GPU frame cycles per arm per view. Every unmarked pair improved. Savings ranged from 1.93 to 2.38 ms at the gate and 1.97 to 2.48 ms in the courtyard. Scenes move slightly even with the controls at rest. The older 58.65 FPS result came from a different session and is unsuitable as the denominator here.

## Sustained player build

A fresh launch used the shipped layer and a per-present observer, with no profiler, alternate pipeline switching or RenderDoc. The 1% low is 1,000 divided by the mean duration in milliseconds of the slowest 1% of intervals.

| Route | Seconds | Average | 1% low | p99 frame time | Worst frame |
|---|---:|---:|---:|---:|---:|
| Gate | 30 | 76.68 FPS | 68.18 FPS | 14.29 ms | 18.70 ms |
| Courtyard | 30 | 79.09 FPS | 70.50 FPS | 13.82 ms | 15.35 ms |
| Repeated movement between views | 24 | 83.94 FPS | 62.36 FPS | 13.41 ms | 43.46 ms |

These are frame submissions observed at Present. They do not measure display latency or guarantee correct simulation speed. The movement test had two frames over 25 ms. Their cause is unresolved. Other areas, fights, story sequences and long play sessions were outside this test.

## Why 120 FPS is still out of reach here

The GPU was busy over 99.9% of the time in both paired views. A separate courtyard control held resolution and the other High graphics options constant and changed only AA. The player build does not force any of these settings.

| Anti-aliasing control | Average throughput | Frame time |
|---|---:|---:|
| 8× before | 80.12 FPS | 12.48 ms |
| Off | 114.77 FPS | 8.71 ms |
| 2× | 95.89 FPS | 10.43 ms |
| 4× | 89.37 FPS | 11.19 ms |
| 8× restored | 78.46 FPS | 12.75 ms |

Changing 8× to off saved 3.77–4.03 ms. That includes all renderer path changes associated with AA. At 8×, scene-color work still took about 3.15–3.20 ms, the early depth pass 1.83–1.87 ms, the depth copy 0.66–0.69 ms and standalone full-resolution resolve blocks 0.96–1.01 ms. Their combined cost is significant, but the game still needs their results. Replacing the multisampled depth and scene-color paths while preserving edge coverage is the next major challenge.

## What changed

One workgroup bounds the visible positions in a 32×18 tile. It rejects a box only when the box's best possible score falls strictly behind two other boxes' worst possible scores. Remaining candidates are tested in the original order at every pixel. Stable ties, partially filled tiles and extra records beyond the first 128 are handled. The implementation uses full resolution and the existing per-pixel output format.

The new output matched the original byte for byte on two captured dispatches of 117,964,800 bytes each. The same bytes matched on the normal non-capture shader path. All 225 synthetic GPU tests passed. A deliberately broken shader changed over 36 million bytes in each real capture. This validates the replacement search on tested inputs. It does not certify every scene or the visual behavior of the older shading and lighting fixes. Use `NIER_TILES=0` to return to the previous mod at the next launch.
