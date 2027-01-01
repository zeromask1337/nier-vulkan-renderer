"""Exercise the engine host, private launcher and release allowlist without a GPU."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
HOST = "nier_engine_opt.dll"
DLLS = {"dxgi.dll", "d3d11.dll", HOST}
STEAM = "09854c2d45d9a72e66357e72f50cee379bb2eafe35b3d64e5e88f4eddc8613fa"


def diagnostics(test):
    rows = [json.loads(line) for line in subprocess.check_output([test], text=True).splitlines()]
    expected = [
        ("verified", 0, "match", "match"),
        ("invalid_option", 0, "match", "match"),     # Unknown key
        ("invalid_option", None, "match", "match"),  # Invalid registered value
        ("verified", 1, "match", "match"),
        ("verified", 1, "match", "match"),  # depth-copy activation
        ("hash_mismatch", 1, "unchecked", "unchecked"),
        ("site_mismatch", 1, "mismatch", "match"),
        ("site_mismatch", 1, "match", "mismatch"),
    ]
    for i, (row, (status, requested, entry, call)) in enumerate(zip(rows, expected, strict=True)):
        depth = int(i == 4)
        assert row["status"] == status
        assert row["schema"] == 1 and row["initialized"] and row["pid"] == 42
        assert row["active_patches"] == depth and row["options_valid"] is (status != "invalid_option")
        assert row["features"] == {
            "NVR_OPT_STATE_FLUSH": {"requested": requested, "enabled": 0},
            "NVR_OPT_DEPTH_COPY": {"requested": depth, "enabled": depth},
        }
        assert (row["sha256"] == STEAM) == (status != "hash_mismatch")
        assert row["sites"] == {
            "state_flush": {"rva": "0x2554f0", "status": entry},
            "state_flush_call": {"rva": "0x255f4d", "status": call},
            "depth_copy": {"rva": "0x256250", "status": "match" if depth else "unchecked"},
        }
    if os.environ.get("NVR_TEST_EXE"):
        print("PASS read-only Steam PE SHA-256 and exact state flush sites 0x2554f0, 0x255f4d")
    else:
        print("SKIP Steam PE reference unavailable, synthetic sites only")
    print("PASS optimizer status, depth ownership and rollback, negative guards and near-page lifecycle")


def launch(root):
    bridge = root / "bridge"
    for script in ("run.sh", "shading/run.sh"):
        (bridge / script).parent.mkdir(exist_ok=True, parents=True)
        shutil.copy(ROOT / "bridge" / script, bridge / script)
    binary = bridge / "bin"
    binary.mkdir()
    for name in DLLS | {"xinput1_4.dll"}:
        (binary / name).write_bytes(name.encode())
    env = dict(PATH=os.environ["PATH"], SteamAppId="524220", NIER_FPS="stock",
               NIER_SHADING="off", NIER_FSR_MENU="0", NVR_ENGINE_OPT_STAGED="spoof",
               NVR_OPT_STATE_FLUSH="1", WINEDLLOVERRIDES="xinput1_4=n,b")

    def invoke(exe, script):
        subprocess.run([bridge / "run.sh", sys.executable, "-IBc", script, exe], check=True, env=env)
        assert not list(bridge.glob(".run.*"))

    wrong = root / "NieRAutomata.exe"
    wrong.write_bytes(b"unsupported")
    invoke(wrong, 'import os,sys; assert "NVR_ENGINE_OPT_STAGED" not in os.environ; '
                  'assert open(sys.argv[1],"rb").read() == b"unsupported"')
    if not os.environ.get("NVR_TEST_EXE"):
        print("SKIP private Steam launch fixture unavailable")
        return
    # Use an inert Python command in place of Proton. No game or proxy runs.
    game = root / "game"
    game.mkdir()
    (game / "data").mkdir()
    (game / "steam_api64.dll").touch()
    exe = game / wrong.name
    shutil.copyfile(os.environ["NVR_TEST_EXE"], exe)
    invoke(exe, """
