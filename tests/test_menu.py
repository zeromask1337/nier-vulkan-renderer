"""Verify the separate Screen control without modifying the Steam installation."""
from pathlib import Path
import hashlib
import os
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

PROJECT = Path(__file__).resolve().parents[1]
BRIDGE = PROJECT / "bridge"
sys.path.insert(0, str(BRIDGE))
import menu
import english

class Screen(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # The menu uses just the small assembly payload. Build it once without
        # fetching or cross-compiling DXVK, including in an unpackaged checkout.
        with tempfile.TemporaryDirectory() as tmp:
            obj, code = Path(tmp) / "screen.o", Path(tmp) / "screen.bin"
            subprocess.run(["as", "--64", BRIDGE / "src/screen.s", "-o", obj], check=True)
            subprocess.run(["ld", "-T", BRIDGE / "src/screen.ld", "-o", code, obj], check=True)
            cls.binary = code.read_bytes()

    def test_full_launch_options(self):
        # Both entry points terminate in a stub. Never run the device probe.
        with tempfile.TemporaryDirectory() as work:
            root = Path(work)
            (root / "packaging").mkdir()
            (root / "bridge").mkdir()
            scripts = {
                "run.sh": (PROJECT / "packaging/run.sh").read_text(),
                "engine.sh": (PROJECT / "run.sh").read_text(),
                "packaging/check-gpu": "#!/bin/bash\nexit 0\n",
                "bridge/run.sh": '#!/bin/bash\necho "$NIER_FOG ${NIER_PARTICLES_EXT-unset} '
                                 '${NIER_EFFECT_FOG_ALIAS-unset} ${NIER_MSAA-unset}"\n',
            }
            for name, script in scripts.items():
                (root / name).write_text(script)
                (root / name).chmod(0o700)
            env = dict(PATH=os.environ["PATH"], SteamAppId="524220", NIER_PROFILE="full")
            for wrapper in ("run.sh", "engine.sh"):
                def launch(**options):
                    return subprocess.run([root / wrapper, "--mock"], env=env | options,
                                          capture_output=True, text=True)
                self.assertEqual(launch().stdout.strip(), "compact unset unset unset")
                for fog in ("compact", "full", "half"):
                    forwarded = launch(NIER_FOG=fog, NIER_PARTICLES_EXT="1",
                                       NIER_EFFECT_FOG_ALIAS="0", NIER_MSAA="4")
                    self.assertEqual(forwarded.stdout.strip(), f"{fog} 1 0 4")
                self.assertEqual(launch(NIER_FOG="invalid").returncode, 2)

    def test_build(self):
        packaged = BRIDGE / "bin/screen.bin"
        if os.path.lexists(packaged) or os.environ.get("NVR_TEST_SOURCE_ONLY") != "1":
            self.assertEqual(self.binary, packaged.read_bytes())
        self.assertEqual(hashlib.sha256(self.binary).hexdigest(),menu.SCREEN)
        self.assertEqual(self.binary[:4],b"NVR3")
        hooks=struct.unpack_from("<15I",self.binary,4)
        self.assertEqual(len(set(hooks)),15)
        self.assertTrue(all(64<=k<len(self.binary) for k in hooks))
        self.assertEqual(self.binary.count(struct.pack("<HH6I",48,417,0,0,6,0,17,0)),1)
        self.assertEqual(len(menu.MODES),len(english.CHOICES))
        self.assertEqual(menu.MODES[0],"off")
        self.assertEqual(menu.MODES[1],"native-aa")

    def test_preference(self):
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ, NIER_FSR="balanced"):
            base=Path(tmp)/"bridge"
            p=Path(tmp)/"fsr-mode.txt"
            self.assertEqual(menu.mode(base),3)
            for i,key in enumerate(menu.MODES):
                p.write_text(key)
                self.assertEqual(menu.mode(base),i)
            for bad in (b"native", b"../", b"quality"*100, b"3", b"", b"\xff"):
                p.write_bytes(bad)
                self.assertEqual(menu.mode(base),3)
            p.rename(p.with_suffix(".old"))
            p.symlink_to(p.with_suffix(".old"))
            p.write_text("performance")
            self.assertEqual(menu.mode(base),3)

    def test_wrong_version(self):
        image = bytearray(b"another program")
        with self.assertRaises(ValueError):
            menu.install(image, self.binary,3)
        self.assertEqual(image, b"another program")
        with self.assertRaises(ValueError):
            english.translated(bytearray(b"wrong game data"))

    def test_private_launch_only(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            saved = menu.__file__
            self.addCleanup(setattr, menu, "__file__", saved)
            menu.__file__ = str(root / "menu.py")
            real = root / "NieRAutomata.exe"
            real.write_bytes(b"must remain unchanged")
            launch = root / ".run.trial"
            launch.mkdir(mode=0o700)
            dest = launch / real.name
            with self.assertRaises(ValueError):
                menu.main(real,root)
            dest.symlink_to(real)
            with self.assertRaises(ValueError):
                menu.main(dest,root)
            dest.unlink()
            os.link(real, dest)
            with self.assertRaises(ValueError):
                menu.main(dest,root)
            dest.unlink()
            dest.write_bytes(b"test")
            launch.chmod(0o755)
            with self.assertRaises(ValueError):
                menu.main(dest,root)
            self.assertEqual(real.read_bytes(), b"must remain unchanged")

    @unittest.skipUnless(os.environ.get("NVR_TEST_EXE"), "No local Steam reference")
    def test_steam_in_memory(self):
        original = Path(os.environ["NVR_TEST_EXE"]).read_bytes()
        self.assertEqual(hashlib.sha256(original).hexdigest(), menu.STEAM)
        for binary,index in [(self.binary[::-1],3),(self.binary,-1),(self.binary,6)]:
            image=bytearray(original)
            with self.assertRaises(ValueError):
                menu.install(image,binary,index)
            self.assertEqual(original,image)
        for i in range(len(menu.MODES)):
            image=bytearray(original)
            menu.install(image,self.binary,i)
            self.assertEqual(struct.unpack_from("<H",image,0x176)[0],9)
            name,size,rva,rawlen,start,flags=struct.unpack_from("<8s4I12xI",image,0x3b8)
            self.assertEqual((name,rva,flags),(b".nvrscr\0",menu.BASE,0x60000020))
            self.assertEqual(start+rawlen,len(image))
            self.assertEqual(size,len(self.binary))
            self.assertEqual(start%512,0)
            values=struct.unpack_from("<15I",image,start+4)
            self.assertEqual(struct.unpack_from("<I",image,start+values[13])[0],i)
            for site,k in ((0x8aba84,0),(0x8aa1d0,1),(0x985c8f,2),(0x8fa580,3),(0x905320,3),
                           (0x985b98,4),(0x9976b7,5),(0x99758e,6),(0x7725b4,7),(0x7cc4fb,8),
                           (0x77271c,9),(0x7cc5e3,9),(0x98648e,9),(0x9975bb,10),(0x25e70d,14)):
                dest=site+5+struct.unpack_from("<i",image,menu.offset(site)+1)[0]
                self.assertEqual(dest,menu.BASE+values[k])
            with self.assertRaises(ValueError):
                menu.install(image,self.binary,i)

    @unittest.skipUnless(os.environ.get("NVR_TEST_EXE"), "No local Steam reference")
    def test_only_option_text_changes(self):
        archive=Path(os.environ["NVR_TEST_EXE"]).parent/"data"/english.ARCHIVE
        with archive.open("rb") as f:raw=english.original(f)
        result=english.translated(raw)
        def members(b):
            n,ptrs,_,_,sizes,_=struct.unpack_from("<6I",b,4)
            for i in range(n):
                offset=struct.unpack_from("<I",b,ptrs+4*i)[0]
                count=struct.unpack_from("<I",b,sizes+4*i)[0]
                yield b[offset:offset+count]
        self.assertEqual([i for i,(l,r) in enumerate(zip(members(raw),members(result),strict=True)) if l!=r],[17])
        mcd=list(members(result))[17]
        msg,n,_,_,_,_,_,_,evt,ne=struct.unpack_from("<10I",mcd)
        self.assertEqual(n,ne)
        self.assertEqual(n,189+len(english.LABELS))
        events=[struct.unpack_from("<II32s",mcd,evt+40*i) for i in range(ne)]
        self.assertEqual(events,sorted(events))
        self.assertEqual({name.rstrip(b"\0").decode() for _,index,name in events if index>=189},set(english.LABELS))
        for key,index,_ in events:
            self.assertEqual(struct.unpack_from("<I",mcd,msg+16*index+12)[0],key)

if __name__ == "__main__":
    unittest.main()
