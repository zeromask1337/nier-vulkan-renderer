#!/usr/bin/env bash
# Rebuild only the gameplay layer. No network or proprietary inputs required.
set -euo pipefail
if [[ -f "${HOME:-}/.local/state/nier-devbench/agent-policy" ]]; then
    guard="$(dirname -- "${BASH_SOURCE[0]}")/../tools/devbench_guard.py"
    if [[ -f "$guard" ]]; then python3 -I -B "$guard" || exit $?; fi
fi
# Cooperate with the lab's exclusive frame-timing lock. The launcher
# never takes this lock. Set NVR_BENCH_LOCK for a separate test workspace.
if [[ -n ${NVR_BENCH_LOCK:-} || -n ${XDG_RUNTIME_DIR:-} ]]; then
    exec 7>>"${NVR_BENCH_LOCK:-$XDG_RUNTIME_DIR/nvr-benchmark.lock}"
    flock -s 7
fi
cd "$(dirname "$0")/shading"
out=${1:-build}
mkdir -p "$out"
python3 -B ../kernels.py --output "$out"
flags=(-std=c++17 -O2 -Wall -Wextra -Wpedantic -fPIC -pthread)
if [[ ${NVR_CCACHE:-0} == 1 ]]; then
    # shellcheck source=tools/ccache.sh
    source ../../tools/ccache.sh
    nvr_cached_layer "$out" nier.so "${flags[@]}"
else
    "${CXX:-g++}" "${flags[@]}" -shared -Wl,-z,defs,-z,relro,-z,now \
        -I"$out" src/layer.cpp -o "$out/nier.so" -l:libcrypto.so.3
fi
cp nier.json "$out/nier.json"
