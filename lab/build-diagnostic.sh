#!/usr/bin/env bash
# Build the profiling or sequence bridge against the matching player source.
# The shared rendering and launcher code is taken from the player tree directly.
set -euo pipefail
if [[ -f "${HOME:-}/.local/state/nier-devbench/agent-policy" ]]; then
    guard="$(dirname -- "${BASH_SOURCE[0]}")/../tools/devbench_guard.py"
    if [[ -f "$guard" ]]; then python3 -I -B "$guard" || exit $?; fi
fi
umask 077
lab=$(cd -- "$(dirname -- "$0")" && pwd -P)
src=$(realpath -e -- "${PLAYER_SRC:-$lab/..}")
dst=$(realpath -m -- "${1:?pass a new output directory outside the source tree}")
case "${NVR_LAB:=lean}" in
    lean|sequence|screen) ;;
    *) echo 'NVR_LAB must be screen, lean or sequence' >&2; exit 2 ;;
esac
export NVR_LAB
[[ $dst != "$src" && $dst != "$src/"* && $dst != "$lab/"* ]] || exit 2
cd "$src"
[[ -f bridge/src/companion.patch && -f temporal/motion.comp ]] || {
    echo 'Set PLAYER_SRC to the unpacked NVR 2.3 directory.' >&2
    exit 2
}
mkdir -- "$dst"
mkdir -p "$dst"/{tools,bridge/{src,bin,shading},lab/n195}
cp -R src shaders temporal build.sh nvr.json run.sh "$dst/"
cp tools/{compile,contour}.py "$dst/tools/"
cp bridge/sync-source.py bridge/{build,build-layer,run,setup-highfps}.sh "$dst/bridge/"
cp bridge/{menu,english}.py "$dst/bridge/"
cp -R bridge/src/. "$dst/bridge/src/"
cp -R bridge/shading/{src,nier.json,run.sh} "$dst/bridge/shading/"
cp "$lab"/{lean.patch,sequence.py,sequence.hpp} "$dst/lab/"
cp "$lab/n195/lean.h" "$dst/lab/n195/"
cd "$dst"
if [[ $NVR_LAB == screen ]]; then
    cp "$lab/screen.h" src/
    cp "$lab/screen.h" bridge/shading/src/
    python3 -B "$lab/screen.py"
fi
bash ./build.sh
bash ./bridge/build-layer.sh "$dst/bridge/shading/build"
# Linux Vulkan include overrides must not leak into the Windows cross build.
env -u C_INCLUDE_PATH -u CPLUS_INCLUDE_PATH bash ./bridge/build.sh bridge/bin
printf 'Built %s diagnostic at %s\n' "$NVR_LAB" "$dst"
