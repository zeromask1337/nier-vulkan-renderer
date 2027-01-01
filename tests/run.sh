#!/bin/bash
set -euo pipefail
if [[ -f "${HOME:-}/.local/state/nier-devbench/agent-policy" ]]; then
    guard="$(dirname -- "${BASH_SOURCE[0]}")/../tools/devbench_guard.py"
    if [[ -f "$guard" ]]; then python3 -I -B "$guard" || exit $?; fi
fi
cd "$(dirname "$0")/.."
# Keep the original post shader fixtures byte-exact. ao_v3 tests all modes separately.
export NIER_AO_V3=0 NIER_AO_TAPS=0
export NIER_SHADING_EXT=0 NIER_R26_EXT=0 NIER_PARTICLES_EXT=0 NIER_FSR_OPTS=0
unset NIER_MSAA NIER_FOG NIER_EFFECT_FOG_ALIAS NIER_PARTICLE_HALF NIER_PARTICLE_WORK NIER_PARTICLE_COMPOSITE
unset NIER_PARTICLE_PRESET NIER_SPRITE_BATCH
if [[ ${NVR_CCACHE:-0} == 1 ]]; then
    source tools/ccache.sh
fi
python3 -B tests/test_route.py
python3 -B tests/test_analysis.py
python3 -B tests/test_paired.py
python3 -B tests/test_menu.py
temp=$(mktemp -d)
trap 'rm -rf -- "$temp"' EXIT
./build.sh "$temp"
./bridge/build-layer.sh "$temp/bridge"
flags=(-std=c++20 -O1 -g "-fsanitize=address,undefined" -fno-sanitize-recover=all
       -fno-omit-frame-pointer -Wall -Wextra -Wpedantic -Werror)
compile_test() {
    local name=$1 cxx=${CXX:-g++} root=$PWD
    shift
    if [[ ${NVR_CCACHE:-0} == 1 ]]; then
        nvr_compile "$temp" "$root/tests/$name.cpp" "$name.o" "${flags[@]}" "$@" -pthread \
            -I"$root/src" -I"$root/bridge/src" -I. -Ibridge -I"$root/bridge/shading/src"
        "$cxx" -fsanitize=address,undefined "$temp/$name.o" -o "$temp/$name" -l:libcrypto.so.3 -pthread
    else
        "$cxx" "${flags[@]}" -Isrc -Ibridge/src -I"$temp" -I"$temp/bridge" -Ibridge/shading/src \
            "$@" "tests/$name.cpp" -o "$temp/$name" -l:libcrypto.so.3 -pthread
    fi
}
echo "Testing engine_opt"
compile_test engine_opt
python3 -B tests/test_engine_opt.py "$temp/engine_opt"
post=()
geometry=()
extra=()
if [[ -n ${NVR_TEST_POST:-} ]]; then
    mkdir "$temp/post-ir"
    post=("$NVR_TEST_POST" "$temp/post-ir")
    extra=(post_ir ao_math pack)
fi
if [[ -n ${NVR_TEST_GEOMETRY:-} ]]; then
    geometry=("$NVR_TEST_GEOMETRY" "${NVR_TEST_R07:?supply the R07 event map}")
fi
if [[ -n ${NVR_TEST_R26:-} ]]; then
    mkdir "$temp"/{readers-ir,direct-input}
    python3 -B - "$NVR_TEST_R26/rewrite.csv" > "$temp/readers" <<'PYTHON'
import csv, sys
with open(sys.argv[1]) as f:
    for row in csv.DictReader(f):
        print(*(row[k] for k in ('tag','rank','mask','profile','cube','original','compiled')))
PYTHON
    extra+=(r26 r26_probe)
    if [[ -n ${NVR_TEST_SLOTS:-} ]]; then extra+=(r26_light); fi
