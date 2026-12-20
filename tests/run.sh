#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
./build.sh "$temp"
./bridge/build-layer.sh "$temp/bridge"
flags=(-std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all
       -fno-omit-frame-pointer -Wall -Wextra -Wpedantic -Werror
       -Isrc -I"$temp" -Ibridge/shading/src)
for test in modes device vertex bilateral contour palette probes spatial streams renderer; do
    echo "Testing $test"
    "${CXX:-g++}" "${flags[@]}" "tests/$test.cpp" -o "$temp/$test" -l:libcrypto.so.3 -pthread
    "$temp/$test"
done
for binary in "$temp"/*.spv; do
    cmp "$binary" "build/${binary##*/}"
done
cmp "$temp/shaders.hpp" build/shaders.hpp
cmp "$temp/contour_words.hpp" build/contour_words.hpp
cmp "$temp/nvr.json" build/nvr.json
cmp "$temp/bridge/nier.json" bridge/shading/build/nier.json
test "$(./run.sh)" = "\"$PWD/run.sh\" %command%"
if NIER_VK_RENDERER=invalid ./run.sh /usr/bin/true 2>/dev/null; then exit 1; fi
if NIER_FSR=typo ./run.sh /usr/bin/true 2>/dev/null; then exit 1; fi
if NIER_FSR=quality NIER_VK_RENDERER=off ./run.sh /usr/bin/true 2>/dev/null; then exit 1; fi
if SteamAppId=0 ./run.sh /usr/bin/true 2>/dev/null; then exit 1; fi
# Verify that a different game revision is forwarded without loading our layer.
printf '%s\n' '#!/bin/bash' 'test "$SteamAppId" = 524220 && test -z "${VK_INSTANCE_LAYERS:-}"' >"$temp/NieRAutomata.exe"
chmod +x "$temp/NieRAutomata.exe"
env -u VK_INSTANCE_LAYERS SteamAppId=524220 ./run.sh "$temp/NieRAutomata.exe"
echo "PASS fresh shaders, launch options and unsupported launch guards"
