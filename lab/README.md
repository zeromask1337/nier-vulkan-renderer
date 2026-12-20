# NVR 2.3 lab

Keep private captures, game files, dependencies and save data outside any published archive. The lab works from the source directory. Use a user-only, separate test directory and prefix. The installed player has no camera recorder, benchmark controls or pilot code.

## Stationary GPU screening

1. Build the disposable diagnostic with `NVR_LAB=screen bash lab/build-diagnostic.sh "$work/screen"`. Before building or measuring, set the same absolute `NVR_BENCH_LOCK` for both processes, or use the default in the user's XDG runtime directory. The Linux and DXVK builds acquire shared locks. All measured windows and walk pilots require an exclusive lock. Sampling /proc also rejects observed third-party compilers. This cannot exclude every other desktop GPU client.
2. Use the private launcher setup below. Create a fresh file with `NVR_LAB=lean` and `NVR_LAB_FILE` set before calling `n195/control.py init`. Set `NVR_TRACE_FILE` to its Wine path and `NVR_SCREEN_PATH` to the same absolute Linux path. Keep tracing off. The screen build uses the control word to switch code paths. Mask 0 uses the prior configuration, 1 skips the extra depth seed, 2 enables attenuation, 4 extends simplified depth and 8 samples the game views directly. The masks combine by bitwise OR. Use separate files for each launch.
3. At the southern overlook with Balanced 1440p, use `python3 -B run_stationary.py "$pid" name 0 8` from the private lab root. The default order is ABBAAB. Add `6.1 reverse` after the masks for six pairs with balanced ordering. A failed gate invalidates the run. Use `python3 -B compare_stationary.py test/name`. Check the camera ranges, bind counts, pair signs and frame tails. Never pool windows across sessions, presets or camera stations.
4. To audit the retained data from the project directory, use `python3 -B lab/compare_stationary.py results/south/*`, `python3 -B tests/verify_gameplay.py` and `python3 -B lab/route_audit.py`.

## Route calibration

The previous controller followed v193Bmove while scoring against v197Steer_01. Both paths are archived. The latter is now the sole input for calibration and scoring. Run `python3 -B tests/test_route.py` for the controller and lock fixtures.

From the already isolated lab working directory, with the player settled at the start, invoke the absolute path of `lab/route.py` with the game PID, window ID, absolute v197Steer_01 directory, a new label and repeat count. The controller checks the private :1 display, game service, PID, class and active window. All movement goes to this private game. A stop file in `test/<label>/` ends the batch between trials. No renderer changes occur between passes. This tests repeatability only. Keep the steering and trajectory records, including aborted runs.

The target is at least 19 successful paths in 20 consecutive pilots with the same controller. Stop commissioning on a failure to inspect the path. Do not select only good paths from multiple controllers and call that a validation run. Reject a benchmark with excessive deviation even if its performance looks promising. Use a fixed start, one reference and a predeclared order for future comparisons.

After a stop, count every movement attempt. Record any restart and keep its session boundaries. Run `python3 -B lab/score_pilot.py results/route/arc*` to verify the retained trajectory scores and rescore complete attempts with `python3 -B lab/dense_route.py results/route/arc235`. The latter checks all observer samples against the same reference using the original frame timestamps, including the samples between steering polls. Its exit status is nonzero for fewer than 20 attempts or below 95% passing. Earlier exploratory controllers are retained separately. The commissioning data is unsuitable for FPS comparisons.

To collect another session, save the unmodified CSVs in one numbered directory per attempt and gzip them with `gzip -n`. Run `python3 -B lab/dense_route.py "$batch" --export "$frames" "$camera"` separately for each process, using its own frame log and camera stream. For a restart, concatenate the archived **attempt directories** in order with continuous numbering starting at 00. Keep the failure that triggered the restart. Never combine clocks by appending two raw camera streams.

## Build the other diagnostics

Run the following from the 2.3 source tree with a C++20 compiler and the player build tools. Use an x86-64 Linux system with a Vulkan loader and headers, shader tools, MinGW-w64, Ninja and Meson. The observer uses OpenSSL and the sampling tool uses Linux perf. The CPU timing build requires a synchronized invariant TSC, RDTSCP, Wine QPC and matching layouts. The sensor sampler needs NVML.

