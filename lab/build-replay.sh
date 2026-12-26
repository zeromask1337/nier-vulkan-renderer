#!/usr/bin/env bash
# Build the private replay experiments with the installed RenderDoc 1.46 API.
set -euo pipefail
if [[ -f "${HOME:-}/.local/state/nier-devbench/agent-policy" ]]; then
    guard="$(dirname -- "${BASH_SOURCE[0]}")/../tools/devbench_guard.py"
    if [[ -f "$guard" ]]; then python3 -I -B "$guard" || exit $?; fi
fi
umask 077
cd "$(dirname "$0")/.."
headers=$(realpath "$1")
out=$(realpath -m "$2")
mkdir -p "$out/depth"
cp tests/seed.json "$out/depth/"
cxx=${CXX:-g++}
flags=(-std=c++17 -O2 -Wl,--export-dynamic -DRENDERDOC_PLATFORM_LINUX
       -isystem "$headers" -Isrc -Ibridge/src -Ibridge/shading/src)
for target in tools/inspect tests/seed tests/scene_replay;do
    "$cxx" "${flags[@]}" "$target.cpp" -o "$out/${target##*/}" -lrenderdoc -l:libcrypto.so.3 -ldl
done
"$cxx" -std=c++20 -O2 -Wall -Wextra -pthread -shared -fPIC tests/seed_layer.cpp -o "$out/depth/seed.so" -Wl,-z,defs
"$cxx" -std=c++20 -O2 -Wall -Wextra tests/fullscreen.cpp -o "$out/fullscreen" -l:libvulkan.so.1 -l:libcrypto.so.3
glslangValidator -V tests/mist_marker.frag -o "$out/marker.spv"
glslangValidator -V tests/fullscreen.vert -o "$out/fog.vert.spv"
printf 'Built replay tools. Keep all capture and reference inputs private.\n'
