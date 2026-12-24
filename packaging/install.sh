#!/usr/bin/env bash
# A per-user copy, with no edits to Steam's configuration or library.
set -euo pipefail
umask 077
cd -- "$(dirname -- "$0")"
if (( $# )); then echo 'Usage: bash install.sh' >&2; exit 2; fi
parent="${XDG_DATA_HOME:-$HOME/.local/share}"
dest="$parent/nier-vulkan-3.0"
[[ $parent == /* ]] || { echo 'XDG_DATA_HOME must be absolute.' >&2; exit 2; }
if [[ -e "$dest" || -L "$dest" ]]; then
    echo "Install already exists at $dest. Move it aside first, or use run.sh from this directory." >&2
    exit 1
fi
sha256sum --quiet -c SHA256SUMS
mkdir -p -- "$parent"
stage=$(mktemp -d "$parent/.nvr23.XXXXXXXX")
trap 'rm -rf -- "$stage"' EXIT
cp -- SHA256SUMS "$stage/"
while IFS= read -r line; do
    path=${line:66}
    [[ $path =~ ^[a-zA-Z0-9_./+-]+$ && $path != /* && $path != *..* && -f $path && ! -L $path ]] || exit 1
    cp --parents -- "$path" "$stage/"
done <SHA256SUMS
(cd "$stage"; sha256sum --quiet -c SHA256SUMS
 chmod u+x run.sh engine.sh install.sh bridge/*.sh bridge/shading/run.sh packaging/check-gpu)
mv -Tn -- "$stage" "$dest"
[[ ! -e $stage ]] || exit 1
trap - EXIT
echo "Installed in $dest"
"$dest/run.sh" --check
