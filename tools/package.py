#!/usr/bin/env python3
"""Build a relocatable release and a separate, asset-free validation kit."""
import argparse
import hashlib
from pathlib import Path
import stat
import tempfile
import zipfile

src = Path(__file__).resolve().parents[1]
root = src.parent
bridge = src / 'bridge'

# Include only our own sources, approved upstream components and built modules.
# Do not follow symlinks or collect a user's installed frame timing dependency.
def collect(base, patterns):
    files = {}
    for pattern in patterns:
        for path in sorted(base.glob(pattern)):
            name = path.relative_to(base).as_posix()
            if path.resolve() != path or not path.is_file():
                raise ValueError(f'not a regular project file {name}')
            if not all(c.isascii() and (c.isalnum() or c in '-._/') for c in name):
                raise ValueError(f'unsafe archive member {name}')
            if path.suffix.lower() in {'.exe', '.rdc', '.dat', '.sav', '.ini', '.png', '.pyc'}:
                raise ValueError(f'private input {name}')
            files[name] = path
    return files

def manifest(files):
    rows = (f'{hashlib.sha256(p.read_bytes()).hexdigest()}  {n}\n'
            for n,p in sorted(files.items()))
    return ''.join(rows)

def record(base, files, refresh):
    path = base / 'SHA256SUMS'
    if refresh:
        if path.is_symlink():
            raise ValueError(path)
        path.write_text(manifest(files), encoding='ascii')
    if not path.is_file() or path.is_symlink() or path.read_bytes() != manifest(files).encode():
        raise ValueError(f'check inputs against {path} before running with --refresh')
    return path

def put(z, name, data, executable=False):
    item = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
    item.create_system = 3
    item.external_attr = (stat.S_IFREG | (0o755 if executable else 0o644)) << 16
    z.writestr(item, data, compress_type=zipfile.ZIP_DEFLATED, compresslevel=9)

def write(directory, release_name, folder, files):
    if 'SHA256SUMS' in files:
        raise ValueError('duplicate manifest')
    checksums = manifest(files).encode('ascii')
    path = directory / release_name
    with tempfile.TemporaryDirectory(dir=directory) as work:
        temp = Path(work) / release_name
        with zipfile.ZipFile(temp,'w') as z:
            for name,p in sorted(files.items()):
                put(z,folder+'/'+name,p.read_bytes(),p.suffix in {'.sh', '.py'})
            put(z,folder+'/SHA256SUMS',checksums)
        with zipfile.ZipFile(temp) as z:
            if len(z.infolist()) != len(files)+1 or z.testzip() is not None:
                raise ValueError('bad archive')
            for line in checksums.decode().splitlines():
                digest,name = line.split('  ',1)
                if hashlib.sha256(z.read(folder+'/'+name)).hexdigest() != digest:
                    raise ValueError(f'input changed while archiving {name}')
        temp.replace(path)
    print(f'{path.name}  {len(files)+1} files  {path.stat().st_size} bytes')
    return path