fi
if [[ -n ${NVR_TEST_SLOTS:-} ]]; then extra+=(post_math); fi
if [[ -n ${NVR_TEST_BLOOM:-} ]]; then extra+=(bloom); fi
if [[ -n ${NVR_TEST_C2_WRITER:-} ]]; then extra+=(coarse_runtime); fi
if [[ -n ${NVR_TEST_C2_MATRIX:-} ]]; then extra+=(coarse_ir); mkdir "$temp/coarse"; fi
for test in sprite_probe sprite_geometry sprite_batch particle_bounds half_fast half_inputs half_composite half_packets modes device vertex bilateral contour distortion palette probes spatial streams mesh cull buffer_pool renderer sync cascade post seed_ext effects_seed "${extra[@]}"; do
    echo "Testing $test"
    math=()
    case "$test" in r26_probe|r26_light|post_math|ao_math) math=(-ffp-contract=off -march=native);; esac
    compile_test "$test" "${math[@]}"
    case "$test" in
        bloom) "$temp/$test" "$NVR_TEST_BLOOM"/{displayVS,BLOOM_BASE}.spv ;;
        coarse_runtime) "$temp/$test" "${NVR_TEST_C2_READER:?supply a live reader}" "$NVR_TEST_C2_WRITER" ;;
        coarse_ir) "$temp/$test" "$temp/coarse" < "$NVR_TEST_C2_MATRIX" ;;
        post) "$temp/$test" "${post[@]}" ;;
        seed_ext) "$temp/$test" "${geometry[@]}" ;;
        post_ir) "$temp/$test" "$NVR_TEST_POST" "$temp/post-ir" ;;
        ao_math)
            "$temp/$test" "$NVR_TEST_POST" "$temp/post-ir"
            "$temp/$test" "$NVR_TEST_POST" "$temp/post-ir" "$temp/post-ir/R16.spv" ;;
        r26) "$temp/$test" "$temp/readers" "$temp/readers-ir" ;;
        r26_probe) "$temp/$test" "$NVR_TEST_R26/spv" "$temp/direct-input" "$temp/readers-ir" ;;
        r26_light) "$temp/$test" "$NVR_TEST_R26/spv" "$temp/readers-ir" "$NVR_TEST_SLOTS/light21/private" ;;
        post_math) "$temp/$test" "$NVR_TEST_SLOTS" ;;
        pack) "$temp/$test" "$temp/packed" "$NVR_TEST_POST"/R{13,14,50}_BASE.spv ;;
        *) "$temp/$test" ;;
    esac
done
for binary in "$temp"/{post-ir,readers-ir}/*.spv; do
    [[ -e "$binary" ]] || continue
    spirv-val --target-env vulkan1.3 --scalar-block-layout "$binary"
    # The unmodified v2.8 post rewrites retain the input SPIR-V 1.6 header.
    case "${binary##*/}" in
        R26_*|R16.spv|R50_fast.spv|R50_fused.spv)
            spirv-val --target-env vulkan1.2 --scalar-block-layout "$binary" ;;
    esac
    echo "PASS spirv-val ${binary##*/}"
done
(cd "$temp" && sha256sum -c - <<'HASHES'
f93403a47e60fb23908b4ede4cd5043d2d082732f0538dccd766d735b7a18b8d  motion_discard.spv
408e763ce1de7a34631ed5363a3729380da34cbbc12e6454819ecfcce99c085c  cascade_c4.spv
f9db39b2acc51fcb6083665fc47d324f49d01ba78184c082d8c9f1f6362d8f52  bloom_a.spv
ce2b09edeabdd49eeaa286718c98f8bd6653d1f219f306a9f71a222ba722d37e  bridge/tiles_a.spv
ba0fceb8a26484d013e4c447a54bd426ae8b6906bc8fa17fae67866985d0defe  bridge/tiles_ctwo.spv
08b18d9a31055ae13cb6cd58620c9e1bae7112ea41d5f924df31fa69746c1488  bridge/tiles_cfull.spv
HASHES
)
for binary in "$temp"/*.spv; do
    cmp "$binary" "build/${binary##*/}"
done
diff -r "$temp/v3" build/v3
diff -r "$temp/v32" build/v32
cmp "$temp/shaders.hpp" build/shaders.hpp
cmp "$temp/contour_fast.hpp" build/contour_fast.hpp
cmp "$temp/contour_words.hpp" build/contour_words.hpp
cmp "$temp/nvr.json" build/nvr.json
cmp "$temp/bridge/nier.json" bridge/shading/build/nier.json
test "$(./run.sh)" = "\"$PWD/run.sh\" %command%"
if NIER_VK_RENDERER=invalid ./run.sh /usr/bin/true 2>/dev/null; then exit 1; fi
if NIER_DISTANCE=typo ./run.sh /usr/bin/true 2>/dev/null; then exit 1; fi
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
if env -u VK_INSTANCE_LAYERS SteamAppId=524220 NIER_PARTICLE_HALF=typo ./run.sh "$temp/NieRAutomata.exe" 2>/dev/null; then exit 1; fi
for half in off 0 all 1 first second third; do
    env -u VK_INSTANCE_LAYERS SteamAppId=524220 NIER_PARTICLE_HALF="$half" ./run.sh "$temp/NieRAutomata.exe"
