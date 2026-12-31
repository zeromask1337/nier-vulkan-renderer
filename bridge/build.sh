#!/usr/bin/env bash
# Build the standalone optimizer host and the patched DXVK pair.
set -euo pipefail
if [[ -f "${HOME:-}/.local/state/nier-devbench/agent-policy" ]]; then
    guard="$(dirname -- "${BASH_SOURCE[0]}")/../tools/devbench_guard.py"
    if [[ -f "$guard" ]]; then python3 -I -B "$guard" || exit $?; fi
fi
# Cooperate with the lab's exclusive frame-timing lock. The launcher
# never takes this lock. Set NVR_BENCH_LOCK for a separate test workspace.
if [[ -n ${NVR_BENCH_LOCK:-} || -n ${XDG_RUNTIME_DIR:-} ]]; then
    exec 7>>"${NVR_BENCH_LOCK:-$XDG_RUNTIME_DIR/nvr-benchmark.lock}"
    flock -s 7
fi
base=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd -P)
out=${1:-"$base/rebuilt"}
mkdir -p "$out"
out=$(realpath "$out")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
# Meson's cross file names the MinGW compilers explicitly. Use ccache's
# compiler-name mode for this invocation only, even on a reused Meson tree.
if [[ ${NVR_BRIDGE_CCACHE:-0} == 1 ]]; then
    cache=$(type -P ccache) || { echo "NVR_BRIDGE_CCACHE=1 requires ccache" >&2; exit 1; }
    cache=$(realpath -- "$cache")
    mkdir "$work/compilers"
    for compiler in x86_64-w64-mingw32-{gcc,g++}; do
        ln -s "$cache" "$work/compilers/$compiler"
    done
    export PATH="$work/compilers:$PATH"
fi
if [[ -n ${CACHE_DIR:-} ]]; then
    mkdir -p -- "$CACHE_DIR"
    CACHE_DIR=$(realpath -- "$CACHE_DIR")
fi
if [[ -n ${BUILD_DIR:-} ]]; then
    mkdir -p -- "$BUILD_DIR"
    BUILD_DIR=$(realpath -- "$BUILD_DIR")
    [[ "$BUILD_DIR" != / && "$BUILD_DIR" != "$base" ]] || exit 2
    exec 9>"$BUILD_DIR/.nvr-lock"
    flock -n 9 || { echo "Build directory busy." >&2; exit 1; }
fi
cd "$work"
# Keep the host independent of the DXVK C++ ABI and all development proxies.
for unit in host trampoline; do
    x86_64-w64-mingw32-g++ -std=c++20 -D_WIN32_WINNT=0x0a00 -O2 -Wall -Wextra -Wpedantic -Werror \
        -fno-exceptions -fno-rtti -ffile-prefix-map="$base"=bridge \
        -c "$base/opt/$unit.cpp" -o "$unit.o"
done
x86_64-w64-mingw32-g++ -shared -static -Wl,--exclude-all-symbols,--no-insert-timestamp \
    -Wl,--dynamicbase,--high-entropy-va,--nxcompat host.o trampoline.o -lbcrypt -lpsapi \
    -o nier_engine_opt.dll
extract() {
    local repo=$1 commit=$2 expected=$3 dir=$4
    local file="archive.tgz"
    if [[ -n ${CACHE_DIR:-} && -f "$CACHE_DIR/$expected.tgz" ]]; then
        cp -- "$CACHE_DIR/$expected.tgz" "$file"
    else
        curl -fsSL --retry 3 "https://codeload.github.com/$repo/tar.gz/$commit" -o "$file"
    fi
    printf '%s  %s\n' "$expected" "$file" | sha256sum --check
    if [[ -n ${CACHE_DIR:-} && ! -e "$CACHE_DIR/$expected.tgz" ]]; then
        local tmp
        tmp=$(mktemp "$CACHE_DIR/.nvr-XXXXXXXX")
        cp -- "$file" "$tmp"
        mv -f -- "$tmp" "$CACHE_DIR/$expected.tgz"
    fi
    mkdir -p "$dir"
    bsdtar -xf archive.tgz -C "$dir" --strip-components=1
}
extract doitsujin/dxvk 4ea31ab2500c3f4 5953794e401caa725ff295bc387aa0de7863dd88b9440efdaddb8e2b75bf1df5 dxvk
extract KhronosGroup/Vulkan-Headers 5d94bb4dcc968cccce1f601324fcaf3eda92a52b 76d4353587a983b2c77bbcfa86e32f8053e1c0dbc796c4469094f61322c1b669 dxvk/include/vulkan
extract KhronosGroup/SPIRV-Headers 04f10f650d514df88b76d25e83db360142c7b174 1b220e3eec1714f0451b0e3652979bd280edf10893f617837b88e6359a804ded dxvk/include/spirv
extract doitsujin/dxbc-spirv 2221a8497235fd6a75e105272f5f408dbc1cc436 162f6d95dd65eeb9455950610d864e7b29ca8429512d46df948bdf10753e76c5 dxvk/subprojects/dxbc-spirv
extract KhronosGroup/SPIRV-Headers c8ad050fcb29e42a2f57d9f59e97488f465c436d 5b6f38b430f1c68c7395c570053403da14eb4cecc7fcb4040e7a5248c2f63874 dxvk/subprojects/dxbc-spirv/submodules/spirv_headers
extract doitsujin/libdisplay-info 275e6459c7ab1ddd4b125f28d0440716e4888078 c83c3e600f90a3ac98932e9259de62ad8ad3a65dd5efb1d2abcb1e4d1c8f494a dxvk/subprojects/libdisplay-info
cd dxvk
patch --batch --fuzz=0 -p1 < "$base/src/dxvk-nier.patch"
patch --batch --fuzz=0 -p1 < "$base/src/lighting.patch"
patch --batch --fuzz=0 -p1 < "$base/src/scene.patch"
patch --batch --fuzz=0 -p1 < "$base/src/temporal.patch"
patch --batch --fuzz=0 -p1 < "$base/src/streaming.patch"
patch --batch --fuzz=0 -p1 < "$base/src/window.patch"
patch --batch --fuzz=0 -p1 < "$base/src/companion.patch"
patch --batch --no-backup-if-mismatch --fuzz=0 -p1 < "$base/src/menu.patch"
patch --batch --fuzz=0 -p1 < "$base/src/render-graph.patch"
patch --batch --fuzz=0 -p1 < "$base/src/v30.patch"
patch --batch --fuzz=0 -p1 < "$base/src/v31.patch"
patch --batch --fuzz=0 -p1 < "$base/src/v32.patch"
patch --batch --fuzz=0 -p1 < "$base/src/v33.patch"
patch --batch --fuzz=0 -p1 < "$base/src/v34.patch"
patch --batch --fuzz=0 -p1 < "$base/src/v38.patch"
patch --batch --fuzz=0 -p1 < "$base/src/v39.patch"
patch --batch --fuzz=0 -p1 < "$base/src/desert.patch"
glslangValidator -V --target-env vulkan1.2 --vn nvrWindCode -o src/dxvk/nvr_wind_spv.h "$base/src/wind.comp"
as --64 -o "$work/screen.o" "$base/src/screen.s"
ld -T "$base/src/screen.ld" -o "$out/screen.bin" "$work/screen.o"
cp "$base"/src/nier_{window,opt_loader}.h src/dxgi/
mkdir -p src/dxvk/temporal
cp "$base"/../temporal/{graph,motion,api,input_views,interface,taau}.hpp \
    "$base"/../temporal/generated/{fsr_*,taau_shaders}.hpp src/dxvk/temporal/
