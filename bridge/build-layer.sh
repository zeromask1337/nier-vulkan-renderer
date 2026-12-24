#!/usr/bin/env bash
# Rebuild only the gameplay layer. No network or proprietary inputs required.
set -euo pipefail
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
"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Wpedantic -fPIC -shared -pthread -Wl,-z,defs \
    -Wl,-z,relro,-z,now -I"$out" src/layer.cpp -o "$out/nier.so" -l:libcrypto.so.3
cp nier.json "$out/nier.json"