from pathlib import Path
import os, sys
launch = Path.cwd()
assert launch.name.startswith(".run.") and (launch.stat().st_mode & 0o077) == 0
assert Path(sys.argv[1]) == launch / "NieRAutomata.exe"
host = launch / "nier_engine_opt.dll"
assert host.read_bytes() == b"nier_engine_opt.dll" and not host.is_symlink()
assert not (launch / "xinput1_4.dll").exists()
assert os.environ["NVR_ENGINE_OPT_STAGED"] == os.environ["NVR_OPT_STATE_FLUSH"] == "1"
assert os.environ["WINEDLLOVERRIDES"] == "xinput1_4=n,b"
""")
    (binary / HOST).unlink()
    check_absent = ('import os; assert "NVR_ENGINE_OPT_STAGED" not in os.environ; '
                    'assert not os.path.lexists("nier_engine_opt.dll")')
    invoke(exe, check_absent)
    (binary / HOST).symlink_to(binary / "xinput1_4.dll")
    invoke(exe, check_absent)
    assert {p.name for p in game.iterdir()} == {"data", "steam_api64.dll", exe.name}
    assert hashlib.sha256(exe.read_bytes()).hexdigest() == STEAM
    print("PASS isolated optimizer staging, absent/symlink fallback, pass-through and proxy separation")


def package(root):
    # Run the real packer on a synthetic payload so a development proxy in
    # the release inputs cannot silently become a product DLL.
    for name in ("packaging/pack.sh", "packaging/run.sh", "packaging/install.sh", "packaging/README.md",
                 "packaging/check-gpu.cpp", "packaging/NOTICES.md", "bridge/src/nier_device.h",
                 "bridge/run.sh", "bridge/setup-highfps.sh", "bridge/menu.py", "bridge/english.py",
                 "bridge/shading/run.sh", "run.sh"):
        (root / name).parent.mkdir(exist_ok=True, parents=True)
        shutil.copy(ROOT / name, root / name)
    for name in ("build/nvr.so", "build/nvr.json", "bridge/shading/build/nier.so",
                 "bridge/shading/build/nier.json", "bridge/bin/screen.bin", "bridge/licenses/DXVK.txt",
                 "temporal/LICENSE-FidelityFX.txt", "release/licenses/notice.txt", "release/check-gpu",
                 "release/bin/screen.bin"):
        (root / name).parent.mkdir(exist_ok=True, parents=True)
        (root / name).write_bytes(b"fixture")
    for name in DLLS | {"xinput1_4.dll"}:
        (root / "release/bin" / name).write_bytes(name.encode())
    subprocess.run(["bash", root / "packaging/pack.sh", root / "release", root / "out"], check=True)
    with zipfile.ZipFile(next((root / "out").glob("*.zip"))) as archive:
        prefix = "nier-vulkan-3.3/"
        assert {n for n in archive.namelist() if n.lower().endswith(".dll")} == {
            prefix + "bridge/bin/" + name for name in DLLS}
        digest = hashlib.sha256(archive.read(prefix + "bridge/bin/" + HOST)).hexdigest()
        assert f"{digest}  bridge/bin/{HOST}" in archive.read(prefix + "SHA256SUMS").decode().splitlines()
    print("PASS optimizer release manifest and DLL allowlist")


def win64():
    binary = ROOT / "bridge/bin"
    host = binary / HOST
    export = "NvrEngineOptInitializeV1"
    info = subprocess.check_output(["x86_64-w64-mingw32-objdump", "-p", host], text=True)
    assert "pei-x86-64" in info
    # Check both counts so extra ordinal-only exports cannot go unnoticed.
    assert re.search(r"(?m)^\s*Export Address Table\s+0*1\s*$", info)
    assert re.search(r"(?m)^\s*\[Name Pointer/Ordinal\] Table\s+0*1\s*$", info)
    names = info.partition("[Ordinal/Name Pointer] Table")[2].strip().split("\n\n", 1)[0]
    exports = [line.split()[-1] for line in names.splitlines() if line.lstrip().startswith("[")]
    assert exports == [export], names
    imports = {s.lower() for s in re.findall(r"DLL Name: (\S+)", info)}
    assert {"bcrypt.dll", "kernel32.dll"} <= imports
    assert all(name in {"kernel32.dll", "bcrypt.dll", "msvcrt.dll", "ucrtbase.dll", "psapi.dll"}
               or name.startswith("api-ms-win-crt-") for name in imports), imports
    assert "WriteProcessMemory" not in info and "XInput" not in info
    assert export.encode() in (binary / "dxgi.dll").read_bytes()
    assert not (binary / "xinput1_4.dll").exists()
    print("PASS Win64 optimizer PE, system imports and DXGI initialization symbol")


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("Require validation enabled")
    diagnostics(sys.argv[1])
    with tempfile.TemporaryDirectory() as work:
        launch(Path(work) / "launch")
        package(Path(work) / "package")
    if os.environ.get("NVR_TEST_DXVK"):
        win64()