cp "$base"/../temporal/bridge.hpp src/dxvk/temporal.hpp
cp "$base"/../temporal/modes.hpp src/util/nvr_fsr.h
cp "$base"/src/nier_msaa.h src/util/
cp src/util/nier_msaa.h src/dxvk/
cp "$base"/src/nier_{device,graph,sync,vertex}.h src/dxvk/
cp "$base"/src/nier_effects.h src/dxvk/
cp "$base"/shading/src/rewrite.hpp src/dxvk/nier_shade.h
cp "$base"/shading/src/shaders.inc src/dxvk/
cp "$base"/src/nier_{buffer_pool,geometry,probe,program,retire,spatial,stream,surface,transform_cache,views}.h src/d3d11/
cp "$base"/src/nier_sprite{,_batch,_geometry}.h src/d3d11/
cp "$base"/src/nier_sprite_pipeline.cpp src/dxvk/
cp "$base"/../src/{msaa,material,particle_work,particles,sprite_shader}.hpp src/dxvk/
# EXTRA_SOURCES marks the injection point for diagnostic-only files.
if [[ ${NVR_LAB:-} = screen ]]; then
    cp "$base/../lab/n195/lean.h" src/util/timing.h
    sed -i '1i#include "../util/timing.h"' src/d3d11/d3d11_context.cpp src/dxvk/temporal.hpp
    sed -i 's/nvr_fsr::scene(info, nvr_fsr::seed)/nvr_fsr::scene(info, nvr_fsr::seed \&\& !(n195::bits()\&1))/' src/d3d11/d3d11_context.cpp
    sed -i 's/return nvr_fsr::sampleInputs;/return bool(n195::bits()\&8);/' src/dxvk/temporal.hpp
elif [[ ${NVR_LAB:-} = lean ]]; then
    cp "$base/../lab/n195/lean.h" src/util/timing.h
    patch --batch --fuzz=0 -p1 < "$base/../lab/lean.patch"
elif [[ ${NVR_LAB:-} = sequence ]]; then
    cp "$base/../lab/n195/lean.h" src/util/timing.h
    cp "$base/../lab/sequence.hpp" src/dxvk/
    python3 -B "$base/../lab/sequence.py" src/dxvk/temporal.hpp
fi
if [[ -n ${BUILD_DIR:-} ]]; then
    # Stage from verified upstream inputs on every invocation. Reuse object
    # files by retaining timestamps of equal sources. No recursive deletion.
    python3 -B "$base/sync-source.py" "$work/dxvk" "$BUILD_DIR/nvr-dxvk"
    cd "$BUILD_DIR/nvr-dxvk"
fi
declare -a opts=()
if [[ -f build/meson-private/coredata.dat ]]; then opts+=(--reconfigure); fi
meson setup "${opts[@]}" --cross-file build-win64.txt --buildtype release --strip \
    -Denable_d3d8=false -Denable_d3d9=false -Denable_d3d10=false \
    -Doptimization=2 --wrap-mode=nodownload build
ninja -C build -j "${JOBS:-6}" src/d3d11/d3d11.dll src/dxgi/dxgi.dll
cp build/src/{d3d11/d3d11,dxgi/dxgi}.dll "$out/"
cp "$work/nier_engine_opt.dll" "$out/"
# GNU strip otherwise replaces the zero PE timestamp with the build date.
SOURCE_DATE_EPOCH=0 x86_64-w64-mingw32-strip "$out"/{d3d11,dxgi,nier_engine_opt}.dll
