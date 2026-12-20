#!/usr/bin/env python3
"""Add the independent FSR row only to the verified temporary Steam image."""
from pathlib import Path
import hashlib
import os
import stat
import struct
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent))
import english

STEAM="09854c2d45d9a72e66357e72f50cee379bb2eafe35b3d64e5e88f4eddc8613fa"
SCREEN="12700d8446387039605b5918cb5d197cf5c60a60fc8613e1100427a1da6aea0b"
BASE=0x18be000
MODES=("off","native-aa","quality","balanced","performance","ultra-performance")
def require(condition):
    if not condition:raise ValueError("Unsupported NieR Screen menu or launch path")
def offset(rva):
    require(0x1000<=rva<0xc1b000)
    return rva-0xc00
def branch(source,dest,op=0xe8):
    return bytes((op,))+struct.pack("<i",dest-source-5)
def install(image,screen,preset):
    require(hashlib.sha256(image).hexdigest()==STEAM)
    require(hashlib.sha256(screen).hexdigest()==SCREEN and screen[:4]==b"NVR3")
    require(0<=preset<len(MODES))
    params=struct.unpack_from("<15I",screen,4)
    require(all(i<len(screen) for i in params) and len(screen)<=4096)
    (table,read,write,label,backup,undo,accept,boot,reload,apply,reject,prepare,draw,config,use_input)=(
        BASE+x for x in params)
    # A single read/execute section after the original image, plus 584 bytes
    # of zero-initialized state at the end of the last writable page. No RWX.
    require(struct.unpack_from("<H",image,0x176)[0]==8 and not any(image[0x3b8:0x400]))
    require(struct.unpack_from("<I",image,0x1c0)[0]==BASE)
    require(struct.unpack_from("<3I",image,0x2d0)==(0x8aac38,0xf04000,0xbb600))
    require(struct.unpack_from("<I",image,0x2fc)[0]>=0x17aee60)
    struct.pack_into("<I",image,0x2d0,0x17aee60-0xf04000)
    image.extend(bytes(-len(image)%512))
    pos=len(image)
    image.extend(screen)
    image.extend(bytes(-len(image)%512))
    struct.pack_into("<I",image,pos+config-BASE,preset)
    struct.pack_into("<8s4I12xI",image,0x3b8,b".nvrscr",len(screen),BASE,len(image)-pos,pos,0x60000020)
    struct.pack_into("<H",image,0x176,9)
    struct.pack_into("<I",image,0x1c0,BASE+4096)
    struct.pack_into("<I",image,0x18c,struct.unpack_from("<I",image,0x18c)[0]+len(image)-pos)
    def replace(src,old,new):
        i=offset(src)
        if isinstance(old,str):old=bytes.fromhex(old)
        require(len(new)<=len(old) and image[i:i+len(old)]==old)
        image[i:i+len(old)]=new.ljust(len(old),b"\x90")
    def call(src,old,target):
        replace(src,branch(src,old),branch(src,target))
    def jump(src,old,target):
        replace(src,old,branch(src,target,0xe9))
    replace(0x8aba84,"488d1d61a56b00",branch(0x8aba84,table))
    jump(0x8aa1d0,"83fa2f0f8716040000",read)
    jump(0x985c8f,"83fb2f0f8754090000",write)
    for i in (0x8fa580,0x905320):call(i,0x8aace0,label)
    for i in (0x8ae403,0x8e493a,0x96ee15,0x9863e6,0x99774e):call(i,0x8e4960,draw)
    replace(0x985b98,"8b0d1ac7a9008d6e0385c9741c83e901741083f90174048bc6eb10b801000000eb09b802000000eb028bc5",
            branch(0x985b98,backup)+branch(0x985b9d,0x985bc3,0xe9))
    replace(0x9976b7,"8b8b9c03000083e901741783e9010f84cf00000083f9010f84b9000000bf03000000893dd9aba800c70573dd72000100000083ff037406893568dd7200",
            branch(0x9976b7,undo)+branch(0x9976bc,0x9976f4,0xe9))
    replace(0x99758e,"33f6894b08",branch(0x99758e,accept))
    for src,old in ((0x98600b,0x9863eb),(0x986110,0x9863ce),(0x986204,0x9863d6),
                    (0x986295,0x9863d6),(0x986325,0x9863d6)):
        jump(src,branch(src,old,0xe9),prepare)
    replace(0x7725b4,"8b05e6fcca00",branch(0x7725b4,boot))
    replace(0x7cc4fb,"8b15b75dc500",branch(0x7cc4fb,reload))
    for i in (0x77271c,0x7cc5e3,0x98648e):call(i,0x24d2f0,apply)
    call(0x9975bb,0x24d2f0,reject)
    jump(0x25e70d,"83f901750e",use_input)
def mode(base):
    path=base.parent/"fsr-mode.txt"
    default=os.environ.get("NIER_FSR","off")
    if path.is_file() and not path.is_symlink() and path.stat().st_size<=32:
        value=path.read_bytes().strip()
        for i,key in enumerate(MODES):
            if key.encode("ascii")==value:return i
    return MODES.index(default)
def main(path,game):
    base=Path(__file__).resolve().parent
    dest=Path(path)
    require(dest.name=="NieRAutomata.exe" and not dest.is_symlink() and
            dest.parent.name.startswith(".run.") and not dest.parent.is_symlink() and
            dest.parent.resolve().parent==base and dest.parent.stat().st_uid==os.getuid() and
            not (dest.parent.stat().st_mode & 0o077))
    with open(dest,"r+b",opener=lambda file,flags:os.open(file,flags|os.O_NOFOLLOW)) as f:
        info=os.fstat(f.fileno())
        require(info.st_nlink==1 and info.st_uid==os.getuid() and stat.S_ISREG(info.st_mode))
        image=bytearray(f.read())
        install(image,(base/"bin/screen.bin").read_bytes(),mode(base))
        english.prepare(Path(game),dest.parent)
        f.seek(0)
        if f.write(image)!=len(image):raise OSError("Incomplete NVR launch image")
if __name__=="__main__":
    main(*sys.argv[1:])
