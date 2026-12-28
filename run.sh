#!/bin/bash
# NVR 3.3. Keep the Steam game, Proton installation and the separate tiled install untouched.
set -euo pipefail
if [[ -f "${HOME:-}/.local/state/nier-devbench/agent-policy" ]]; then
    guard="$(dirname -- "${BASH_SOURCE[0]}")/tools/devbench_guard.py"
    if [[ -f "$guard" ]]; then python3 -I -B "$guard" || exit $?; fi
fi
base=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
export NIER_FOG="${NIER_FOG:-compact}"
export NIER_FSR="${NIER_FSR:-off}"
export NIER_TEMPORAL="${NIER_TEMPORAL:-fast}"
case "$NIER_TEMPORAL" in
    fast|fsr3) ;;
    *) echo "NIER_TEMPORAL accepts fast or fsr3" >&2; exit 2 ;;
esac
if (( $# == 0 )); then
    printf '"%s/run.sh" %%command%%\n' "$base"
    exit 0
fi
for option in NIER_STREAMING NIER_GEOMETRY_CACHE NIER_FSR_ATTENUATION NIER_FSR_MENU NIER_FSR_DIRECT NIER_FSR_LIGHTING NIER_FSR_DEPTH NIER_KEEP_WINDOW NIER_FSR_REACTIVE NIER_COMPANIONS NIER_FSR_BATCH NIER_FSR_FOG; do
    case "${!option-1}" in
        0|1) ;;
        *) echo "$option accepts 0 or 1" >&2; exit 2 ;;
    esac
done
case "${NIER_FSR:-off}" in
    off) ;;
    native-aa|quality|balanced|performance|ultra-performance)
        if [[ ${NIER_VK_RENDERER:-scene} != scene || ${NIER_FILTERS:-2} != 2 ]]; then
            echo "FSR needs the scene renderer with the default filters." >&2
            exit 2
        fi
        ;;
    *) echo "NIER_FSR accepts off, native-aa, quality, balanced, performance or ultra-performance" >&2; exit 2 ;;
esac
case "${NIER_CONTOUR:-0}" in
    0|1) ;;
    *) echo "NIER_CONTOUR accepts 0 or 1" >&2; exit 2 ;;
esac
case "$NIER_FOG" in
    full|half|compact) ;;
    *) echo "NIER_FOG accepts full, half or compact" >&2; exit 2 ;;
esac
export NIER_DISTANCE="${NIER_DISTANCE:-depth}"
case "$NIER_DISTANCE" in
    color|depth) ;;
    *) echo "NIER_DISTANCE accepts color or depth" >&2; exit 2 ;;
esac
case "${NIER_HDR:-full}" in
    full|coverage|direct|effects) ;;
    *) echo "NIER_HDR accepts full, coverage, direct or effects" >&2; exit 2 ;;
esac
case "${NIER_PARTICLE_PRESET:-off}" in
    off) ;;
    combined)
        # Individual overrides still win. Keep the ordinary full-screen composite.
        export NIER_PARTICLE_WORK="${NIER_PARTICLE_WORK:-both}"
        export NIER_PARTICLE_HALF="${NIER_PARTICLE_HALF:-all}"
        ;;
    *) echo "NIER_PARTICLE_PRESET accepts off or combined" >&2; exit 2 ;;
esac
case "${NIER_PARTICLE_WORK:-off}" in
    off|alpha|grid|both) ;;
    *) echo "NIER_PARTICLE_WORK accepts off, alpha, grid or both" >&2; exit 2 ;;
esac
case "${NIER_SPRITE_BATCH:-off}" in
    off|trace|replay|pack) ;;
    *) echo "NIER_SPRITE_BATCH accepts off, trace, replay or pack" >&2; exit 2 ;;
esac
case "${NIER_PARTICLE_HALF:-off}" in
    off|0|all|1|first|second|third) ;;
    *) echo "NIER_PARTICLE_HALF accepts off, all, first, second or third" >&2; exit 2 ;;
esac
case "${NIER_PARTICLE_COMPOSITE:-full}" in
    full|tiles|quad|both) ;;
    *) echo "NIER_PARTICLE_COMPOSITE accepts full, tiles, quad or both" >&2; exit 2 ;;
esac
bridge="$base/bridge/run.sh"
[[ -x $bridge ]] || { echo "Use a complete NVR installation." >&2; exit 1; }
case "${NIER_VK_RENDERER:-scene}" in
    off) export NIER_SCENE=0; exec "$bridge" "$@" ;;
    depth) export NIER_SCENE=0 ;;
    scene) export NIER_SCENE=1 ;;
    *) echo "NIER_VK_RENDERER accepts scene, depth or off" >&2; exit 2 ;;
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
    export NIER_SCENE=0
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