done
if env -u VK_INSTANCE_LAYERS SteamAppId=524220 NIER_PARTICLE_COMPOSITE=typo ./run.sh "$temp/NieRAutomata.exe" 2>/dev/null; then exit 1; fi
for path in full tiles quad both; do
    env -u VK_INSTANCE_LAYERS SteamAppId=524220 NIER_PARTICLE_COMPOSITE="$path" ./run.sh "$temp/NieRAutomata.exe"
done
for option in NIER_PARTICLE_PRESET NIER_PARTICLE_WORK NIER_SPRITE_BATCH; do
    if env "$option=typo" ./run.sh /usr/bin/true 2>/dev/null; then exit 1; fi
done
printf '%s\n' '#!/bin/bash' 'test "$NIER_PARTICLE_WORK/$NIER_PARTICLE_HALF/$NIER_SPRITE_BATCH" = "$EXPECT"' >"$temp/NieRAutomata.exe"
for choice in 'off' 'trace' 'pack' 'replay'; do
    env SteamAppId=524220 EXPECT="both/all/$choice" NIER_PARTICLE_PRESET=combined \
        NIER_SPRITE_BATCH="$choice" ./run.sh "$temp/NieRAutomata.exe"
done
env SteamAppId=524220 EXPECT='alpha/off/' NIER_PARTICLE_PRESET=combined NIER_PARTICLE_WORK=alpha \
    NIER_PARTICLE_HALF=off ./run.sh "$temp/NieRAutomata.exe"
env SteamAppId=524220 EXPECT='//' ./run.sh "$temp/NieRAutomata.exe"
echo "PASS fresh shaders, launch options and unsupported launch guards"
echo "Testing ao_v3 and ao_taps"
compile_test "ao_v3"
"$temp/ao_v3" "${NVR_TEST_POST:-}" "$temp"
for target in vulkan1.2 vulkan1.3; do
    for binary in "$temp"/{v3/,v32/,bridge/,coarse/,}*.spv; do
        [[ -e "$binary" ]] || continue
        spirv-val --target-env "$target" --scalar-block-layout "$binary"
    done
    echo "PASS authored shaders and available AO tap rewrites $target"
done
if [[ -n ${NVR_TEST_DXVK:-} ]]; then
    python3 -B tests/release_join.py "$NVR_TEST_DXVK"
    python3 -B tests/bridge30.py "$NVR_TEST_DXVK"
fi

# Private replay root has cache/<input SHA>.spv and ir/<packed 1x SHA>.spv.
# Never write results into the fixture tree.
if [[ -n ${NVR_TEST_V32:-} ]]; then
    mkdir "$temp/new"
    for test in v32_shading v32_particles; do
        echo "Testing $test"
        compile_test "$test"
        SteamAppId=524220 NIER_SCENE=1 NVR_SCREEN_MENU=1 NIER_FSR_ATTENUATION=1 \
            "$temp/$test" "$NVR_TEST_V32" "$temp/new"
    done
    SteamAppId=524220 NIER_SCENE=1 NVR_SCREEN_MENU=1 NIER_FSR_ATTENUATION=1 NIER_MSAA=4 \
        "$temp/v32_shading" "$NVR_TEST_V32" "$temp/new"
    if [[ -x "$temp/r26_probe" ]]; then
        "$temp/r26_probe" "$temp/new" "$temp/new" "$temp/new" zones
    fi
    if [[ -x "$temp/r26_light" ]]; then
        "$temp/r26_light" "$temp/new" "$temp/new" "$NVR_TEST_SLOTS/light21/private" zones
    fi
fi

# Optional v3.3 fixtures are linked modules named by SHA-256.
mkdir "$temp/v33"
for test in v33_effects v33_fog; do
    echo "Testing $test"
    compile_test "$test"
    "$temp/$test" "${NVR_TEST_V33:-}" "$temp/v33"
done
if [[ -n ${NVR_TEST_SPIRV_REPLAY:-} ]]; then
    echo "Testing Desert shading"
    compile_test desert
    "$temp/desert" "$NVR_TEST_SPIRV_REPLAY" "$NVR_TEST_SPIRV_REPLAY_SHA256" "$temp/v33"
fi
python3 -B tests/validate_spv.py "$temp"
if [[ -n ${NVR_TEST_SAVE_SPV:-} ]]; then
    (cd "$temp"; find . -name '*.spv' -exec cp --parents -t "$NVR_TEST_SAVE_SPV" -- {} +)
fi
