#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/shading"
dest=$(mktemp -d)
trap 'rm -rf -- "$dest"' EXIT
mkdir -p "$dest"
glslc -O --target-env=vulkan1.2 src/tiles.comp -o "$dest/tile.spv"
spirv-dis "$dest/tile.spv" |sed -e '/OpCapability Shader$/a OpCapability SignedZeroInfNanPreserve' -e '/OpExecutionMode .* LocalSize /a OpExecutionMode %4 SignedZeroInfNanPreserve 32' |spirv-as --target-env spv1.5 -o "$dest/tile.spv"
spirv-val --target-env vulkan1.2 "$dest/tile.spv"
python - "$dest/tile.spv" > "$dest/tile_words.inc" <<'PY'
from pathlib import Path
import struct,sys
data=Path(sys.argv[1]).read_bytes()
print("static constexpr unsigned tileWords[]={")
for off in range(0,len(data),32):
    print("".join(f"0x{v[0]:08x}," for v in struct.iter_unpack("<I",data[off:off+32])))
print("};")
PY
sha256sum "$dest/tile.spv"
echo "a33d09e8c29e104d8a374199e856aa56e4666e9de448575353bf247ec65d707b  $dest/tile.spv" | sha256sum -c -
cp "$dest/tile_words.inc" src/
