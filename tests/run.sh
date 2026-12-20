#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
./build.sh "$temp"
"${CXX:-g++}" -std=c++20 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer \
    -Wall -Wextra -Wpedantic -Werror -Isrc -I"$temp" tests/renderer.cpp \
    -o "$temp/unit" -l:libcrypto.so.3 -pthread
"$temp/unit"
for stage in depth rigid instanced skinned; do
    cmp "$temp/$stage.spv" "build/$stage.spv"
done
test "$(./run.sh)" = "\"$PWD/run.sh\" %command%"
if NIER_VK_RENDERER=invalid ./run.sh /usr/bin/true 2>/dev/null; then exit 1; fi
if SteamAppId=0 ./run.sh /usr/bin/true 2>/dev/null; then exit 1; fi
# Verify that a different game revision is forwarded without loading our layer.
printf '%s\n' '#!/bin/bash' 'test "$SteamAppId" = 524220 && test -z "${VK_INSTANCE_LAYERS:-}"' >"$temp/NieRAutomata.exe"
chmod +x "$temp/NieRAutomata.exe"
env -u VK_INSTANCE_LAYERS SteamAppId=524220 ./run.sh "$temp/NieRAutomata.exe"
echo "PASS fresh shaders, launch options and unsupported launch guards"
