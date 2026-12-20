#!/bin/bash
# Keep the Steam game, Proton installation and the separate tiled install untouched.
set -euo pipefail
base=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
if (( $# == 0 )); then
    printf '"%s/run.sh" %%command%%\n' "$base"
    exit 0
fi
bridge="$base/bridge/run.sh"
[[ -x $bridge ]] || { echo "Use a complete NVR installation." >&2; exit 1; }
case "${NIER_VK_RENDERER:-depth}" in
    off) exec "$bridge" "$@" ;;
    depth) ;;
    *) echo "NIER_VK_RENDERER accepts depth or off" >&2; exit 2 ;;
esac
# If the bridge declines this game revision or encounters another mod,
# it must be able to pass the command through without NVR enabled.
exe=
for arg in "$@"; do
    case "$arg" in
        */NieRAutomata.exe|NieRAutomata.exe)
            [[ -z "$exe" ]] || exec "$bridge" "$@"
            exe=$(realpath -e -- "$arg") ;;
    esac
done
if [[ -z "$exe" || ${SteamAppId:-} != 524220 ]]; then exec "$bridge" "$@"; fi
game=$(dirname "$exe")
shopt -s nocaseglob nullglob
localmods=("$game"/{dinput8,dxgi,d3d11}.dl[l])
shopt -u nocaseglob nullglob
if (( ${#localmods[@]} )) || [[ "$(sha256sum -- "$exe" | cut -d' ' -f1)" != 09854c2d45d9a72e66357e72f50cee379bb2eafe35b3d64e5e88f4eddc8613fa ]]; then
    exec "$bridge" "$@"
fi
if [[ ! -r "$base/build/nvr.so" || ! -r "$base/build/nvr.json" ]]; then
    echo "Missing NVR build, using the existing bridge." >&2
    exec "$bridge" "$@"
fi
if [[ -n ${VK_LAYER_PATH:-} ]]; then
    export VK_LAYER_PATH="$base/build:$VK_LAYER_PATH"
else
    export VK_ADD_LAYER_PATH="$base/build${VK_ADD_LAYER_PATH:+:$VK_ADD_LAYER_PATH}"
fi
export VK_INSTANCE_LAYERS="VK_LAYER_LOCAL_nier_renderer${VK_INSTANCE_LAYERS:+:$VK_INSTANCE_LAYERS}"
export NIER_VK_RENDERER=depth
exec "$bridge" "$@"
