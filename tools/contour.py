#!/usr/bin/env python3
"""Build a filter instruction sequence from our own GLSL without any game input."""
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

def check(test):
    if not test:
        raise ValueError('Unexpected contour shader intermediate representation')

def remap(shader):
    lines=subprocess.check_output(['spirv-dis','--raw-id',shader],text=True).splitlines()
    # Existing type and variable IDs for the single module accepted by contour.hpp.
    # All local IDs are above the original bound of 264.
    ids={}
    ptr={}
    locations={}
    definitions=[]
    use=[]
    out=None
    block=0
    for line in lines:
        w=line.split()
        if not w or w[0].startswith(';'):
            continue
        if w[0]=='OpDecorate' and w[2]=='Location':
            locations[w[1]]=int(w[3])
        if w[0]=='OpStore':
            check(ptr[w[1]]=='Output' and out is None)
            out=w[2]
            continue
        if w[0] in ('OpSelectionMerge','OpBranchConditional','OpBranch'):
            use.append(line)
            continue
        if not w[0].startswith('%'):
            check(w[0] in ('OpDecorate','OpCapability','OpMemoryModel','OpEntryPoint',
                           'OpExecutionMode','OpSource','OpReturn','OpFunctionEnd','OpName'))
            continue
        t=w[0]
        op=w[2]
        if op=='OpExtInstImport':
            check(w[3]=='"GLSL.std.450"')
            ids[t]=65
        elif op=='OpTypeFloat':
            check(w[3:]==['32'])
            ids[t]=5
        elif op=='OpTypeInt':
            check(w[3:]==['32','0'])
            ids[t]=14
        elif op=='OpTypeBool':
            ids[t]=150
        elif op=='OpTypeVector':
            check(ids[w[3]]==5)
            if int(w[4])==3:
                definitions.append(line)
            else:
                ids[t]={'2':18,'4':4}[w[4]]
        elif op=='OpTypeSampledImage':
            ids[t]=104
        elif op in ('OpTypePointer','OpTypeImage','OpTypeFunction','OpTypeVoid'):
            continue
        elif op in ('OpConstant','OpConstantComposite'):
            definitions.append(line)
        elif op=='OpVariable':
            ptr[t]=w[4]
        elif op=='OpLoad':
            source=w[4]
            if ptr[source]=='UniformConstant':
                check(ids[w[3]]==104)
                ids[t]=300+block
            else:
                check(ptr[source]=='Input')
                check(ids[w[3]]==[18,4][locations[source]])
                ids[t]=[103,300][locations[source]]
        elif op=='OpLabel':
            if block==0:
                ids[t]=68
            else:
                use.append(line)
                if block==1:
                    use.append('LOCAL_SAMPLER')
            block+=1
        elif op=='OpFunction':
            continue
        elif op in ('OpExtInst','OpImageSampleExplicitLod','OpVectorShuffle','OpCompositeExtract',
                    'OpCompositeConstruct','OpFAdd','OpFSub','OpFMul','OpFDiv','OpDot',
                    'OpVectorTimesScalar','OpFNegate','OpCopyObject','OpFOrdGreaterThan','OpPhi'):
            use.append(line)
        else:
            raise ValueError(line)
    check(out and out not in ids)
    ids[out]=117
    def fix(line):
        if line=='LOCAL_SAMPLER':
            return '%302 = OpSampledImage %104 %110 %100'
        return re.sub(r'%\d+',lambda x:'%'+str(ids.get(x.group(),int(x.group()[1:])+512)),line)
    d=[fix(l) for l in definitions]
    body=['%301 = OpSampledImage %104 %110 %100']+[fix(l) for l in use]
    check(sum('OpImageSampleExplicitLod' in l for l in body)==4)
    return d,body

def encode(lines):
    # The assembler accepts fragments. These words are inserted into the
    # matched module at runtime. They are never used as standalone modules.
    # Resolve scalar literal types and the GLSL extension grammar in a short
    # preamble. Its instructions belong to the host and are discarded here.
    pre=['%65 = OpExtInstImport "GLSL.std.450"', '%5 = OpTypeFloat 32', '%14 = OpTypeInt 32 0']
    raw=subprocess.check_output(['spirv-as','--target-env','vulkan1.3',
                                 '--preserve-numeric-ids','-o','-','-'],
                                input=('\n'.join(pre+lines)+'\n').encode())
    data=list(struct.unpack(f'<{len(raw)//4}I',raw))
    check(data[0]==0x07230203 and data[3]<4096)
    at=5
    for _ in pre:
        at+=data[at]>>16
    return data[3],data[at:]

def emit(shader,out,namespace):
    d,b=remap(shader)
    defs,body=encode(d),encode(b)
    text=['#pragma once','#include <cstdint>','namespace nvr::contour'+namespace+' {',
          'inline constexpr uint32_t bound='+str(max(defs[0],body[0]))+'u;']
    for name,words in [('definitions',defs[1]),('instructions',body[1])]:
        text.append('inline constexpr uint32_t '+name+'[]={')
        text.extend('    '+','.join(f'0x{x:08x}' for x in words[i:i+8])+','
                    for i in range(0,len(words),8))
        text.append('};')
    out.write_text('\n'.join(text+['}'])+'\n')

if __name__=='__main__':
    with tempfile.TemporaryDirectory() as work:
        source=Path(__file__).resolve().parents[1]/'shaders/contour.frag'
        shader=Path(work)/'helper.spv'
        for fast in (False,True):
            args=['-DCONTOUR_FAST'] if fast else []
            subprocess.run(['glslc',*args,'--target-env=vulkan1.3','-O',source,'-o',shader],check=True)
            subprocess.run(['spirv-val','--target-env','vulkan1.3',shader],check=True)
            emit(shader,Path(sys.argv[1])/('contour_fast.hpp' if fast else 'contour_words.hpp'),
                 '::fast' if fast else '')
