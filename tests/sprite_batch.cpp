#include "nier_sprite.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace dxvk::nier_sprite;

struct Mock {
    bool submit=false;
    unsigned attempts=0;
    std::vector<uint32_t> draws;
    bool drawSpriteBatch(const Batch& b) {
        ++attempts;
        if(submit)draws.push_back(b.count);
        return submit;
    }
    void drawIndexed(unsigned n,const uint32_t* arg) {
        assert(n==1);draws.push_back(*arg);
    }
};

int main() {
    setenv("NIER_SCENE","1",1);setenv("NIER_HDR","full",1);
    setenv("NIER_FSR","off",1);setenv("NIER_SPRITE_BATCH","pack",1);
    Probe p;assert(p.active && !p.enabled);
    Quad q;
    q.count=2;q.size=48;
    q.streams[0]={0,8,0};q.streams[1]={3,4,32};
    Batch packet;
    Quad wrong=q;wrong.streams[1].offset=35;
    assert(!packet.append(wrong,2));
    for(unsigned i=0;i<16;++i){
        std::memset(q.bytes.data(),int(1+i),32);
        std::memset(q.bytes.data()+32,int(100+i),16);
        assert(packet.append(q,i*13+1));
        assert(!packet.append(wrong,3));
    }
    assert(!packet.append(q,99) && packet.count==16);
    std::vector<uint8_t> v(packet.byteSize()+4,0x77);
    packet.pack(v.data());
    for(unsigned j=0;j<16;++j){
        assert(v[j*32+31]==1+j && v[16*32+j*16+15]==100+j);
        for(unsigned k=0;k<4;++k){
            uint32_t id;
            std::memcpy(&id,v.data()+packet.selectorOffset()+16*j+4*k,4);
            assert(id==j*13+1);
            uint16_t index;
            std::memcpy(&index,v.data()+packet.indexOffset()+j*10+2*k,2);
            assert(index==4*j+k);
        }
        assert(v[packet.indexOffset()+10*j+8]==255 && v[packet.indexOffset()+10*j+9]==255);
    }
    assert(v[packet.byteSize()]==0x77);
    Mock m;
    for(unsigned i=0;i<16;++i)execute(&m,packet,i,123+i);
    assert(m.attempts==1 && m.draws.size()==16);
    for(unsigned i=0;i<16;++i)assert(m.draws[i]==i+123);
    m.draws.clear();m.submit=true;
    for(unsigned i=0;i<16;++i)execute(&m,packet,i,123+i);
    assert(m.attempts==2 && m.draws.size()==1 && m.draws[0]==16);
    Batch single;assert(single.append(q,17));execute(&m,single,0,133u);
    assert(m.attempts==2 && m.draws.back()==133);
    p.group=std::make_shared<Batch>();p.startDraw(4);assert(p.group);
    p.startDraw(4);assert(!p.group);
    p.group=std::make_shared<Batch>();p.publish();assert(!p.group && p.epoch==1);
    puts("PASS ordered sprite pack, group limit, interruption, success and full fallback");
}
