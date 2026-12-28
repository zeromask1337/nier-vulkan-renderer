#!/usr/bin/env bash
# Standalone GPU tests on synthetic inputs. No game files are read.
set -euo pipefail
if [[ -f "${HOME:-}/.local/state/nier-devbench/agent-policy" ]]; then
    guard="$(dirname -- "${BASH_SOURCE[0]}")/../tools/devbench_guard.py"
    if [[ -f "$guard" ]]; then python3 -I -B "$guard" || exit $?; fi
fi
cd "$(dirname "$0")/.."
temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
flags=(-std=c++20 -O2 -Itemporal -Itemporal/generated)
python3 -B tools/compile.py "$temp/composite"
"${CXX:-g++}" -std=c++20 -O2 -Isrc -I"$temp/composite" tests/half_composite_gpu.cpp \
    -l:libvulkan.so.1 -o "$temp/half_composite_gpu"
"$temp/half_composite_gpu"
for stage in vert frag; do
    glslangValidator -V --target-env vulkan1.2 "tests/sprite_gpu.$stage" -o "$temp/sprite_$stage.spv"
    spirv-val --target-env vulkan1.2 "$temp/sprite_$stage.spv"
    glslangValidator -V --target-env vulkan1.2 "tests/sprite_gpu.$stage" --vn "sprite_$stage" -o "$temp/sprite_$stage.hpp"
done
"${CXX:-g++}" "${flags[@]}" -Ibridge/src -I"$temp" tests/sprite_gpu.cpp -l:libvulkan.so.1 -o "$temp/sprite_gpu"
"$temp/sprite_gpu"
glslangValidator -V --target-env vulkan1.2 -S comp temporal/motion.comp -o "$temp/motion.spv"
spirv-val --target-env vulkan1.2 "$temp/motion.spv"
glslangValidator -V --target-env vulkan1.2 -S comp temporal/motion.comp --vn nvr_motion -o "$temp/fsr_motion.hpp"
cmp "$temp/fsr_motion.hpp" temporal/generated/fsr_motion.hpp
for f in tests/reactive.cpp temporal/check.cpp;do
    name=${f##*/}
    "${CXX:-g++}" "${flags[@]}" "$f" -l:libvulkan.so.1 -o "$temp/${name%.cpp}"
done
"$temp/reactive"
# Include 1:1, an alternate display size, two output sizes sharing
# the same input and the most aggressive reconstruction ratio.
for size in "1504 848 2560 1440" "2560 1440 2560 1440" "1280 720 1920 1080" \
            "1280 720 2560 1440" "848 480 2560 1440" "1136 640 1920 1080"; do
    read -r w h x y <<<"$size"
    "$temp/check" "$w" "$h" "$x" "$y" 2
done
