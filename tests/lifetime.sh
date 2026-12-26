#!/bin/bash
set -euo pipefail
if [[ -f "${HOME:-}/.local/state/nier-devbench/agent-policy" ]]; then
    guard="$(dirname -- "${BASH_SOURCE[0]}")/../tools/devbench_guard.py"
    if [[ -f "$guard" ]]; then python3 -I -B "$guard" || exit $?; fi
fi
out=$(realpath -m "$1")
mkdir -p "$out"
cd "$(dirname "$0")"
src=../../lighting/tools/bench
hooks='X(DestroyImage) X(CreateImageView) X(DestroyImageView) X(CmdCopyImage) X(CmdCopyImage2) X(CmdCopyImage2KHR) X(CmdPipelineBarrier) X(CmdPipelineBarrier2) X(CmdPipelineBarrier2KHR)'
sed -e "s/^#define HOOKS(X) /#define HOOKS(X) $hooks /" \
    -e '/#include "attachments.hpp"/a #include "lifetime.hpp"' \
    -e '/auto result = realCreateImage(d,p,a,out);/a if(!result) life::image(*out,p);' \
    -e '/attach::begin(c,p);/a life::begin(p);' \
    -e '/^VkResult VKAPI_CALL QueuePresentKHR.*{/a life::present();' \
    "$src/trace.cpp" >"$out/observer.cpp"
g++ -std=c++17 -Wall -Wextra -O2 -shared -pthread -fPIC -I. -I"$src" \
    "$out/observer.cpp" -o "$out/trace.so" -Wl,-z,defs
cp "$src/vk.json" "$out/"
