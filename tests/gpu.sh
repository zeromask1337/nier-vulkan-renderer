#!/usr/bin/env bash
# Standalone GPU tests on synthetic inputs. No game files are read.
set -euo pipefail
cd "$(dirname "$0")/.."
temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
flags=(-std=c++20 -O2 -Itemporal -Itemporal/generated)
glslangValidator -V --target-env vulkan1.2 -S comp temporal/motion.comp -o "$temp/motion.spv"
spirv-val --target-env vulkan1.2 "$temp/motion.spv"
glslangValidator -V --target-env vulkan1.2 -S comp temporal/motion.comp --vn nvr_motion -o "$temp/fsr_motion.hpp"
cmp "$temp/fsr_motion.hpp" temporal/generated/fsr_motion.hpp
for f in tests/reactive.cpp temporal/check.cpp;do
    name=${f##*/}
    "${CXX:-g++}" "${flags[@]}" "$f" -l:libvulkan.so.1 -o "$temp/${name%.cpp}"
done
"$temp/reactive"
"$temp/check" 1504 848 2560 1440 2
