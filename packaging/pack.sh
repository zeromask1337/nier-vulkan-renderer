#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
release=$(realpath -e "${1:?pass directory with clean bin/, check-gpu and licenses/}")
stage=$(mktemp -d ../.nvr-pack.XXXXXXXX)
trap 'rm -rf -- "$stage"' EXIT
p="$stage/nier-vulkan-2.8"
mkdir -p "$p"/{packaging,bridge/{src,bin,licenses}}
cp packaging/{run.sh,install.sh,README.md,NOTICES.md} "$p/"
cp packaging/check-gpu.cpp "$release/check-gpu" "$p/packaging/"
cp bridge/src/nier_device.h "$p/bridge/src/"
cp run.sh "$p/engine.sh"
cp --parents build/nvr.{so,json} bridge/{run.sh,setup-highfps.sh,menu.py,english.py} bridge/shading/{run.sh,build/nier.so,build/nier.json} "$p/"
cp bridge/licenses/* temporal/LICENSE-FidelityFX.txt "$release"/licenses/* "$p/bridge/licenses/"
cmp bridge/bin/screen.bin "$release/bin/screen.bin"
cp "$release"/bin/{screen.bin,d3d11.dll,dxgi.dll} "$p/bridge/bin/"
(cd "$p"; find . -type f -printf '%P\0' | LC_ALL=C sort -z | xargs -0 sha256sum >../manifest; mv ../manifest SHA256SUMS)
python3 -B - "$p" <<'PY'
from pathlib import Path
import sys,zipfile
p=Path(sys.argv[1])
name="NieR-Vulkan-2.8-Proton.zip"
paths=('/home/','/run/','/tmp/','na-render',str(Path.home()))
forbidden=[path.encode(codec) for path in paths for codec in ('utf-8','utf-16le')]
with zipfile.ZipFile(p.parent/name,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=9) as z:
    for f in sorted(p.rglob("*")):
        if f.is_dir(): continue
        data=f.read_bytes()
        if f.is_symlink() or f.suffix.lower() in {'.exe','.dat','.cpk','.rdc','.ini'} or f.name.lower()=='dinput8.dll' or any(b in data for b in forbidden):
            raise ValueError(f)
        z.write(f,f.relative_to(p.parent))
(p.parent/name).replace(Path.cwd().parent/name)
PY
(cd ..;sha256sum NieR-Vulkan-2.8-Proton.zip >NieR-Vulkan-2.8-SHA256SUMS)
