#!/bin/bash
set -euo pipefail
if [[ -f "${HOME:-}/.local/state/nier-devbench/agent-policy" ]]; then
    guard="$(dirname -- "${BASH_SOURCE[0]}")/tools/devbench_guard.py"
    if [[ -f "$guard" ]]; then python3 -I -B "$guard" || exit $?; fi
fi
# Cooperate with the lab's exclusive frame-timing lock. The launcher
# never takes this lock. Set NVR_BENCH_LOCK for a separate test workspace.
if [[ -n ${NVR_BENCH_LOCK:-} || -n ${XDG_RUNTIME_DIR:-} ]]; then
    exec 7>>"${NVR_BENCH_LOCK:-$XDG_RUNTIME_DIR/nvr-benchmark.lock}"
    flock -s 7
fi
out=$(realpath -m "${1:-$(dirname "$0")/build}")
cd "$(dirname "$0")"
mkdir -p "$out"
python3 -B tools/compile.py "$out"
python3 -B tools/contour.py "$out"
python3 -B tools/linear.py "$out"
flags=(-std=c++20 -O2 -Wall -Wextra -Wpedantic -Werror -fPIC -pthread)
if [[ ${NVR_LAB:-0} == 1 ]]; then flags+=(-DNVR_LAB); fi
if [[ ${NVR_CCACHE:-0} == 1 ]]; then
    source tools/ccache.sh
    nvr_cached_layer "$out" nvr.so "${flags[@]}"
else
    "${CXX:-g++}" "${flags[@]}" -shared -Wl,-z,defs,-z,relro,-z,now \
        -I"$out" src/layer.cpp -o "$out/nvr.so" -l:libcrypto.so.3
fi
cp nvr.json "$out/"
