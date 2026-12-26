#!/usr/bin/env bash
# Build the two Linux observers and the optional process sampler.
set -euo pipefail
if [[ -f "${HOME:-}/.local/state/nier-devbench/agent-policy" ]]; then
    guard="$(dirname -- "${BASH_SOURCE[0]}")/../tools/devbench_guard.py"
    if [[ -f "$guard" ]]; then python3 -I -B "$guard" || exit $?; fi
fi
cd "$(dirname "$0")"
umask 077
mkdir -p build n195/runs test logs
flags=(-std=c++20 -O2 -Wall -Wextra -Wpedantic -pthread)
"${CXX:-g++}" "${flags[@]}" -fPIC -shared -Wl,-z,defs gap/frame.cpp -o build/gap.so -l:libcrypto.so.3
"${CXX:-g++}" "${flags[@]}" -fPIC -shared -Wl,-z,defs observer/trace.cpp -o build/trace.so
"${CXX:-g++}" "${flags[@]}" n195/samples.cpp -o n195/samples
"${CXX:-g++}" "${flags[@]}" n195/thread_lifetime.cpp -o n195/thread_lifetime
cp observer/vk.json gap/gap.json build/
for module in build/{gap,trace}.so; do
    nm -D "$module" | grep ' T vkNegotiateLoaderLayerInterfaceVersion'
done
