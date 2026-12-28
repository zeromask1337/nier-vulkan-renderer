#include "nier_sprite.h"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace dxvk::nier_sprite;

int main() {
    struct Buffer {bool spriteKnown;uint32_t spriteSelector;} cb{true,313};
    struct Binding {const Buffer* buffer;unsigned constantOffset,constantBound;};
    uint32_t word=0;
    assert(selector(Binding{&cb,0,1},word) && word==313);
    assert(!selector(Binding{&cb,0,0},word));
    assert(!selector(Binding{&cb,1,1},word));
    assert(!selector(Binding{nullptr,0,1},word));
    cb.spriteKnown=false;
    assert(!selector(Binding{&cb,0,1},word));

    Snapshot a{};
    a.chunk=&a;
    a.known=a.immutable=true;
    a.vs=8;a.ps=24;
    a.streams[0]={9,0,0,32};
    Probe p;
    assert(!p.enabled);
    auto draw=[&](Snapshot s){p.begin(4);++p.draws;p.push(s);};
    draw(a);
    ++a.vs;++a.ps;draw(a);
    assert(p.linear==1 && p.list16.joins==1 && p.pack16.joins==1);
    ++a.vs;a.ps=3;draw(a);
    assert(p.linear==1 && p.list16.joins==2 && p.pack16.joins==2);
    ++a.streams[2].cookie;draw(a);
    assert(p.geometry==1 && p.list16.joins==2 && p.pack16.joins==3);
    a.textures[2]=&a;draw(a);
    ++a.fixed[3].gen;draw(a);
    a.samplers[1]=&cb;draw(a);
    ++a.first;draw(a);
    ++a.index.cookie;draw(a);
    ++a.mask;draw(a);
    a.chunk=&p;draw(a);
    a.immutable=false;draw(a);
    a.immutable=true;a.known=false;draw(a);
    a.known=true;draw(a);
    assert(p.pack16.joins==3 && p.list16.joins==2 && p.chunkBreaks==1);
    p.begin(4);draw(a); // Prior four-index draw exited before observation.
    p.begin(6);draw(a);
    p.split();draw(a);
    assert(p.runs==4 && p.pack16.joins==3);
    a.vs=std::numeric_limits<uint32_t>::max();draw(a);
    a.vs=0;++a.ps;draw(a);
    assert(p.linear==1);
    std::string log;
    auto save=[&](const std::string& l){log=l;};
    for(unsigned i=0;i<119;++i)p.end(save);
    assert(log.empty() && !p.have);
    p.end(save);
    assert(log.find("NVR particles frame=120 spriteDraws=")==0);
    assert(log.find(" spriteLinear=1 ")!=std::string::npos);
    assert(log.find(" spriteList16=4 spritePack16=5")!=std::string::npos);
    Probe q;
    for(unsigned i=0;i<33;++i){q.begin(4);q.push(a);}
    assert(q.list16.joins==30 && q.pack16.joins==30);
    puts("PASS ordered sprite grouping estimates, selectors, barriers and limits");
}
