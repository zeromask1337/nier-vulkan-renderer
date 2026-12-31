#!/usr/bin/env bash
# Per-title Steam launch wrapper for the tested x64 Steam executable under Proton.
set -euo pipefail
if [[ -f "${HOME:-}/.local/state/nier-devbench/agent-policy" ]]; then
    guard="$(dirname -- "${BASH_SOURCE[0]}")/../tools/devbench_guard.py"
    if [[ -f "$guard" ]]; then python3 -I -B "$guard" || exit $?; fi
fi
base=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
unset NVR_ENGINE_OPT_STAGED
if (( $# == 0 )); then
    printf '"%s/run.sh" %%command%%\n' "$base"
    exit 0
fi
mode=${NIER_RESOLVE:-queue}
case "$mode" in
    off) mode=control; export NIER_FILTERS=0 ;;
    control|reuse|copy|queue) ;;
    *) echo "NIER_RESOLVE must be off, control, reuse, copy or queue." >&2; exit 2 ;;
esac
args=("$@")
index=
for i in "${!args[@]}"; do
    case "${args[i]}" in
        */NieRAutomata.exe|NieRAutomata.exe)
            if [[ -n "$index" ]]; then echo "Ambiguous game arguments" >&2; exit 2; fi
            index=$i ;;
    esac
done
if [[ -z "$index" || "${SteamAppId:-}" != 524220 ]]; then
    echo "Expected the Steam command for NieR Automata (524220)" >&2
    exit 2
fi
exe=$(realpath -e -- "${args[index]}")
game=$(dirname -- "$exe")
if [[ "$(sha256sum -- "$exe" | cut -d' ' -f1)" != 09854c2d45d9a72e66357e72f50cee379bb2eafe35b3d64e5e88f4eddc8613fa ]]; then
    echo "Different game build. Launching with no experimental changes." >&2
    exec "$@"
fi
shopt -s nocaseglob nullglob
localmods=("$game"/{dinput8,dxgi,d3d11}.dl[l])
shopt -u nocaseglob nullglob
if (( ${#localmods[@]} )); then
    echo "An app-local graphics or input DLL already exists. Leaving it in charge." >&2
    exec "$@"
fi
# Do not install anything into the Steam library or shared Proton prefix.
# Only this temporary directory contains the game binary next to our DXVK DLLs.
# Restrict the input filter to a verified Steam launch.
export NIER_KEEP_WINDOW="${NIER_KEEP_WINDOW:-1}"
tmp=$(mktemp -d "$base/.run.XXXXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
cp --reflink=auto -p -- "$exe" "$tmp/NieRAutomata.exe"
unset NVR_SCREEN_MENU NVR_MENU_FILE
if [[ ${NIER_SCENE:-0} == 1 && ${NIER_FILTERS:-2} == 2 && ${NIER_FSR_MENU:-1} == 1 &&
      $mode != control ]]; then
    python3 -IB "$base/menu.py" "$tmp/NieRAutomata.exe" "$game"
    export NVR_SCREEN_MENU=1 NVR_MENU_FILE="Z:$base/../fsr-mode.txt"
fi
[[ -d "$tmp/data" ]] || ln -s -- "$game/data" "$tmp/"
ln -s -- "$game/steam_api64.dll" "$tmp/"
cp -- "$base/bin/"{d3d11,dxgi}.dll "$tmp/"
# Historical DXVK pairs have no host. Only advertise a private regular copy.
host="$base/bin/nier_engine_opt.dll"
if [[ -f "$host" && ! -L "$host" ]]; then
    cp -- "$host" "$tmp/"
    export NVR_ENGINE_OPT_STAGED=1
fi
args[index]="$tmp/NieRAutomata.exe"
case "${NIER_FPS:-unlimited}" in
    unlimited)
        "$base/setup-highfps.sh"
        cp -- "$base/deps/"{dinput8.dll,AutomataHighFPS.ini} "$tmp/"
        export WINEDLLOVERRIDES="dinput8=n,b${WINEDLLOVERRIDES:+;$WINEDLLOVERRIDES}"
        export DXVK_FRAME_RATE=0
        export DXVK_CONFIG="${DXVK_CONFIG:+$DXVK_CONFIG; }dxgi.syncInterval = 0; dxgi.maxFrameRate = 0"
        ;;
    stock) ;;
    *) echo "NIER_FPS must be unlimited or stock." >&2; exit 2 ;;
esac
export NIER_TILES="${NIER_TILES:-1}"
case "$NIER_TILES" in
    0|1) ;;
    *) echo "NIER_TILES must be 0 or 1." >&2; exit 2 ;;
esac
export NIER_SHORT_LOOP="${NIER_SHORT_LOOP:-1}"
case "$NIER_SHORT_LOOP" in
    0|1) ;;
    *) echo "NIER_SHORT_LOOP must be 0 or 1." >&2; exit 2 ;;
esac
export NIER_RESOLVE="$mode"
export NIER_FILTERS="${NIER_FILTERS:-2}"
case "$NIER_FILTERS" in
    0|1|2) ;;
    *) echo "NIER_FILTERS must be 0, 1 or 2." >&2; exit 2 ;;
esac
cd "$tmp"
"$base/shading/run.sh" "${args[@]}"
