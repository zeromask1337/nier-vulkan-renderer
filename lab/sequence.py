#!/usr/bin/env python3
"""Inject a recorder only into the freshly staged diagnostic source."""
from pathlib import Path
import difflib,sys
def once(s,old,new):
    if s.count(old)!=1:
        raise ValueError(f"unmatched integration point {old}")
    return s.replace(old,new)

p=Path(sys.argv[1])
s=p.read_text()
s=once(s,'#include <chrono>','#include <chrono>\n#include <cstdio>\n#include "../util/timing.h"')
s=once(s,'struct Gpu final : public RcObject {','#include "sequence.hpp"\nstruct Gpu final : public RcObject {')
s=once(s,'    Motion reconstruct;','    Motion reconstruct;\n    Burst sequence;')
s=once(s,'reconstruct(api,graph) {','reconstruct(api,graph),sequence(api,dev,input,display) {')
# The private capture reads the stable input textures populated by import().
s=once(s,'static bool enabled(){return nvr_fsr::sampleInputs;}','static bool enabled(){return false;}')
s=once(s,'        graph.run(cmd,params);','''        graph.run(cmd,sequence.begin(params,matrix));
        sequence.record(cmd,graph,reconstruct,dst->handle());''')
p.write_text(s)
