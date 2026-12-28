#include "nier_sprite_geometry.h"
#include <cassert>
#include <cstdio>

namespace {
using namespace dxvk::nier_sprite;

struct Buffer {
    struct Description {uint32_t Usage = 1;} desc;
    GeometrySource spriteSource;
    const Description* Desc() const {return &desc;}
};
struct Layout {
    struct Binding {uint32_t binding,extent,inputRate;};
    struct Input {Binding b; Binding binding() const {return b;}};
    std::array<Binding,8> bindings{{{0,8,0},{11,3,0}}};
    uint32_t count=2;
    uint32_t GetBindingCount() const {return count;}
    uint32_t GetAttributeCount() const {return 3;}
    Input GetInput(uint32_t n) const {return {bindings.at(n-GetAttributeCount())};}
    const Layout* ptr() const {return this;}
};
struct IA {
    Layout inputLayout;
    uint32_t primitiveTopology=5;
    struct {Buffer* buffer;uint32_t offset,format;} indexBuffer{};
    struct Vertex {Buffer* buffer;uint32_t offset,stride;};
    std::array<Vertex,32> vertexBuffers{};
};
struct Draw {
    uint32_t indexCount=4,instanceCount=1,firstIndex=1;
    int32_t vertexOffset=-1;
    uint32_t firstInstance=0;
};

void geometry() {
    Buffer ib,pos,color;
    uint16_t indices[]={0xffff,0xffff,4,1,1,3};
    uint32_t positions[]={0,11,12,21,22,31,32,41,42};
    uint8_t colors[]={255,1,2,3,255,4,5,6,255,7,8,9,255,10,11,12};
    assert(ib.spriteSource.capture(indices,sizeof(indices)));
    assert(pos.spriteSource.capture(positions,sizeof(positions)));
    assert(color.spriteSource.capture(colors,sizeof(colors)));
    // The creation data may already have been freed or reused by draw time.
    indices[2]=0xffff;positions[7]=0;colors[13]=0;
    IA ia;
    ia.indexBuffer={&ib,2,57};
    ia.vertexBuffers[0]={&pos,4,8};
    ia.vertexBuffers[11]={&color,1,4};
    Draw draw;
    Quad expected;
    assert(extract(ia,draw,expected));
    assert(expected.count==2 && expected.size==48);
    assert(expected.streams[0].slot==0 && expected.streams[0].stride==8 && !expected.streams[0].offset);
    assert(expected.streams[1].slot==11 && expected.streams[1].stride==4 && expected.streams[1].offset==32);
    uint32_t p[]={41,42,11,12,11,12,31,32};
    uint8_t c[]={10,11,12,0,1,2,3,0,1,2,3,0,7,8,9,0};
    assert(!std::memcmp(expected.bytes.data(),p,sizeof(p)));
    assert(!std::memcmp(expected.bytes.data()+32,c,sizeof(c)));

    // A different index width, start and base vertex can recover the same strip.
    uint32_t words[]={3,0,0,2};
    assert(ib.spriteSource.capture(words,sizeof(words)));
    draw.vertexOffset=0;draw.firstIndex=0;
    ia.indexBuffer={&ib,0,42};
    Quad q;
    assert(extract(ia,draw,q) && expected.sameLayout(q) && expected.bytes==q.bytes);
    auto reject=[&] {
        assert(!extract(ia,draw,q));
        assert(expected.sameLayout(q) && expected.bytes==q.bytes);
    };
    auto invalid=[&](auto& field,auto wrong) {
        auto saved=field;
        field=wrong;
        reject();
        field=saved;
    };
    invalid(draw.firstIndex,UINT32_MAX);
    invalid(draw.firstIndex,1);
    invalid(draw.firstInstance,1);
    invalid(draw.instanceCount,2);
    invalid(draw.vertexOffset,-1);
    invalid(draw.vertexOffset,INT32_MAX);
    invalid(draw.indexCount,6);
    invalid(ia.primitiveTopology,4);
    invalid(ia.indexBuffer.buffer,nullptr);
    invalid(ia.indexBuffer.offset,1);
    invalid(ia.indexBuffer.format,0);
    invalid(ib.desc.Usage,0);
    invalid(color.desc.Usage,2);
    invalid(ia.vertexBuffers[11].buffer,nullptr);
    invalid(ia.vertexBuffers[11].offset,2);
    invalid(ia.vertexBuffers[11].offset,UINT32_MAX);
    invalid(ia.vertexBuffers[11].stride,UINT32_MAX);
    invalid(ia.vertexBuffers[11].stride,2);
    invalid(ia.inputLayout.count,0);
    invalid(ia.inputLayout.count,Quad::maxStreams+1);
    invalid(ia.inputLayout.bindings[1].binding,0);
    invalid(ia.inputLayout.bindings[1].binding,32);
    invalid(ia.inputLayout.bindings[1].extent,0);
    invalid(ia.inputLayout.bindings[1].inputRate,1);
    words[0]=0xffffffffu;
    assert(ib.spriteSource.capture(words,sizeof(words)));
    reject();
    words[0]=0xfffffffeu;
    assert(ib.spriteSource.capture(words,sizeof(words)));
    draw.vertexOffset=2;
    reject();
    ia.indexBuffer={&ib,2,57};
    draw=Draw{};
    assert(ib.spriteSource.capture(indices,sizeof(indices)));
    reject();
    indices[2]=4;
    assert(ib.spriteSource.capture(indices,sizeof(indices)));
    assert(!color.spriteSource.capture(nullptr,sizeof(colors)));
    reject();

    q=expected;
    ++q.streams[1].slot;
    assert(!expected.sameLayout(q));
    q=expected;
    ++q.streams[1].stride;
    assert(!expected.sameLayout(q));
    q=expected;
    ++q.streams[1].offset;
    assert(!expected.sameLayout(q));
}

void limits() {
    IA ia;
    Buffer ib,vb;
    std::array<uint8_t,GeometrySource::limit> data{};
    assert(vb.spriteSource.capture(data.data(),data.size()));
    assert(vb.spriteSource.size()==data.size());
    uint16_t strip[]={0,1,2,3};
    assert(ib.spriteSource.capture(strip,sizeof(strip)));
    ia.indexBuffer={&ib,0,57};
    ia.inputLayout.count=Quad::maxStreams;
    constexpr uint32_t stride=Quad::capacity/(4*Quad::maxStreams);
    for (unsigned i=0;i<Quad::maxStreams;++i) {
        ia.inputLayout.bindings[i]={i,stride,0};
        ia.vertexBuffers[i]={&vb,0,stride};
    }
    Draw draw;
    draw.firstIndex=0;draw.vertexOffset=0;
    Quad q;
    assert(extract(ia,draw,q) && q.size==Quad::capacity);
    ++ia.vertexBuffers[0].stride;
    assert(!extract(ia,draw,q));
    assert(!vb.spriteSource.capture(data.data(),data.size()+1));
    assert(!vb.spriteSource.data() && !vb.spriteSource.size());
    assert(!vb.spriteSource.capture(data.data(),0));
}
}

int main() {
    geometry();
    limits();
    puts("PASS ordered immutable sprite geometry, IA offsets, restart rejection and bounds");
}