```bash
umask 077
export PLAYER_SRC=/absolute/path/to/nier-vulkan-2.3
work=$(mktemp -d)
export CACHE_DIR="$work/archives"
cp -R lab "$work/lab"
bash "$work/lab/build.sh"
BUILD_DIR="$work/build-lean" NVR_LAB=lean bash lab/build-diagnostic.sh "$work/lean"
BUILD_DIR="$work/build-sequence" NVR_LAB=sequence bash lab/build-diagnostic.sh "$work/sequence"
```

The diagnostics are independent. Build only the variant needed. Use a distinct incremental directory for each variant, including screen. A sequence build adds a capture header that the other builds reject as an unexpected input. The verified download cache can be shared. Each starts from the player source and all of its normal patches. Verified tarballs are optional. The build re-stages the source and uses a dedicated locked build tree. Do not copy a diagnostic DLL over the player. The player setup instructions for the separate high-FPS dependency still apply.

## Recording a stationary window

Use a private working directory per session. A complete run also needs a compatible Steam/Proton launch. Initialize the control mapping once with the game closed and a fresh file. The trace header has 64 bytes and each event has 32. The file is shared by the recorder and the Windows process. Never truncate or replace an open control file.

```bash
cd "$work/lab"
export NVR_LAB=lean NVR_LAB_FILE="$PWD/n195/timing.bin"
python3 -B n195/control.py init
export NVR_TRACE_FILE="Z:$NVR_LAB_FILE"
export NIER_PERF_DIR="$PWD/logs" NIER_OBSERVER_ROUTE="$PWD/cam"
export VK_LAYER_PATH="$PWD/build" VK_INSTANCE_LAYERS=VK_LAYER_LOCAL_nier
export NIER_FSR=balanced NIER_FOG=compact NIER_GEOMETRY_CACHE=1
: >cam
```

Pass these variables to the test process and launch it with the lean build's run.sh. A Steam instance already running elsewhere need not inherit your shell environment. Use the actual Linux game PID from the observer's frames file. Once the scene settles, record a single stationary 10-second window with a unique label.

```bash
python3 -B n195/bench.py "$pid" vExample 0 10 @poll
```

The value 0 requests boundary telemetry. A value of 1 enables the 50 ms observer control. The lean bridge reads bit zero of the control word to test additional vertex caching. For event spans, record and extract the occupied records in a second window. The helper disarms the recorder even on a measurement error, rejects overflow and verifies that events are complete.

```bash
PYTHONPATH="$PWD/n195" python3 -B - "$pid" <<'PY'
import sys
from record import record
from bench import measure
record("test/vLean/lean.bin", lambda: measure(sys.argv[1],"vLean","0",10,["@poll"],1.2))
PY
python3 -B n195/lean.py test/vLean
```

The timing probe is optional. Only the opt-in private route pilot sends keyboard input. The batch files from previous sessions are excluded. Unarmed player comparisons are required before drawing performance conclusions.

For the separate sequence build, keep the same control layout, set `NVR_BURST_PREFIX` to a new private Wine-visible path prefix and write a fresh nonzero integer to the control word to record 40 frames. This resets history at frame zero. Leave space for about 460 MiB per clip. Do not reuse IDs. The independent replay program needs the matching player headers.

```bash
cd /absolute/path/to/validation
g++ -std=c++20 -O2 -I"$PLAYER_SRC/temporal" -I"$PLAYER_SRC/temporal/generated" \
    tests/sequence_replay.cpp -l:libvulkan.so.1 -o "$work/replay"
"$work/replay" /private/clip1.raw - 0 0 1
```

Gain zero, continuous history and verification enabled apply to a baseline recording. A changed filter is expected to change checkpoint pixels. Pass gain 0.8 and verification 0 for the active prototype. The host can only read a finished sequence after the GPU completion event. Offline analysis uses NumPy for pixel comparisons. Check the [report](../REPORT.md) for limitations.
