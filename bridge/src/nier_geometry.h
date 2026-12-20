#pragma once
#include "nier_buffer_pool.h"
#include <algorithm>
#include <array>
#include <string>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>

// Immutable geometry only. All bounds are local to the current process.
// Matrix and bound math is deliberately independent of the D3D11 front end.
namespace dxvk::nier {

  struct Point { float v[3]; };
  struct Bounds {
    float lo[3] = { 1e10f, 1e10f, 1e10f };
    float hi[3] = { -1e10f, -1e10f, -1e10f };

    bool add(const Point& p) {
      for (unsigned j = 0; j < 3; j++) {
        if (!(std::abs(p.v[j]) <= 1e6f))
          return false;
        lo[j] = std::min(lo[j], p.v[j]);
        hi[j] = std::max(hi[j], p.v[j]);
      }
      return true;
    }
  };

  struct Matrix { float row[4][4]; };
  struct Transform {
    double value[4][4], scale[4][4];

    bool set(const Matrix& m) {
      for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
          double v = m.row[i][j];
          if (!(std::abs(v) <= 1e6))
            return false;
          value[i][j] = v;
          scale[i][j] = std::abs(v);
        }
      }
      return true;
    }

    // Propagate the magnitude of all terms *before* any cancellation. This
    // also bounds error when a shader groups the dot products differently.
    Transform compose(const Transform& other) const {
      Transform r = {};
      for (int i = 0; i < 4; i++) {
        for (int k = 0; k < 4; k++) {
          for (int j = 0; j < 4; j++) {
            r.value[i][j] += value[i][k] * other.value[k][j];
            r.scale[i][j] += scale[i][k] * other.scale[k][j];
          }
        }
      }
      return r;
    }

    // Convex clip plane test in homogeneous coordinates. Never divide by W.
    // 1e-4 is intentionally much larger than the rounding error of three
    // consecutive float32 mat4 products. Include an absolute guard near zero.
    bool outside(const Bounds& b, bool depthClip, double extra = 0.0) const {
      double guard[4];
      for (unsigned i = 0; i < 4; i++) {
        double g = scale[i][3];
        for (unsigned j = 0; j < 3; j++)
          g += scale[i][j] * (std::max(std::abs(b.lo[j]),std::abs(b.hi[j])) + extra);
        guard[i] = 0.0001 * (g + 1.0);
      }
      for (unsigned i = 0; i < (depthClip ? 3u : 2u); i++) {
        for (int sign : {1, -1}) {
          const double w = (i == 2 && sign == 1) ? 0.0 : 1.0;
          double maximum = value[3][3]*w + sign*value[i][3];
          for (int j = 0; j < 3; j++) {
            double q = w*value[3][j] + sign*value[i][j];
            maximum += q * (q < 0.0 ? b.lo[j]-extra : b.hi[j]+extra);
          }
          if (maximum < -(guard[3] + guard[i]))
            return true;
        }
      }
      return false;
    }

    uint32_t outsideMask(const Bounds& b, bool depthClip, double extra = 0.0) const {
      uint32_t mask=0,plane=1;
      double guard[4];
      for (unsigned i = 0; i < 4; i++) {
        double g = scale[i][3];
        for (unsigned j = 0; j < 3; j++)
          g += scale[i][j] * (std::max(std::abs(b.lo[j]),std::abs(b.hi[j])) + extra);
        guard[i] = 0.0001 * (g + 1.0);
      }
      for (unsigned i = 0; i < (depthClip ? 3u : 2u); i++) {
        for (int sign : {1, -1}) {
          const double w = (i == 2 && sign == 1) ? 0.0 : 1.0;
          double maximum = value[3][3]*w + sign*value[i][3];
          for (int j = 0; j < 3; j++) {
            double q = w*value[3][j] + sign*value[i][j];
            maximum += q * (q < 0.0 ? b.lo[j]-extra : b.hi[j]+extra);
          }
          if (maximum < -(guard[3] + guard[i]))
            mask|=plane;
          plane<<=1;
        }
      }
      return mask;
    }
  };

  // Pixel coordinates of the projected convex hull. Keep a bound on
  // roundoff before perspective division. Fail open at the eye plane.
  struct Screen {
    double x0=2560., y0=1440., x1=0., y1=0.;
    bool any=false;

    bool add(const Bounds& box, const Transform& m) {
      for (unsigned k=0;k<8;++k) {
        double p[4]={0.,0.,0.,1.};
        for (unsigned j=0;j<3;++j) p[j]=(k & (1u<<j)) ? box.hi[j] : box.lo[j];
        double a[4]={},e[4]={};
        for (unsigned i:{0u,1u,3u}) {
          for (int j=0;j<4;++j) {
            a[i]+=m.value[i][j]*p[j];
            e[i]+=m.scale[i][j]*std::abs(p[j]);
          }
          e[i]=(1.0+e[i])*1.5e-5;
        }
        if (!(a[3]>e[3]+1e-3)) return false;
        for (unsigned j=0;j<2;++j) {
          double w=a[3]+(j?e[3]:-e[3]);
          x0=std::min(x0,1280.*(1.+(a[0]-e[0])/w));
          x1=std::max(x1,1280.*(1.+(a[0]+e[0])/w));
          y0=std::min(y0,720.*(1.-(a[1]+e[1])/w));
          y1=std::max(y1,720.*(1.-(a[1]-e[1])/w));
        }
      }
      any=true;
      return true;
    }

    struct Box { int x,y; unsigned width,height; };
    Box expanded(int padX,int padY) const {
      if (!any) return {0,0,2560,1440};
      int l=int(std::clamp(std::floor(x0)-padX,0.,2560.));
      int t=int(std::clamp(std::floor(y0)-padY,0.,1440.));
      int r=int(std::clamp(std::ceil(x1)+padX,0.,2560.));
      int b=int(std::clamp(std::ceil(y1)+padY,0.,1440.));
      if (r<=l || b<=t) return {0,0,2560,1440};
      return {l,t,unsigned(r-l),unsigned(b-t)};
    }
  };

  // TEXCOORD5 offsets use the vertex shader's normalized camera axes.
  // Read only immutable, per-vertex stream 1 at creation. Non-leaf data
  // that fails validation never acquires a usable radius.
  struct Wind {
    uint32_t count=0;
    double radius=0;

    static Wind read(const void* data,uint32_t bytes) {
      if (!data || !bytes || bytes%20 || bytes>32u*1024u*1024u) return {};
      const uint8_t* src=static_cast<const uint8_t*>(data);
      double radius2=0;
      for (uint32_t off=0;off<bytes;off+=20){
        uint16_t normal[3]; float offset[3];
        std::memcpy(normal,src+off,6);
        std::memcpy(offset,src+off+8,12);
        double sum=0;
        for(unsigned j=0;j<3;++j) {
          if ((normal[j]&0x7fffu)>0x3c00u || !(std::abs(offset[j])<32))return {};
          sum+=double(offset[j])*offset[j];
        }
        radius2=std::max(radius2,sum);
      }
      return {bytes/20,std::sqrt(radius2)};
    }

    // Axis j receives dot(offset, column j) / length(row j). Bound this
    // with Cauchy-Schwarz, then include both wind terms and UNORM colour.
    double expand(const Matrix& orientation,const Matrix& model,const float* wave) const {
      double minRow=1e300, maxColumn=0, column[3]={};
      for (unsigned j=0;j<3;++j) {
        double row=0;
        for (unsigned k=0;k<3;++k) {
          double v=0, terms=0;
          for (unsigned l=0;l<4;++l) {
            double q=double(orientation.row[j][l])*model.row[l][k];
            v+=q;terms+=std::abs(q);
          }
          if(!(terms<100.))return -1.;
          row+=v*v;column[k]+=v*v;
        }
        minRow=std::min(minRow,row);
      }
      for (double v:column)maxColumn=std::max(maxColumn,v);
      if(!(minRow>.01 && maxColumn<100.))return -1.;
      for(unsigned j=0;j<11;++j)
        if(!(std::abs(wave[j])<1e6f))return -1.;
      double factor=std::max({std::abs(wave[8]),std::abs(wave[9]),std::abs(wave[10]),.2f});
      double turn=radius*std::sqrt(maxColumn/minRow);
      double motion=2.01*(std::abs(wave[0])+factor*std::abs(wave[4]));
      double limit=.02+1.01*(turn+motion);
      return limit<256. ? limit : -1.;
    }
  };

  // Slot 11 holds three vec4 rows per matrix. The allocation may have a
  // one- or two-row tail. Ignore that tail only when rig() verifies that
  // *every* vertex index (including zero-weight lanes) names a full matrix.
  constexpr uint32_t paletteRows(uint32_t bound) {
    return bound<=384 ? bound-bound%3 : 0;
  }

  struct Joint {
    uint8_t id[4],weight[4];
  };

  struct Mesh {
    struct Entry {
      uint64_t vertices;
      uint32_t first, count;
      Bounds bounds;
    };
    std::vector<uint8_t> indices;
    std::vector<Point> positions;
    std::vector<Entry> cache;

    struct Rig {
      uint64_t vertices;
      uint32_t first,count;
      std::vector<Bounds> bones;
    };
    std::vector<Joint> skin;
    std::vector<Rig> rigs;

    // Oversized immutable streams are already held in their exact input
    // layout. Reuse that data and keep mutable culling caches per wrapper.
    StaticBytes raw;
    bool rawIndex=false;
    size_t indexBytes() const { return rawIndex && raw ? raw->size() : indices.size(); }
    const uint8_t* indexData() const { return rawIndex && raw ? raw->data() : indices.data(); }
    size_t vertexCount() const { return !rawIndex && raw ? raw->size()/28 : positions.size(); }
    bool hasBones() const { return (!rawIndex && raw) || skin.size()==vertexCount(); }
    Point pointAt(size_t j) const {
      if(!raw) return positions[j];
      Point p;
      std::memcpy(&p,raw->data()+28*j,12);
      return p;
    }
    Joint jointAt(size_t j) const {
      if(!raw) return skin[j];
      Joint p;
      std::memcpy(&p,raw->data()+28*j+20,8);
      return p;
    }
    static std::unique_ptr<Mesh> attach(StaticBytes bytes,bool index) {
      if(!bytes || bytes->empty() || bytes->size()>(32u<<20) || bytes->size()%(index?2u:28u))
        return {};
      auto m=std::make_unique<Mesh>();
      m->raw=std::move(bytes);
      m->rawIndex=index;
      return m;
    }

    const Rig* rig(const Mesh& verts, uint64_t cookie,
                   uint32_t first, uint32_t count, uint32_t n) {
      if (!n || n>128 || !count || count%3 || first>indexBytes()/4 ||
          count>indexBytes()/4-first || !verts.vertexCount() ||
          !verts.hasBones()) return nullptr;
      for (auto& r:rigs)
        if (r.vertices==cookie && r.first==first && r.count==count && r.bones.size()==n)
          return &r;
      if (rigs.size()>=256) return nullptr;

      Rig r={cookie,first,count,{}};
      r.bones.resize(n);
      for (uint32_t j=0;j<count;++j) {
        uint32_t index;
        std::memcpy(&index, indexData()+4ull*(first+j), sizeof(index));
        if (index>=verts.vertexCount()) return nullptr;
        const auto& b=verts.jointAt(index);
        unsigned sum=0;
        for (int z=0;z<4;++z) {
          sum+=b.weight[z];
          if (b.id[z]>=n) return nullptr;
          if (b.weight[z] && !r.bones[b.id[z]].add(verts.pointAt(index)))return nullptr;
        }
        // Exactly convex, up to float conversion of UNORM8.
        if (sum!=255) return nullptr;
      }
      rigs.push_back(std::move(r));
      return &rigs.back();
    }


    // Fail open on partial, non-finite, oversized or out-of-range data.
    const Bounds* get(const Mesh& verts, uint64_t cookie,
                      uint32_t first, uint32_t count) {
      if (!count || count % 3 || first > indexBytes()/4 ||
          count > indexBytes()/4 - first || !verts.vertexCount())
        return nullptr;
      for (const auto& entry : cache)
        if (entry.first == first && entry.count == count && entry.vertices == cookie)
          return &entry.bounds;
      if (cache.size() >= 2048) return nullptr;

      Entry e = {cookie, first, count, {}};
      for (uint32_t j = 0; j < count; ++j) {
        uint32_t index;
        std::memcpy(&index, indexData()+4ull*(first+j), sizeof(index));
        if (index >= verts.vertexCount() || !e.bounds.add(verts.pointAt(index)))
          return nullptr;
      }
      cache.push_back(e);
      return &cache.back().bounds;
    }

    struct Cluster {
      uint32_t first, count;
      Bounds bounds;
    };
    struct ClusterSet {
      uint64_t vertices;
      uint32_t first, count, block, stride;
      std::vector<Cluster> blocks;
    };
    std::vector<ClusterSet> sets;
    const ClusterSet* clusters(const Mesh& verts, uint64_t cookie,
            uint32_t first, uint32_t count, uint32_t block, uint32_t stride) {
      if ((stride != 2u && stride != 4u) || !block || block%3u ||
          !count || count%3u || first > indexBytes()/stride ||
          count > indexBytes()/stride-first || !cookie || !verts.vertexCount())
        return nullptr;
      for (auto& entry : sets) {
        if (entry.vertices == cookie && entry.first == first && entry.count == count &&
            entry.block == block && entry.stride == stride)
          return &entry;
      }
      if (sets.size() >= 128 || (count-1u)/block >= 512u)
        return nullptr;
      ClusterSet out = {cookie, first, count, block, stride, {}};
      out.blocks.reserve(1u+(count-1u)/block);
      uint32_t k = 0u;
      while (k < count) {
        Cluster part = {first+k, std::min(block, count-k), {}};
        for (uint32_t j = 0; j < part.count; ++j) {
          uint32_t index = 0;
          std::memcpy(&index, indexData()+size_t(stride)*(part.first+j), stride);
          if (index >= verts.vertexCount() || !part.bounds.add(verts.pointAt(index)))
            return nullptr;
        }
        out.blocks.push_back(part);
        k += part.count;
      }
      sets.emplace_back(std::move(out));
      return &sets.back();
    }

    std::vector<Entry> leaves;
    const Bounds* leaf(const Mesh& verts, uint64_t cookie,
                      uint32_t first, uint32_t count) {
      if (!count || count % 3 || first > indexBytes()/2 ||
          count > indexBytes()/2 - first || !verts.vertexCount())
        return nullptr;
      for (const auto& entry : leaves)
        if (entry.first == first && entry.count == count && entry.vertices == cookie)
          return &entry.bounds;
      if (leaves.size() >= 2048) return nullptr;

      Entry e = {cookie, first, count, {}};
      for (uint32_t j = 0; j < count; ++j) {
        uint16_t index;
        std::memcpy(&index, indexData()+2ull*(first+j), sizeof(index));
        if (index >= verts.vertexCount() || !e.bounds.add(verts.pointAt(index)))
          return nullptr;
      }
      leaves.push_back(e);
      return &leaves.back().bounds;
    }

    static std::unique_ptr<Mesh> capture(const void* data, uint32_t bytes, bool index, bool bones = false) {
      if (!data || !bytes || bytes > 32u*1024u*1024u ||
          bytes % (index ? 2u : 28u)) return {};
      auto p = reinterpret_cast<const uint8_t*>(data);
      auto output = std::make_unique<Mesh>();
      if (index) {
        output->indices.assign(p, p+bytes);
      } else {
        // The source is interleaved. Read it once, populating both
        // arrays in order. Never materialize two large zero-filled arrays
        // or perform arithmetic on possibly non-finite vertex data.
        static_assert(sizeof(Point)==12 && sizeof(Joint)==8);
        const size_t count = bytes / 28;
        output->positions.reserve(count);
        if (bones) output->skin.reserve(count);
        for (size_t j=0; j<count; ++j) {
          std::memcpy(&output->positions.emplace_back(), p+j*28, sizeof(Point));
          if (bones)
            std::memcpy(&output->skin.emplace_back(), p+j*28+20, sizeof(Joint));
        }
      }
      return output;
    }
  };

  // Position-only vertex programs. Preserve index order, exact component bits
  // (including signed zero) and instance numbers. Hash collisions may leave
  // some duplicate positions. They can never merge different positions.
  struct PositionStream {
    std::vector<uint32_t> elements;
    std::vector<Point> vertices;
    uint32_t touched=0;
    bool build(const Mesh& index, const Mesh& vertex) {
      auto bytes=index.indexBytes(),n=vertex.vertexCount();
      if (bytes<360 || bytes%4 || !n || bytes>32u*1024u*1024u ||
          n>32u*1024u*1024u/28u) return false;
      static_assert(sizeof(Point)==12);
      const uint32_t none=~0u;
      std::vector<uint32_t> mapping(n,none);
      uint32_t size=1024u;
      while(size<n*2u && size<262144u) size*=2;
      std::vector<uint32_t> table(size,none);
      vertices.clear();
      vertices.reserve(std::min<size_t>(n,bytes/4));
      touched=0;
      elements.resize(bytes/4);
      for (size_t j=0;j<elements.size();++j) {
        uint32_t raw;
        std::memcpy(&raw,index.indexData()+4*j,4);
        if (raw>=n) return false;
        uint32_t& mapped=mapping[raw];
        if (mapped==none) {
          ++touched;
          const auto& position=vertex.pointAt(raw);
          uint32_t bits[3];
          std::memcpy(bits,&position,12);
          uint32_t key=(bits[0]*0x9E3779B1u) ^ (bits[1]*0x85ebca77u) ^ (bits[2]*0xc2b2ae3du);
          uint32_t& bucket=table[(key^(key>>16))&(size-1u)];
          if (bucket==none || std::memcmp(&vertices[bucket],&position,12)!=0) {
            bucket=vertices.size();
            vertices.push_back(position);
          }
          mapped=bucket;
        }
        elements[j]=mapped;
      }
      return touched>=64 && vertices.size()*100u < touched*96u;
    }
  };

  enum class Shape : uint8_t { Unknown, Camera, CameraInstances, Cascade, CascadeInstances, Wind, Palette };

  inline Shape identify(const std::string& vs) {
    if (vs == "vs.eac4ef0e3d9c5ac08bd55608bdfaf880" ||
        vs == "vs.d18e52491dcb9356c228c4f3261933a6")
      return Shape::Camera;
    if (vs == "vs.e0bcd7b8bdf56db13f7bcf0d3dd9f40b" ||
        vs == "vs.2231b4629b06bd88299cf36ac7aaf13f" ||
        vs == "vs.d827b5535fbbc396f63e04776d28348b")
      return Shape::CameraInstances;
    if (vs == "vs.8c26095a62195f4bb18c705ab53a0198")
      return Shape::Wind;
    if (vs == "vs.9f7d0d38d406de91d769d9ac9583f271")
      return Shape::Palette;
    if (vs == "vs.a676491d1527e1c99dc67c59b9216d6a")
      return Shape::Cascade;
    if (vs == "vs.12d5ace21549ba48609bffc8545d79e6" ||
        vs == "vs.769d1b6ac7eedd271cc54fcc0890c428")
      return Shape::CascadeInstances;
    return Shape::Unknown;
  }
}
