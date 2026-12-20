"""Maintain a dedicated incremental build tree from a freshly patched source tree."""
from pathlib import Path
import filecmp
import shutil
import sys

def sync(src, dst):
    src=src.resolve(strict=True)
    tag=dst/".nvr-stage-v1"
    if dst.is_symlink() or src==dst.resolve() or src in dst.resolve().parents:
        raise ValueError("Invalid source/build directory")
    if not dst.exists():
        dst.mkdir()
        tag.write_text("NVR DXVK build tree\n")
    if tag.is_symlink() or not tag.is_file() or tag.read_text()!="NVR DXVK build tree\n":
        raise ValueError("Expected a dedicated NVR build tree")
    if (dst/"build").is_symlink():
        raise ValueError("Cannot reuse a linked build")
    names=set()
    for path in sorted(src.rglob("*")):
        name=path.relative_to(src)
        if name.parts[0] in ("build",tag.name):
            raise ValueError(f"Unexpected staged input {name}")
        out=dst/name
        if path.is_symlink() or out.is_symlink():
            raise ValueError(f"Unexpected source link {name}")
        names.add(name)
        if path.is_dir():
            out.mkdir(exist_ok=True)
        elif not path.is_file():
            raise ValueError(f"Not a file {name}")
        elif not out.exists() or not filecmp.cmp(path,out,shallow=False) or path.stat().st_mode!=out.stat().st_mode:
            shutil.copy(path,out)
    # A removed or renamed header could affect an include without an mtime
    # change. Reject untracked inputs instead of modifying user-created files.
    for path in dst.rglob("*"):
        name=path.relative_to(dst)
        if name.parts[0] in ("build",tag.name) or name in names or name==Path("subprojects/.wraplock"):
            continue
        raise RuntimeError(f"Unexpected {name} in the build tree. Use a fresh BUILD_DIR.")

if __name__=="__main__":
    sync(*map(Path,sys.argv[1:]))
