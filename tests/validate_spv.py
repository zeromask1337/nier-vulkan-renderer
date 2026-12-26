"""Validate all offline outputs, including linked SPIR-V 1.6 replay modules."""
from collections import Counter
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def validate(path, target):
    subprocess.run(["spirv-val", "--target-env", target, "--scalar-block-layout", path], check=True)


def compatible(blob):
    # A linked SPIR-V 1.6 header cannot be submitted to a 1.2 validator.
    # Keep every original instruction and declare demote if it needs the
    # pre-1.6 extension. Only a temporary validation copy is re-encoded.
    words = list(struct.unpack(f"<{len(blob)//4}I", blob))
    assert words[1] == 0x10600
    words[1] = 0x10500
    i = 5
    capabilities = set()
    while words[i] & 65535 == 17:
        capabilities.add(words[i+1])
        i += words[i] >> 16
    ext = b"SPV_EXT_demote_to_helper_invocation\0"
    if 5379 in capabilities and ext not in blob:
        ext += b"\0" * (-len(ext) % 4)
        n = len(ext) // 4
        words[i:i] = [((n+1) << 16) | 10, *struct.unpack(f"<{n}I", ext)]
    return struct.pack(f"<{len(words)}I", *words)


def validate_pair(path, copy):
    validate(path, "vulkan1.3")
    blob = path.read_bytes()
    if struct.unpack_from("<I", blob, 4)[0] > 0x10500:
        copy.write_bytes(compatible(blob))
        validate(copy, "vulkan1.3")
        validate(copy, "vulkan1.2")
        return "compat"
    validate(path, "vulkan1.2")
    return "direct"


def main(root):
    counts = Counter()
    seen = set()
    with tempfile.TemporaryDirectory() as work:
        copy = Path(work) / "compat.spv"
        for path in sorted(root.rglob("*.spv")):
            blob = path.read_bytes()
            sha = hashlib.sha256(blob).hexdigest()
            if sha in seen:
                continue
            seen.add(sha)
            counts[validate_pair(path, copy)] += 1
    print(f"PASS {len(seen)} distinct SPIR-V modules, {counts['direct']} direct on both targets, "
          f"{counts['compat']} linked 1.6 modules with separate 1.5 validation copies")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
