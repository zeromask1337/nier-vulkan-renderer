"""Add an English Screen choice to the launch-private UI. No assets are shipped."""
from pathlib import Path
import hashlib
import os
import struct
import zlib
import subprocess

unpack=struct.unpack_from
pack=struct.pack
put=struct.pack_into
ITEM=0x1d03c
ARCHIVE="data009.cpk"
SOURCE="4a7bf0b11af59aa35a794f571330a018ffeb1764c339927883c347b5ed7f4399"
CHOICES=("Off","Native AA","Quality","Balanced","Performance","Ultra Perf.")
LABELS={"OPTION_BASE_417":"AMD FSR 3.1",
        "OPTION_HELP_417":"Set FSR quality. Resolution controls output size."}
LABELS.update({f"OPTION_PARTS_{70+i}":s for i,s in enumerate(CHOICES)})

def require(condition):
    if not condition:raise ValueError("Unexpected English screen resource")

def original(f):
    # This game's fixed CPK table. Only the single verified member is decoded.
    f.seek(ITEM+8)
    require(f.read(16)==pack(">IIQ",42988,281280,0x3527e000-2048))
    f.seek(0x3527e000)
    buf=f.read(42988)
    require(buf[:8]==b"CRILAYLA")
    total,span=unpack("<II",buf,8)
    require(total==281280-256 and span+272==len(buf))
    left=span*8
    def bits(k):
        nonlocal left
        left-=k
        require(left>=0)
        return (unpack("<I",buf,16+left//8)[0]>>(left%8))&((1<<k)-1)
    out=bytearray()
    while len(out)<total:
        if not bits(1):
            out.append(bits(8))
            continue
        distance=bits(13)+3
        length=3
        for k in (2,3,5):
            n=bits(k)
            length+=n
            if n!=(1<<k)-1:break
        else:
            while True:
                n=bits(8)
                length+=n
                if n<255:break
        require(distance<=len(out) and len(out)+length<=total)
        for _ in range(length):out.append(out[-distance])
    raw=bytearray(buf[-256:])+out[::-1]
    require(hashlib.sha256(raw).hexdigest()==SOURCE)
    return raw

def translated(archive):
    # Copy the game's message and event indices. Append new content using
    # only existing font symbols. All old glyph and paragraph offsets survive.
    require(hashlib.sha256(archive).hexdigest()==SOURCE)
    member=17
    _,ptrs,_,_,sizes,_=unpack("<6I",archive,4)
    start=unpack("<I",archive,ptrs+4*member)[0]
    size=unpack("<I",archive,sizes+4*member)[0]
    b=bytearray(archive[start:start+size])
    msg,n,syms,nchars,_,_,_,_,evt,ne=unpack("<10I",b)
    require(n==ne==189 and len(b)==evt+ne*40)
    def append(block):
        pos=len(b)
        b.extend(block)
        b.extend(bytes(-len(b)%4))
        return pos
    glyphs={}
    for i in range(nchars):
        font,letter,index=unpack("<HHI",b,syms+i*8)
        if font==36:glyphs[chr(letter)]=index
    events=[bytes(b[evt+40*i:evt+40*i+40]) for i in range(n)]
    msgs=b[msg:msg+16*n]
    for i,(tag,label) in enumerate(LABELS.items()):
        text=bytearray()
        for ch in label:
            text+=pack("<HH",0x8001,36) if ch==" " else pack("<Hh",glyphs[ch],0)
        text+=pack("<H",0x8000)
        count=len(text)//2
        where=append(text)
        line=append(pack("<4Iff",where,0,count,count,-7.,0.))
        para=append(pack("<5I",line,1,0,0,36))
        key=zlib.crc32(tag.lower().encode("ascii"))&0x7fffffff
        msgs+=pack("<4I",para,1,239+i,key)
        events.append(pack("<II32s",key,n+i,tag.encode("ascii")))
    events.sort(key=lambda e:unpack("<I",e)[0])
    require(len({e[:4] for e in events})==len(events))
    put("<II",b,0,append(msgs),len(events))
    put("<II",b,32,append(b"".join(events)),len(events))
    # Retain DAT member order and preserve the following 16-byte alignment.
    archive=bytearray(archive)
    after=(start+size+15)&~15
    padded=b+bytes(-len(b)%16)
    archive[start:after]=padded
    put("<I",archive,sizes+4*member,len(b))
    require(unpack("<I",archive,ptrs+4*(member+1))[0]==after)
    put("<I",archive,ptrs+4*(member+1),start+len(padded))
    return archive

def prepare(game,launch):
    source=game/"data"/ARCHIVE
    with source.open("rb") as f:raw=translated(original(f))
    data=launch/"data"
    data.mkdir(mode=0o700)
    for old in source.parent.iterdir():
        if old.name!=ARCHIVE:(data/old.name).symlink_to(old)
    # Copy-on-write in the private launch. The original CPK and game folder
    # always stay read-only. Point only ui_option_us.dat at the new member.
    dest=data/ARCHIVE
    subprocess.run(["cp","--reflink=auto","--",source,dest],check=True)
    require(not dest.is_symlink() and not dest.samefile(source) and dest.stat().st_nlink==1)
    dest.chmod(0o600)
    with dest.open("r+b") as f:
        end=f.seek(0,2)
        require(end==0x381ce648)
        pos=(end+2047)&~2047
        f.seek(pos)
        f.write(raw)
        f.write(bytes(-len(raw)%2048))
        f.seek(ITEM+8)
        f.write(pack(">IIQ",len(raw),len(raw),pos-2048))
