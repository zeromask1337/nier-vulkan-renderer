# shellcheck shell=bash
# Sourced only for opt-in native builds. Keep the compiler invocation separate
# from linking so that ccache can track the source and all included headers.
command -v ccache >/dev/null || { echo "NVR_CCACHE=1 requires ccache" >&2; exit 1; }

nvr_compile() (
    local dir=$1 source=$2 object=$3 cxx=${CXX:-g++}
    shift 3
    if [[ $cxx == */* && $cxx != /* ]]; then cxx=$PWD/$cxx; fi
    # Tests generate new include directories for every run. Use relative
    # include paths and keep that temporary path out of DWARF and the key.
    CDPATH='' cd -- "$dir" || exit 1
    ccache "$cxx" "$@" -fdebug-prefix-map="$PWD"=. -c "$source" -o "$object"
)

nvr_cached_layer() (
    local dir=$1 name=$2 obj
    shift 2
    obj=$(mktemp --tmpdir="$dir" ".${name}.XXXXXXXX.o")
    trap 'rm -f -- "$obj"' EXIT
    nvr_compile "$dir" "$PWD/src/layer.cpp" "${obj##*/}" "$@" -I.
    "${CXX:-g++}" -shared -pthread -Wl,-z,defs,-z,relro,-z,now "$obj" -o "$dir/$name" -l:libcrypto.so.3
)
