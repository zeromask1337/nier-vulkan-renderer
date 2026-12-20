// Check the character and shadow paths against complete and padded palettes.
#include "../bridge/src/nier_geometry.h"
#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace dxvk::nier;
namespace {
unsigned checks;
void check(bool value) {
    ++checks;
    if(!value) {
        std::fprintf(stderr,"palette check %u failed\n",checks);
        std::abort();
    }
}

struct Vertex {
    Point p;
    uint32_t unused[2];
    Joint joint;
};
static_assert(sizeof(Vertex)==28);

void probe(unsigned bound) {
    const unsigned rows=paletteRows(bound);
    const unsigned n=rows/3;
    check(rows%3==0);
    check(rows<=bound && rows<=384);
    check(bound<=384 ? bound-rows<3 : !rows);
    if(!rows) return;
    uint8_t last=uint8_t(n-1);
    Vertex v[]{
        {{-2.f,1.f,0.f},{},{{last,0,0,0},{255,0,0,0}}},
        {{1.f,2.f,1.f},{},{{0,last,0,0},{127,128,0,0}}},
        {{0.f,-3.f,0.f},{},{{last,last,0,0},{0,255,0,0}}},
    };
    uint32_t i[]={2,0,1};
    auto index=Mesh::capture(i,sizeof(i),true);
    uint64_t version=1;
    auto read=[&](unsigned matrices) {
        auto vertex=Mesh::capture(v,sizeof(v),false,true);
        return index->rig(*vertex,++version,0,3,matrices);
    };
    auto r=read(n);
    check(r && r->bones.size()==n);
    check(r->bones.back().lo[0]==-2.f && r->bones.back().hi[0]==1.f);
    check(r->bones.back().lo[1]==-3.f && r->bones.back().hi[1]==2.f);
    check(!read(n-1));
    // A cached result for a larger palette must be rechecked when it shrinks.
    auto vertex=Mesh::capture(v,sizeof(v),false,true);
    check(index->rig(*vertex,2,0,3,n)==r);
    check(!index->rig(*vertex,2,0,3,n-1));
    check(!index->rig(*vertex,2,1,3,n));
    check(!index->rig(*vertex,2,0,2,n));
    check(!index->rig(*vertex,2,0,3,129));

    for(auto& point:v) {
        for(auto& lane:point.joint.id) {
            uint8_t was=lane;
            lane=uint8_t(n);
            check(!read(n)); // includes zero-weight tail references
            lane=was;
        }
    }
    v[1].joint.weight[0]=126;
    check(!read(n));
    v[1].joint.weight[0]=127;
    v[2].p.v[2]=std::numeric_limits<float>::quiet_NaN();
    check(!read(n));
}
}
int main() {
    for(unsigned bound=0;bound<=390;++bound) probe(bound);
    probe(~0u);
    std::printf("palette checks passed %u\n",checks);
}
