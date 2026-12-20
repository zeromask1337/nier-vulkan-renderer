# Temporal reconstruction

This directory contains a Vulkan backend for AMD's FSR 3.1.4 Super Resolution shaders. It uses single-queue compute on the same Vulkan device as DXVK. The game still owns its scene, simulation, asset loading and input.

## Design

1. The Screen menu keeps output size and the AMD FSR 3.1 preset separately. Only the engine device sees the aligned scene size. DXGI selects the requested output mode and aims to preserve desktop refresh. A second check in the D3D11 draw path requires a single-sample full-size R32 surface, a depth attachment and the supported projection. A gameplay framebuffer selected in MSAA mode cannot satisfy that contract.
2. The bridge reads the first suitable dynamic vertex constant buffer of each frame. It checks finite values, orthonormal view rows, the perspective coefficients, and near/far conventions. Unknown matrices are rejected. There are no hard-coded memory addresses for the camera.
3. Eligible full-size raster passes receive a Halton viewport offset. The stored viewport is restored after recording. Fullscreen shaders and HUD passes do not receive that jitter. The camera culling volume is expanded by one input pixel to allow for those subpixel shifts.
4. The integration point is the shader identified by `fs.650a50528ad6762cc9fc81039825c030` with the matching fullscreen vertex shader. Input color is packed B10G11R11 HDR. A separate R32 surface contains normalized linear eye distance. The default path samples compatible color and depth views directly. Descriptor slots are immutable while referenced by an in-flight command list. A copy path handles incompatible inputs. The motion kernel reconstructs device depth and computes previous UV minus current UV from the unjittered cameras. It uses double precision for the relative transformation on the CPU and FP32 with RG16F motion storage on the GPU.
5. The backend runs seven upstream compute stages in order. The last stage writes directly to a pinned DXVK storage view. The bridge returns it to its sampled layout before draws resume. One output-sized packed HDR copy and one extra image are avoided. Buffers for history use alternating parity. The constant updates and image barriers are recorded into the same command stream. The bridge tracks references through completion.
6. Subsequent interface draws target an output-sized HDR surface with scaled viewport and scissor. The final mapped output is selected only at the expected composition draw and matching swap-chain presentation. UI-only screens may use the game's ordinary output. FSR runs without frame interpolation or a separate sharpening dispatch.

## FSR scene passes

The light-list and early-depth checks accept the active single-sample extent. Both input and output sizes participate in history selection. Native AA keeps the final color conversion on the regular draw path so the direct-present optimization cannot bypass FSR. An early depth draw deliberately has no fragment shader. The temporal code identifies its exact vertex program, depth attachment, R32 target, viewport and grid to apply the same viewport offset as its color-writing counterpart. Different offsets can leave holes when a later surface fails the depth comparison.

The Linux scene layer validates both sampled views on the selected grid for the full-size bilateral filters. It tracks view retirement independently of unrelated asset churn. With compact fog selected the volume, horizontal filter and vertical filter cover half width and half height. The composite reconstructs the result before the usual temporal pass. The compact path trades some fog detail for throughput. Restore full fog for closer reference output.

## Quality limits

The downsampled blur field is a poor source of signed object velocities. The shipped code uses camera motion and a zero reactive mask. It does not claim per-character tracking. Camera cuts, long gaps, invalid continuity and large projection changes reset accumulation. A matching view transform and depth are still insufficient for skinned characters, effects, reflections or moving vegetation. Look for halos behind these objects, especially during fast movement. The previous-frame image cannot be guaranteed to line up with screen-space effects already processed by the game. The separately tested raw-object experiment is excluded from the player bridge.

## Sources and rebuild

* [AMD FidelityFX SDK v1.1.4](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/tree/c6efa6bf7f2027b3ec94f28578bb5965eabb9e55) supplies the seven FP32 compute shaders. The upstream header reports FSR 3.1.4. The SDK license is included as [LICENSE-FidelityFX.txt](LICENSE-FidelityFX.txt). The generated headers permit a bridge build without downloading the full SDK.
* [AMD's integration guide](https://gpuopen.com/manuals/fsr_sdk/techniques/super-resolution-upscaler/) describes jitter, motion vectors, depth, history and placement in the frame.
* [NieR Automata SRFG](https://www.nexusmods.com/nierautomata/mods/843) and [NieR FSR YP](https://github.com/Tinshea/nier-fsr-yp/tree/99657acd449f65327b30b9c448275aa80c7c62f5) informed the review of HUD placement, camera data and the limits of the game's motion field. This implementation uses neither mod's DLLs, patches or shader source. The release includes the AMD code under its own license. DLSS, XeSS and frame generation are outside this implementation.

With a clean SDK checkout at the pinned revision and glslangValidator, spirv-val, Python 3 and Git available, run the following from the player directory.

```sh
python3 -B temporal/compile.py /path/to/FidelityFX-SDK /tmp/nvr-rebuilt
cmp /tmp/nvr-rebuilt/fsr_motion.hpp temporal/generated/fsr_motion.hpp
cmp /tmp/nvr-rebuilt/fsr_stages.hpp temporal/generated/fsr_stages.hpp
```

Compiler versions can change the emitted words. Review all source and module changes before replacing the packaged headers. The shader compiler checks the SDK commit, validates each SPIR-V module and reflects its descriptor bindings. The DXVK build consumes `temporal/generated` directly.

The default `--history-filter table` selects AMD's lookup-table Lanczos history filter. To reproduce the earlier kernel, pass `--history-filter reference` and use a separate output directory. The third option, `approximate`, was less accurate than the table in the synthetic tests. The validation kit includes the input recipe, timing logs and error metrics for all three variants.

## Standalone GPU test

The synthetic test needs Vulkan 1.2, extended storage image formats, unformatted writes, the device-scope Vulkan memory model and 64-bit compute timestamps. It creates no presentation surface. It tests a moving HDR edge, camera translation, depth recovery, both camera Z conventions, direct packed HDR writes and history reset. No retail data or timing plugin is needed.

```sh
g++ -std=c++17 -O3 -Itemporal/generated temporal/check.cpp -lvulkan -o /tmp/nvr-check
/tmp/nvr-check 1504 848 2560 1440 8
```

Run it under the Khronos validation layer when available. Timings printed by the fixture describe a synthetic workload and exclude the game. The release measurements are in the separate validation ZIP.
