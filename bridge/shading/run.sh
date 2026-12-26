#!/usr/bin/env bash
# Steam launch option: "/absolute/path/to/run.sh" %command%
set -eu
if [[ -f "${HOME:-}/.local/state/nier-devbench/agent-policy" ]]; then
    guard="$(dirname -- "${BASH_SOURCE[0]}")/../../tools/devbench_guard.py"
    if [[ -f "$guard" ]]; then python3 -I -B "$guard" || exit $?; fi
fi
base=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
mode=${NIER_SHADING:-full}
if [ "$#" -eq 0 ]; then
    printf '%s\n' "Use this Steam launch option for NieR:Automata" "\"$base/run.sh\" %command%"
    exit 0
fi
case "$mode" in
    off) exec "$@" ;;
    solid|full) ;;
    *) printf '%s\n' 'NIER_SHADING must be full, solid or off.' >&2; exit 2 ;;
esac
if [ ! -r "$base/build/nier.so" ] || [ ! -r "$base/build/nier.json" ]; then
    echo 'Missing layer. Extract the complete package or run make in the mod directory.' >&2
    exit 1
fi
# The Vulkan loader ignores ADD_LAYER_PATH if LAYER_PATH is set.
if [ -n "${VK_LAYER_PATH:-}" ]; then
    export VK_LAYER_PATH="$base/build:$VK_LAYER_PATH"
else
    export VK_ADD_LAYER_PATH="$base/build${VK_ADD_LAYER_PATH:+:$VK_ADD_LAYER_PATH}"
fi
export VK_INSTANCE_LAYERS="VK_LAYER_LOCAL_nier_per_pixel${VK_INSTANCE_LAYERS:+:$VK_INSTANCE_LAYERS}"
export NIER_SHADING="$mode"
exec "$@"