def player_files(refresh=False):
    base = collect(bridge, [
        'README.md','RESULTS.md','BASELINE.md','bin/d3d11.dll','bin/dxgi.dll','bin/nier_engine_opt.dll',
        'opt/*.cpp','opt/*.hpp','opt/README.md',
        'build-layer.sh','build.sh','licenses/*.txt','licenses/*.md',
        'kernels.py','rebuild-shader.sh','run.sh','setup-highfps.sh',
        'shading/build/nier.json','shading/build/nier.so','shading/nier.json',
        'shading/run.sh','shading/src/*.cpp','shading/src/*.hpp',
        'shading/src/*.inc','shading/src/*.comp','src/*.patch','src/*.h',
    ])
    # A custom MinGW toolchain can embed absolute C++ diagnostic paths even
    # after stripping. A local build may work fine, but keep these out of ZIPs.
    for path in (base["bin/d3d11.dll"], base["bin/dxgi.dll"], base["bin/nier_engine_opt.dll"]):
        blob = path.read_bytes()
        if any(prefix in blob for prefix in (b"/home/", b"/Users/", b"/root/")):
            raise ValueError(f"{path.name} contains a local path. Rebuild with -ffile-prefix-map.")
    record(bridge, base, refresh)
    player = collect(src, [
        'README.md','build.sh','run.sh','nvr.json','shaders/*.vert','shaders/*.frag',
        'src/*.hpp','src/*.cpp','build/nvr.so','build/nvr.json','build/shaders.hpp',
        'temporal/*.hpp','temporal/*.cpp','temporal/*.comp','temporal/*.py',
        'temporal/*.md','temporal/*.txt','temporal/generated/*.hpp',
        'tools/compile.py','tools/contour.py','build/contour_words.hpp','bridge/SHA256SUMS','tests/run.sh',
        'tests/engine_opt.cpp','tests/test_engine_opt.py',
        'tests/modes.cpp','tests/device.cpp','tests/vertex.cpp','tests/bilateral.cpp','tests/contour.cpp','tests/palette.cpp','tests/probes.cpp',
        'tests/spatial.cpp','tests/streams.cpp','tests/renderer.cpp','tests/mesh.cpp','tests/buffer_pool.cpp',
    ])
    # The compiler supplies the list of expected binaries. Reject extra SPIR-V.
    programs = {'negative','motion_zero','dust_empty'}  # Test controls excluded from nvr.so
    for line in (src / 'build/shaders.hpp').read_text().splitlines():
        if 'uint32_t ' in line and '[]' in line:
            programs.add(line.split('uint32_t ',1)[1].split('[')[0].strip())
    spirv = collect(src, ['build/*.spv'])
    if not programs or {Path(n).stem for n in spirv} != programs:
        raise ValueError('incomplete or stale shader build')
    player.update(spirv)
    player.update({'bridge/'+n:p for n,p in base.items()})
    required = {'build/nvr.so','bridge/bin/dxgi.dll','bridge/bin/d3d11.dll','bridge/bin/nier_engine_opt.dll',
                'bridge/shading/build/nier.so','bridge/src/streaming.patch','bridge/src/nier_buffer_pool.h','bridge/src/scene.patch','bridge/src/nier_device.h','bridge/src/nier_vertex.h',
                'bridge/licenses/DXVK.txt','bridge/run.sh','bridge/src/temporal.patch',
                'temporal/modes.hpp','temporal/bridge.hpp','temporal/api.hpp','temporal/graph.hpp','temporal/motion.hpp',
                'temporal/generated/fsr_motion.hpp','temporal/generated/fsr_stages.hpp','temporal/LICENSE-FidelityFX.txt',
                'README.md','run.sh','tests/run.sh'}
    if required - player.keys():
        raise ValueError(sorted(required - player.keys()))
    record(src, player, refresh)
    return player

def validation_files(player):
    validation = collect(root, [
        'NieR-Vulkan-2.1-Benchmarks.html',
        'nvr21/lab/*.sh','nvr21/lab/*.patch','nvr21/lab/*.md',
        'nvr21/lab/n195/*.py','nvr21/lab/n195/*.cpp','nvr21/lab/n195/*.h',
        'nvr21/lab/gap/*.cpp','nvr21/lab/gap/*.json',
        'nvr21/lab/observer/*.cpp','nvr21/lab/observer/*.hpp','nvr21/lab/observer/*.json',
        'nvr21/*.md','nvr21/tools/*.py','nvr21/tools/*.hpp','nvr21/tools/*.cpp',
        'nvr21/tests/*.cpp','nvr21/tests/*.sh','nvr21/tests/*.py','nvr21/tests/*.hpp','nvr21/tests/seed.json',
        'nvr21/tests/*.comp','nvr21/tests/*.frag','nvr21/tests/*.vert',
        'nvr21/results/**/*.csv','nvr21/results/**/*.csv.gz','nvr21/results/**/*.txt',
        'native/src/frame.cpp','native/build.sh','native/tools/timeline.py',
        'profile/tools/analyze.py','profile/tools/request.py','lighting/tools/bench/trace.cpp',
        'lighting/tools/bench/attachments.hpp','lighting/tools/bench/vk.json',
        'lighting/tools/bench/gpu.py','lighting/tools/trigger.hpp',
    ])
    validation.update({'nvr21/'+n:p for n,p in player.items()})
    validation['nvr21/SHA256SUMS'] = src / 'SHA256SUMS'
    if 'NieR-Vulkan-2.1-Benchmarks.html' not in validation:
        raise ValueError('Generate the comparison with tools/compare_release.py first')
    return validation

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--refresh',action='store_true',help='write new manifests after auditing changes')
    parser.add_argument('--out',type=Path,default=root)
    args = parser.parse_args()
    player = player_files(args.refresh)
    validation = validation_files(player)
    args.out.mkdir(parents=True,exist_ok=True)
    a = write(args.out,'NieR-Vulkan-2.1-Proton.zip','nier-vulkan-2.1',player)
    b = write(args.out,'NieR-Vulkan-2.1-Validation.zip','nier-vulkan-2.1-validation',validation)
    sums = args.out/'NieR-Vulkan-2.1-SHA256SUMS'
    if sums.is_symlink():
        raise ValueError(sums)
    sums.write_text(manifest({p.name:p for p in (a,b)}),encoding='ascii')

if __name__ == '__main__':
    main()
