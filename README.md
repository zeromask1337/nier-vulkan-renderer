# NieR Vulkan Renderer · depth preview 0.1

This is an experimental, game-specific Vulkan renderer for the Steam release of NieR:Automata on Linux with Proton. It replaces the opaque geometry portion of the early depth pass at 2560×1440 with 8× MSAA. The rest of the game continues through its own engine, the included DXVK bridge and the previous tiled lighting mod. The renderer is functional. The measured FPS change from its new graphics pipelines is within run-to-run variation.

## Try it locally

1. Keep the extracted directory intact and writable under your home directory. If your extractor drops Unix permissions, run `chmod +x run.sh build.sh bridge/*.sh bridge/shading/run.sh tests/run.sh` from the directory.
2. Run `sha256sum --check SHA256SUMS`. Run `./bridge/setup-highfps.sh` once for the separate timing dependency. It fetches the pinned Kajcsi AutomataHighFPS build over HTTPS and verifies both files. The launcher also does this on first use.
3. Run `./run.sh` with no arguments. Save your current Steam launch options and replace them with the one line it prints. Use a single wrapper. With a home-directory install the line has this form

```text
"$HOME/.local/share/nier-vulkan/run.sh" %command%
```

4. Use Proton 11.0-3, 2560×1440, High, MSAA 8× and V-Sync off. The wrapper leaves your game's graphics preferences alone. The target is unlimited by default. Gameplay timing at sustained 120 FPS has not been validated. Keep a save backup before testing a timing mod.

To disable only the new Vulkan geometry path, prefix the Steam line with `NIER_VK_RENDERER=off `. This uses the bundled tiled bridge unchanged. To remove the whole stack, restore your previous Steam launch options and restart the game. There is no system-wide Vulkan registration or replacement of the game's installed files. The wrapper creates a temporary launch directory inside the bridge and removes it on normal exit.

## Supported configuration

The initial device guard enables the depth renderer on a GTX 980 Ti with NVIDIA 580.196.11. The tested game is Steam 524220, regular 64-bit executable, build 26534214. The wrapper verifies the executable digest. A different executable or a pre-existing app-local dinput8, dxgi or d3d11 DLL leaves the supplied game command in control. Other drivers, GPUs or game settings may still use the bridge while the new depth pipeline stays inactive. Windows and the Microsoft Store build are untested. This is a private development build for use with your own installed game.

The bridge retains its previous opt-outs, third-party notices and limitations in [bridge/README.md](bridge/README.md). Its HighFPS dependency is separate from the rendering code. No game executable, original game shaders, captured frame or save is included. The four SPIR-V files under `build` are compiled from the GLSL in `shaders`.

## What runs

The explicit Vulkan layer recognizes the four original shader fingerprints and a complete graphics pipeline with a single R32 float target, D24S8 depth/stencil and 8× coverage. It builds independent Vulkan shader modules and pipelines for rigid, instanced and skinned geometry. It consumes the existing descriptor and vertex stream formats, projection constants, draw ranges and dynamic state. It preserves the original arithmetic order for depth equality in later color draws.

At each eligible dynamic rendering scope, the recorder selects only recognized graphics pipelines. It tracks command buffers independently and restores the previous pipeline when the scope ends. Unknown materials, alpha-tested cutouts, unsupported configurations and failed alternate compilation keep the caller's original pipeline. The bridge owns resource allocation, barriers, the actual render target attachments, draw order, submission and presentation. This is the first rendering subsystem. It does not replace the game engine.

To confirm activation in Proton logs, look for `NVR depth` records after entering gameplay. On the tested setup `programs=3`, `failures=0` and increasing `indexed` counters in the order rigid, instanced, skinned confirm the new path. A startup message alone is insufficient.

## Results and rebuild

In alternating, uncapped seven-second windows the previous renderer and this renderer averaged 78.01 and 78.36 FPS at the park gate, then 78.96 and 78.79 FPS in the courtyard. All eight samples of both tested attachments matched in same-frame RenderDoc replays. Only the two Amusement Park views have been tested. There is no claim of whole-game equivalence. The diagnostic that bypasses a depth copy is excluded from this player.

From this directory use `./build.sh` and `./tests/run.sh`. A C++20 compiler, Vulkan headers, OpenSSL 3, glslc, SPIRV-Tools, Python 3 and the sanitizer runtimes are needed for development. The validation archive contains the additional data, methodology and lab tools.
