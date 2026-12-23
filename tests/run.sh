#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
python3 -B tests/test_route.py
python3 -B tests/test_analysis.py
python3 -B tests/test_menu.py
temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
./build.sh "$temp"
./bridge/build-layer.sh "$temp/bridge"
flags=(-std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all
       -fno-omit-frame-pointer -Wall -Wextra -Wpedantic -Werror
       -Isrc -Ibridge/src -I"$temp" -Ibridge/shading/src)
post=()
geometry=()
extra=()
if [[ -n ${NVR_TEST_POST:-} ]]; then
    mkdir "$temp/post-ir"
    post=("$NVR_TEST_POST")
    extra=(post_ir ao_math pack)
fi
if [[ -n ${NVR_TEST_GEOMETRY:-} ]]; then
    geometry=("$NVR_TEST_GEOMETRY" "${NVR_TEST_R07:?supply the R07 event map}")
fi
for test in modes device vertex bilateral contour distortion palette probes spatial streams mesh cull buffer_pool renderer sync cascade post seed_ext "${extra[@]}"; do
    echo "Testing $test"
    "${CXX:-g++}" "${flags[@]}" "tests/$test.cpp" -o "$temp/$test" -l:libcrypto.so.3 -pthread
    case "$test" in
        post) "$temp/$test" "${post[@]}" ;;
        seed_ext) "$temp/$test" "${geometry[@]}" ;;
        post_ir|ao_math) "$temp/$test" "$NVR_TEST_POST" "$temp/post-ir" ;;
        pack) "$temp/$test" "$temp/packed" "$NVR_TEST_POST"/R{13,14,50}_BASE.spv ;;
        *) "$temp/$test" ;;
    esac
done
if (( ${#post[@]} )); then
    for binary in "$temp"/post-ir/*.spv; do
        spirv-val --target-env vulkan1.3 --scalar-block-layout "$binary"
        echo "PASS spirv-val ${binary##*/}"
    done
fi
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
for option in NIER_STREAMING NIER_GEOMETRY_CACHE NIER_FSR_ATTENUATION NIER_FSR_DIRECT NIER_FSR_MENU NIER_FSR_LIGHTING NIER_FSR_DEPTH NIER_KEEP_WINDOW NIER_FSR_REACTIVE NIER_COMPANIONS NIER_FSR_BATCH NIER_FSR_FOG; do
    if env "$option=typo" ./run.sh /usr/bin/true 2>/dev/null; then exit 1; fi
done
if NIER_FSR=quality NIER_VK_RENDERER=off ./run.sh /usr/bin/true 2>/dev/null; then exit 1; fi
if SteamAppId=0 ./run.sh /usr/bin/true 2>/dev/null; then exit 1; fi
# Verify that a different game revision is forwarded without loading our layer.
printf '%s\n' '#!/bin/bash' 'test "$SteamAppId" = 524220 && test -z "${VK_INSTANCE_LAYERS:-}"' >"$temp/NieRAutomata.exe"
chmod +x "$temp/NieRAutomata.exe"
env -u VK_INSTANCE_LAYERS SteamAppId=524220 ./run.sh "$temp/NieRAutomata.exe"
echo "PASS fresh shaders, launch options and unsupported launch guards"
