#!/usr/bin/env bash
# Public entry point. Choose the profile before preparing any game files.
set -euo pipefail
base=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
if (( $# == 0 )); then
    printf '"%s/run.sh" %%command%%\n' "$base"
    exit 0
fi
profile=${NIER_PROFILE:-auto}
case "$profile" in auto|full|msaa) ;; *) echo "NIER_PROFILE accepts auto, full or msaa." >&2; exit 2;; esac
if [[ $1 == --check && $# == 1 ]]; then
    (cd "$base"; sha256sum --quiet -c SHA256SUMS)
    echo 'Package checksums OK'
    if "$base/packaging/check-gpu"; then
        echo 'Full GPU check passed. Automatic profile selects Full.'
    else
        echo 'Automatic profile selects experimental MSAA. Full is unavailable.'
    fi
    echo 'Steam Launch Options'
    printf '"%s/run.sh" %%command%%\n' "$base"
    exit 0
fi
if [[ ${SteamAppId:-} != 524220 ]]; then echo "Use with Steam AppID 524220 only." >&2; exit 2; fi
if [[ $profile != msaa ]]; then
    if "$base/packaging/check-gpu"; then
        export NIER_FSR="${NIER_FSR:-balanced}" NIER_FOG="${NIER_FOG:-compact}" NIER_GEOMETRY_CACHE="${NIER_GEOMETRY_CACHE:-1}"
        export NIER_DISTANCE="${NIER_DISTANCE:-depth}"
        echo 'NVR 2.9 Full selected' >&2
        exec "$base/engine.sh" "$@"
    elif [[ $profile == full ]]; then
        echo 'NVR Full unavailable. Passing through the Steam command.' >&2
        exec "$@"
    fi
fi
# Only the explicit Vulkan shading layer. No replacement DXVK, timing
# library, executable copy, FSR preference, menu or game archive changes.
exe=
for arg in "$@"; do
    case "$arg" in
        */NieRAutomata.exe|NieRAutomata.exe)
            [[ -z "$exe" ]] || { echo "Ambiguous game arguments" >&2; exit 2; }
            exe=$(realpath -e -- "$arg");;
    esac
done
if [[ -z $exe ]]; then echo "Missing NieRAutomata.exe" >&2; exit 2; fi
game=$(dirname -- "$exe")
shopt -s nocaseglob nullglob
mods=("$game"/{dinput8,dxgi,d3d11}.dl[l])
if (( ${#mods[@]} )) || [[ $(sha256sum -- "$exe" | cut -d' ' -f1) != 09854c2d45d9a72e66357e72f50cee379bb2eafe35b3d64e5e88f4eddc8613fa ]]; then
    echo 'NVR MSAA skipped due to game revision or conflicting local DLL.' >&2
    exec "$@"
fi
echo 'NVR 2.9 MSAA selected. Requires in-game MSAA and matching shaders.' >&2
export NIER_TILES=0 NIER_SHORT_LOOP=0 NIER_SCENE=0
exec "$base/bridge/shading/run.sh" "$@"
