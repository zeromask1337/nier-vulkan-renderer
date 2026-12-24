#pragma once
#include "nier_buffer_pool.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <string>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <emmintrin.h>
#include <memory>
#include <mutex>
#include <utility>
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
    alignas(16) float value[4][4], scale[4][4];

    bool set(const Matrix& m) {
      const auto limit = _mm_castps_si128(_mm_set1_ps(1e6f));
      auto load = [&](int i) {
        const auto row = _mm_loadu_ps(m.row[i]);
        const auto mag = abs4(row);
        _mm_store_ps(value[i], row);
        _mm_store_ps(scale[i], mag);
        // Absolute float bits are ordered, with infinities and NaNs above the limit.
        return _mm_cmpgt_epi32(_mm_castps_si128(mag), limit);
      };
      const auto a = _mm_or_si128(load(0), load(1));
      const auto b = _mm_or_si128(load(2), load(3));
      return !_mm_movemask_epi8(_mm_or_si128(a, b));
    }

    // Propagate the magnitude of all terms *before* any cancellation. This
    // also bounds error when a shader groups the dot products differently.
    Transform compose(const Transform& other) const {
      auto multiply = [](float out[][4], const float a[][4], const float b[][4]) {
        const auto x = _mm_load_ps(b[0]), y = _mm_load_ps(b[1]);
        const auto z = _mm_load_ps(b[2]), w = _mm_load_ps(b[3]);
        auto multiplyRow = [&](int i) {
          const auto row = _mm_load_ps(a[i]);
          const auto xy = _mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(row, row, _MM_SHUFFLE(0,0,0,0)), x),
                                     _mm_mul_ps(_mm_shuffle_ps(row, row, _MM_SHUFFLE(1,1,1,1)), y));
          const auto zw = _mm_add_ps(_mm_mul_ps(_mm_shuffle_ps(row, row, _MM_SHUFFLE(2,2,2,2)), z),
                                     _mm_mul_ps(_mm_shuffle_ps(row, row, _MM_SHUFFLE(3,3,3,3)), w));
          _mm_store_ps(out[i], _mm_add_ps(xy, zw));
        };
        multiplyRow(0);
        multiplyRow(1);
        multiplyRow(2);
        multiplyRow(3);
      };
      Transform r;
      multiply(r.value, value, other.value);
      multiply(r.scale, scale, other.scale);
      return r;
    }

    enum class Clip : uint8_t { Outside, Straddle, Inside };

    bool outside(const Bounds& b, bool depthClip, double extra = 0.0) const {
      return clip<true>(b, depthClip, extra) != 0;
    }

    // Three-way frustum test for rigid BVH gating. Inside guarantees every
    // sub-box lies strictly inside all tested planes so no leaf can reject.
    Clip classify(const Bounds& b, bool depthClip, double extra = 0.0) const {
      if (!(extra >= 0. && extra <= 1e6)) return Clip::Straddle;
      auto corner = [](const float p[3]) {
        const auto xy = _mm_castsi128_ps(_mm_loadu_si64(p));
        return _mm_movelh_ps(xy, _mm_unpacklo_ps(_mm_load_ss(p+2), _mm_set_ss(1.f)));
      };
      const auto lo = corner(b.lo), hi = corner(b.hi);
      if (_mm_movemask_ps(_mm_cmpnle_ps(lo, hi))) return Clip::Straddle;
      const auto half = _mm_set1_ps(.5f);
      const auto xyz = _mm_castsi128_ps(_mm_set_epi32(0, -1, -1, -1));
      const auto pad = _mm_and_ps(xyz, _mm_set1_ps(float(extra)));
      const auto center = _mm_mul_ps(_mm_add_ps(lo, hi), half);
      const auto extent = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(hi, lo), half), pad);
      constexpr float epsilon = 1.1e-4f;
      const auto magnitude = _mm_mul_ps(_mm_add_ps(abs4(center), extent), _mm_set1_ps(epsilon));
      const auto w = _mm_load_ps(value[3]), sw = _mm_load_ps(scale[3]);

      auto reduce = [](__m128 a, __m128 b) {
        return _mm_add_ps(_mm_shuffle_ps(a, b, _MM_SHUFFLE(2,0,2,0)),
                          _mm_shuffle_ps(a, b, _MM_SHUFFLE(3,1,3,1)));
      };
      auto pairMinMax = [&](int i, __m128 plus, __m128 minus, __m128& outMax, __m128& outMin) {
        const auto guard = _mm_mul_ps(_mm_add_ps(sw, _mm_load_ps(scale[i])), magnitude);
        const auto pc = _mm_mul_ps(plus, center), pe = _mm_add_ps(_mm_mul_ps(abs4(plus), extent), guard);
        const auto nc = _mm_mul_ps(minus, center), ne = _mm_add_ps(_mm_mul_ps(abs4(minus), extent), guard);
        const auto pmax = _mm_add_ps(pc, pe), nmax = _mm_add_ps(nc, ne);
        const auto pmin = _mm_sub_ps(pc, pe), nmin = _mm_sub_ps(nc, ne);
        outMax = _mm_add_ps(_mm_movelh_ps(pmax, nmax), _mm_movehl_ps(nmax, pmax));
        outMin = _mm_add_ps(_mm_movelh_ps(pmin, nmin), _mm_movehl_ps(nmin, pmin));
      };
      const auto x = _mm_load_ps(value[0]), y = _mm_load_ps(value[1]);
      __m128 lrMax, lrMin, btMax, btMin;
      pairMinMax(0, _mm_add_ps(w, x), _mm_sub_ps(w, x), lrMax, lrMin);
      pairMinMax(1, _mm_add_ps(w, y), _mm_sub_ps(w, y), btMax, btMin);
      const auto negEps = _mm_set1_ps(-2.f * epsilon);
      const auto posEps = _mm_set1_ps( 2.f * epsilon);
      if (_mm_movemask_ps(_mm_cmplt_ps(reduce(lrMax, btMax), negEps)))
        return Clip::Outside;
      bool inside = _mm_movemask_ps(_mm_cmpgt_ps(reduce(lrMin, btMin), posEps)) == 0xf;
      if (depthClip) {
        const auto z = _mm_load_ps(value[2]);
        __m128 nfMax, nfMin;
        pairMinMax(2, z, _mm_sub_ps(w, z), nfMax, nfMin);
        if (_mm_movemask_ps(_mm_cmplt_ps(reduce(nfMax, nfMax), negEps)) & 3)
          return Clip::Outside;
        if (inside)
          inside = (_mm_movemask_ps(_mm_cmpgt_ps(reduce(nfMin, nfMin), posEps)) & 3) == 3;
      }
      return inside ? Clip::Inside : Clip::Straddle;
    }

    uint32_t outsideMask(const Bounds& b, bool depthClip, double extra = 0.0) const {
      return clip<false>(b, depthClip, extra);
    }

    // Apply the original projected size heuristic only to surviving rigid draws.
    bool seedCandidate(const Bounds& b) const {
      double w=value[3][3], extent[2]={};
      for (unsigned k=0;k<3;++k) {
        w+=value[3][k]*(b.lo[k]+b.hi[k])*.5;
        for (unsigned l=0;l<2;++l)
          extent[l]+=std::abs(value[l][k])*(b.hi[k]-b.lo[k])*.5;
      }
      double d=std::max(5.,std::abs(w));
      return std::isfinite(w) && d<36. && extent[0]>.31*d && extent[1]>.15*d;
    }

  private:
    static __m128 abs4(__m128 v) {
      return _mm_and_ps(v, _mm_castsi128_ps(_mm_set1_epi32(0x7fffffff)));
    }

    // Homogeneous clip planes, in pairs W+X, W-X, W+Y, W-Y, Z, W-Z.
    // For u=2^-24, three length-4 dots round each term at most 12 times.
    // gamma(12)=12u/(1-12u)<7.2e-7 times the uncancelled magnitude.
    // Add 1e-5 to the original 1e-4 for float composition and box arithmetic.
    // With inputs bounded by 1e6 even (4e6)^3 * 2e6 is below float overflow.
    template<bool any>
    uint32_t clip(const Bounds& b, bool depthClip, double extra) const {
      if (!(extra >= 0. && extra <= 1e6)) return 0;
      auto corner = [](const float p[3]) {
        const auto xy = _mm_castsi128_ps(_mm_loadu_si64(p));
        return _mm_movelh_ps(xy, _mm_unpacklo_ps(_mm_load_ss(p+2), _mm_set_ss(1.f)));
      };
      const auto lo = corner(b.lo), hi = corner(b.hi);
      if (_mm_movemask_ps(_mm_cmpnle_ps(lo, hi))) return 0;
      const auto half = _mm_set1_ps(.5f);
      const auto xyz = _mm_castsi128_ps(_mm_set_epi32(0, -1, -1, -1));
      const auto pad = _mm_and_ps(xyz, _mm_set1_ps(float(extra)));
      const auto center = _mm_mul_ps(_mm_add_ps(lo, hi), half);
      const auto extent = _mm_add_ps(_mm_mul_ps(_mm_sub_ps(hi, lo), half), pad);
      constexpr float epsilon = 1.1e-4f;
      const auto magnitude = _mm_mul_ps(_mm_add_ps(abs4(center), extent), _mm_set1_ps(epsilon));
      const auto w = _mm_load_ps(value[3]), sw = _mm_load_ps(scale[3]);

      // max(q.p) = q.center + |q|.extent. Fold the shared guard into
      // each pair before summing, including the W guard for the near plane.
      auto pair = [&](int i, __m128 plus, __m128 minus) {
        const auto guard = _mm_mul_ps(_mm_add_ps(sw, _mm_load_ps(scale[i])), magnitude);
        auto terms = [&](__m128 q) {
          return _mm_add_ps(guard, _mm_add_ps(_mm_mul_ps(q, center), _mm_mul_ps(abs4(q), extent)));
        };
        // Two partial sums (X+Z, Y+W) per plane. Reduce two pairs together.
        const auto pos = terms(plus), neg = terms(minus);
        return _mm_add_ps(_mm_movelh_ps(pos, neg), _mm_movehl_ps(neg, pos));
      };
      auto rejected = [](__m128 a, __m128 b) {
        const auto sums = _mm_add_ps(_mm_shuffle_ps(a, b, _MM_SHUFFLE(2,0,2,0)),
                                     _mm_shuffle_ps(a, b, _MM_SHUFFLE(3,1,3,1)));
        return _mm_movemask_ps(_mm_cmplt_ps(sums, _mm_set1_ps(-2.f * epsilon)));
      };
      const auto x = _mm_load_ps(value[0]), y = _mm_load_ps(value[1]);
      const auto lr = pair(0, _mm_add_ps(w, x), _mm_sub_ps(w, x));
      const auto bt = pair(1, _mm_add_ps(w, y), _mm_sub_ps(w, y));
      uint32_t mask = rejected(lr, bt);
      if (depthClip && (!any || !mask)) {
        const auto z = _mm_load_ps(value[2]);
        const auto nf = pair(2, z, _mm_sub_ps(w, z));
        mask |= (rejected(nf, nf) & 3u) << 4;
      }
      return mask;
    }
  };

  // The original primary gate remains the sole authority on primary selection.
  inline double secondaryDistance(const Transform& m, const Bounds& box, unsigned count) {
    if (count < 90 || count > 5000) return 0;
    double w = m.value[3][3], e[2] = {};
    for (unsigned j = 0; j < 3; j++) {
      w += m.value[3][j] * (box.lo[j] + box.hi[j]) * .5;
      for (unsigned i = 0; i < 2; i++)
        e[i] += std::abs(m.value[i][j]) * (box.hi[j] - box.lo[j]) * .5;
    }
    const double d = std::max(5., std::abs(w));
    return d >= 36. && d < 48. && e[0] > .20*d && e[1] > .24*d ? d : 0.;
  }

  template<class Draw>
  struct SecondarySeeds {
    struct Entry { double distance; Draw draw; };
    std::array<Entry,12> items;
    uint32_t size = 0;

    // Stable top 12. Never reserve space against a primary draw.
    Draw* add(double distance, Draw&& draw) {
      if (!(distance >= 36. && distance < 48.)) return nullptr;
      unsigned i = size;
      while (i && items[i-1].distance > distance) {
        if (i < items.size()) items[i] = std::move(items[i-1]);
        --i;
      }
      if (i < items.size()) {
        items[i] = {distance, std::move(draw)};
        size += size < items.size();
        return &items[i].draw;
      }
      return nullptr;
    }

    template<class Emit>
    void append(unsigned draws, unsigned indices, Emit emit) {
      for (uint32_t i = 0; i < size && draws < 36; ++i) {
        auto& draw = items[i].draw;
        if (indices > 148000 || draw.cmd.indexCount > 148000 - indices) continue;
        ++draws;
        indices += draw.cmd.indexCount;
        emit(draw);
      }
    }
  };

  // Preserve native MSAA. Only single-sample scenes may use a smaller grid.
  constexpr bool sceneExtent(unsigned width,unsigned height,unsigned samples) {
    return (width==2560 && height==1440) ||
           (samples==1 && width>=640 && width<=2560 && height>=360 && height<=1440);
  }

  // Pixel coordinates of the projected convex hull. Keep a bound on
  // roundoff before perspective division. Fail open at the eye plane.
  struct Screen {
    unsigned width,height;
    double x0,y0,x1=0.,y1=0.;
    bool any=false;

    Screen(unsigned w=2560,unsigned h=1440) : width(w),height(h),x0(w),y0(h) { }

    bool add(const Bounds& box, const Transform& m) {
      const double halfW=width*0.5, halfH=height*0.5;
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
          x0=std::min(x0,halfW*(1.+(a[0]-e[0])/w));
          x1=std::max(x1,halfW*(1.+(a[0]+e[0])/w));
          y0=std::min(y0,halfH*(1.-(a[1]+e[1])/w));
          y1=std::max(y1,halfH*(1.-(a[1]-e[1])/w));
        }
      }
      any=true;
      return true;
    }

    struct Box { int x,y; unsigned width,height; };
    Box expanded(int padX,int padY) const {
      if (!any) return {0,0,width,height};
      int l=int(std::clamp(std::floor(x0)-padX,0.,double(width)));
      int t=int(std::clamp(std::floor(y0)-padY,0.,double(height)));
      int r=int(std::clamp(std::ceil(x1)+padX,0.,double(width)));
      int b=int(std::clamp(std::ceil(y1)+padY,0.,double(height)));
      if (r<=l || b<=t) return {0,0,width,height};
      return {l,t,unsigned(r-l),unsigned(b-t)};
    }
  };

  // TEXCOORD5 offsets use the vertex shader's normalized camera axes.
  // Read only immutable, per-vertex stream 1 at creation. Non-leaf data
  // that fails validation never acquires a usable radius.
  struct Wind {
    uint32_t count=0;
    double radius=0;
    uint32_t normals12=0, normals16=0;

    bool matches(uint32_t stride, size_t vertices) const {
      return vertices && vertices == (stride==12 ? normals12 : stride==16 ? normals16 :
                                     stride==20 ? count : 0u);
    }

    static Wind read(const void* data, uint32_t bytes) {
      if (!data || !bytes || bytes>32u*1024u*1024u) return {};
      const auto* src=static_cast<const uint8_t*>(data);
      Wind result;
      // Stride is known only at bind time. Certify each interpretation
      // separately. Absolute half bits above one also reject NaN and Inf.
      auto validate = [&](uint32_t stride) -> uint32_t {
        if (bytes%stride) return 0;
        double radius2=0;
        for (uint32_t off=0;off<bytes;off+=stride) {
          uint16_t normal[4];
          std::memcpy(normal,src+off,sizeof(normal));
          for (auto v:normal)
            if ((v&0x7fffu)>0x3c00u) return 0;
          if (stride==20) {
            float offset[3];
            std::memcpy(offset,src+off+8,sizeof(offset));
            double sum=0;
            for (float v:offset) {
              if (!(std::abs(v)<32)) return 0;
              sum+=double(v)*v;
            }
            radius2=std::max(radius2,sum);
          }
        }
        if (stride==20) result.radius=std::sqrt(radius2);
        return bytes/stride;
      };
      result.count=validate(20);
      result.normals12=validate(12);
      result.normals16=validate(16);
      return result;
    }

    static double padding(const float* wave, double turn=0.) {
      if (!wave || !(turn>=0.)) return -1.;
      for (unsigned j=0;j<12;++j)
        if (!(std::abs(wave[j])<1e6f)) return -1.;
      double factor=std::max({std::abs(wave[8]),std::abs(wave[9]),std::abs(wave[10]),.2f});
      double motion=2.01*(std::abs(wave[0])+factor*std::abs(wave[4]));
      double limit=.02+1.01*(turn+motion);
      return limit<256. ? limit : -1.;
    }

    // Both programs evaluate a phase from undeformed world distance
    // (after the billboard offset) and a second phase from UNORM COLOR.y.
    // Bound the absolute dot terms before cancellation, including rounding.
    static bool boundedPhase(const Bounds& b, const Matrix& model, const float* wave, double pad) {
      if (!(pad>=0. && pad<256.) || !wave) return false;
      double length2=0.;
      for (unsigned j=0;j<3;++j) {
        double sum=std::abs(model.row[j][3]);
        for (unsigned k=0;k<3;++k)
          sum+=std::abs(model.row[j][k])*(std::max(std::abs(b.lo[k]),std::abs(b.hi[k]))+pad);
        length2+=sum*sum;
      }
      // Allow 1% for the float distance, dot products and phase arithmetic.
      // The pinned driver was checked over every float in [-2^18,2^18].
      constexpr double limit=262144./1.01;
      return std::abs(wave[1])+std::abs(wave[2])*std::sqrt(length2)<limit &&
             std::abs(wave[5])+std::abs(wave[6])<limit;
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
      return padding(wave,radius*std::sqrt(maxColumn/minRow));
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
    // Only the temporary triangle boxes are partitioned. Node zero is the
    // range box, already tested by the caller. Children are adjacent.
    struct Bvh {
      static constexpr uint32_t leafSize=32, maxDepth=10;
      struct Node {
        Bounds box;
        uint32_t children=0;
      };
      std::vector<Node> nodes;

      void split(uint32_t index, Bounds* boxes, uint32_t size) {
        auto& node=nodes[index];
        Bounds centers;
        for (uint32_t j=0;j<size;++j) {
          for (unsigned k=0;k<3;++k) {
            const auto lo=boxes[j].lo[k], hi=boxes[j].hi[k];
            node.box.lo[k]=std::min(node.box.lo[k],lo);
            node.box.hi[k]=std::max(node.box.hi[k],hi);
            centers.lo[k]=std::min(centers.lo[k],lo+hi);
            centers.hi[k]=std::max(centers.hi[k],lo+hi);
          }
        }
        if (size<=leafSize) return;
        unsigned axis=0;
        for (unsigned k=1;k<3;++k)
          if (centers.hi[k]-centers.lo[k]>centers.hi[axis]-centers.lo[axis]) axis=k;
        const uint32_t half=size/2, child=nodes.size();
        std::nth_element(boxes,boxes+half,boxes+size,[axis](const Bounds& a,const Bounds& b) {
          return a.lo[axis]+a.hi[axis] < b.lo[axis]+b.hi[axis];
        });
        node.children=child;
        nodes.resize(child+2);
        split(child,boxes,half);
        split(child+1,boxes+half,size-half);
      }

      bool outside(const Transform& mvp, bool z, bool skipLast=false) const {
        if (nodes.empty() || !nodes[0].children) return false;
        // The last node is always a leaf. Probe it first to keep most
        // visible draws without descending every level of the tree.
        if (!mvp.outside(nodes.back().box,z)) return false;
        uint32_t stack[maxDepth+1], top=0;
        stack[top++]=nodes[0].children;
        while (top) {
          const uint32_t first=stack[--top];
          for (uint32_t i=first;i<first+2;++i) {
            const auto& node=nodes[i];
            if ((skipLast && &node==&nodes.back()) || mvp.outside(node.box,z)) continue;
            if (!node.children || top>=maxDepth+1) return false;
            stack[top++]=node.children;
          }
        }
        return true;
      }
    };

    struct Entry {
      uint64_t vertices;
      uint32_t first, count;
      Bounds bounds;
    };
    struct Range : Entry {
      explicit Range(const Entry& e) : Entry(e) { }
      mutable std::atomic_flag building=ATOMIC_FLAG_INIT;
      mutable std::unique_ptr<Bvh> tree;
      mutable std::atomic<const Bvh*> published{nullptr};
    };
    struct BuildBudget {
      // Spread construction across frames. Allow a larger range on its
      // own so that a mesh over the usual budget can still get a tree.
      static constexpr uint32_t limit=4096;
      uint32_t remaining=limit;
    };
    std::vector<uint8_t> indices;
    std::vector<Point> positions;

    // Readers keep the returned Bounds* across insertions. Publish validated
    // ranges once, and keep earlier tables alive for readers racing a resize.
    struct Lookup {
      struct Slot { std::atomic<const Range*> entry{nullptr}; };
      size_t mask;
      std::unique_ptr<Slot[]> slots;
      std::unique_ptr<Lookup> previous;

      explicit Lookup(size_t n) : mask(n-1), slots(std::make_unique<Slot[]>(n)) { }

      size_t bucket(uint64_t cookie, uint32_t first, uint32_t count) const {
        uint32_t key = uint32_t(cookie ^ (cookie >> 32)) ^
                       (first * 0x9e3779b1u) ^ (count * 0x85ebca77u);
        return (key ^ (key >> 16)) & mask;
      }

      const Range* find(uint64_t cookie, uint32_t first, uint32_t count) const {
        size_t i = bucket(cookie, first, count);
        while (auto e = slots[i].entry.load(std::memory_order_acquire)) {
          if (e->first == first && e->count == count && e->vertices == cookie)
            return e;
          i = (i+1) & mask;
        }
        return nullptr;
      }

      // Single writer, at most half full. Slots are never overwritten.
      void insert(const Range* e) {
        size_t i = bucket(e->vertices, e->first, e->count);
        while (slots[i].entry.load(std::memory_order_relaxed))
          i = (i+1) & mask;
        slots[i].entry.store(e, std::memory_order_release);
      }
    };
    std::atomic<const Lookup*> lookup{nullptr};
    std::mutex cacheMutex;
    std::unique_ptr<Lookup> table;
    std::vector<std::unique_ptr<Range>> cache;
    uint32_t treeNodes=0;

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


    // Both streams are immutable. A hit already validated this exact index
    // range against the vertex buffer identified by the full 64-bit cookie.
    const Bounds* get(const Mesh& verts, uint64_t cookie,
                      uint32_t first, uint32_t count) {
      bool reused;
      auto r=range(verts,cookie,first,count,reused);
      return r ? &r->bounds : nullptr;
    }

    const Range* range(const Mesh& verts, uint64_t cookie,
                       uint32_t first, uint32_t count, bool& reused) {
      reused=false;
      if (!cookie || !verts.vertexCount()) return nullptr;
      if (auto t = lookup.load(std::memory_order_acquire))
        if (auto r = t->find(cookie, first, count)) {
          reused=true;
          return r;
        }
      return cacheBounds(verts, cookie, first, count);
    }

    // R32, zero offsets and base, immutable IB owner + full VB cookie.
    // One writer per reused range. Racing readers can keep the draw until
    // the complete tree is published. Never cache a visibility decision.
    const Bvh* hierarchy(const Range& r, const Mesh& verts, BuildBudget* budget=nullptr) try {
      const uint32_t size=r.count/3;
      if (size<192 || size>(Bvh::leafSize<<Bvh::maxDepth)) return nullptr;
      if (auto tree=r.published.load(std::memory_order_acquire)) return tree;
      if (budget && budget->remaining!=BuildBudget::limit && budget->remaining<size) return nullptr;
      if (r.building.test_and_set(std::memory_order_relaxed)) return nullptr;
      if (!r.vertices || r.count%3 || r.first>indexBytes()/4 ||
          r.count>indexBytes()/4-r.first || !verts.vertexCount()) return nullptr;
      uint32_t capacity=1;
      for (uint32_t n=Bvh::leafSize;n<size;n*=2) capacity=2*capacity+1;
      {
        std::lock_guard lock(cacheMutex);
        // At most 2047 nodes per range, 65536 per IB and 768 KiB scratch.
        if (treeNodes+capacity>65536) return nullptr;
        treeNodes+=capacity;
      }
      if (budget) budget->remaining-=std::min(budget->remaining,size);
      std::vector<Bounds> boxes(size);
      const auto data=indexData();
      for (uint32_t j=0;j<r.count;++j) {
        uint32_t index;
        std::memcpy(&index,data+4ull*(r.first+j),sizeof(index));
        if (index>=verts.vertexCount() || !boxes[j/3].add(verts.pointAt(index))) return nullptr;
      }
      auto tree=std::make_unique<Bvh>();
      tree->nodes.reserve(capacity);
      tree->nodes.resize(1);
      tree->split(0,boxes.data(),size);
      r.tree=std::move(tree);
      r.published.store(r.tree.get(),std::memory_order_release);
      return r.tree.get();
    } catch (const std::bad_alloc&) {
      return nullptr;
    }

  private:
    // Recheck after locking so simultaneous misses never duplicate an entry.
    const Range* cacheBounds(const Mesh& verts, uint64_t cookie,
                             uint32_t first, uint32_t count) {
      const auto length = indexBytes()/4;
      if (!count || count % 3 || first > length || count > length - first)
        return nullptr;
      std::lock_guard lock(cacheMutex);
      if (table)
        if (auto b = table->find(cookie, first, count))
          return b;
      if (cache.size() >= 2048) return nullptr;

      Entry e = {cookie, first, count, {}};
      const auto data = indexData();
      const auto n = verts.vertexCount();
      for (uint32_t j = 0; j < count; ++j) {
        uint32_t index;
        std::memcpy(&index, data+4ull*(first+j), sizeof(index));
        if (index >= n || !e.bounds.add(verts.pointAt(index)))
          return nullptr;
      }
      if (!table || cache.size()*2 > table->mask) {
        auto next = std::make_unique<Lookup>(table ? 4*(table->mask+1) : 16);
        for (const auto& entry : cache)
          next->insert(entry.get());
        next->previous = std::move(table);
        table = std::move(next);
        lookup.store(table.get(), std::memory_order_release);
      }
      cache.push_back(std::make_unique<Range>(e));
      table->insert(cache.back().get());
      return cache.back().get();
    }

  public:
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

  enum class Shape : uint8_t {
    Unknown, Camera, CameraInstances, Cascade, CascadeInstances, Wind, Palette,
    CascadeCutout, CascadeWind, CascadeWindInstances, CameraCutout, LitCutout,
    LitColor, LitNormal, CameraBillboard, LitBillboard
  };

  inline bool weldShadow(const std::string& vs) {
    return vs == "vs.a676491d1527e1c99dc67c59b9216d6a";
  }

  constexpr bool shadow(Shape s) {
    return s==Shape::Cascade || s==Shape::CascadeInstances || s==Shape::Wind ||
           s==Shape::Palette || s==Shape::CascadeCutout || s==Shape::CascadeWind ||
           s==Shape::CascadeWindInstances;
  }

  constexpr bool billboard(Shape s) {
    return s==Shape::Wind || s==Shape::CameraBillboard || s==Shape::LitBillboard;
  }

  constexpr bool simpleWind(Shape s) {
    return s==Shape::CascadeWind || s==Shape::CascadeWindInstances;
  }

  constexpr bool instanced(Shape s) {
    return s==Shape::CameraInstances || s==Shape::CascadeInstances ||
           s==Shape::CascadeWindInstances || billboard(s);
  }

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
    if (weldShadow(vs))
      return Shape::Cascade;
    if (vs == "vs.12d5ace21549ba48609bffc8545d79e6" ||
        vs == "vs.769d1b6ac7eedd271cc54fcc0890c428")
      return Shape::CascadeInstances;
    if (vs == "vs.b033179526b6ea111a93a0a42539038a")
      return Shape::CascadeCutout;
    if (vs == "vs.6310e41014230f8320d5db8509c55b7c")
      return Shape::CascadeWind;
    if (vs == "vs.829d67bbd3a5f1bd04e39449719499e4")
      return Shape::CascadeWindInstances;
    if (vs == "vs.8c0eda4b867aa743adc0b745b79b46e1")
      return Shape::CameraCutout;
    if (vs == "vs.c2b3e39842ec65bb95b5d5f76cd2f5e4")
      return Shape::LitCutout;
    if (vs == "vs.9fae145235e64acc9cca84b99ae8ed5f")
      return Shape::LitColor;
    if (vs == "vs.a787644bcb1e83fa02a73dd36159d469")
      return Shape::LitNormal;
    if (vs == "vs.b430ee6cffdbff10799a694bbcf7acf2")
      return Shape::CameraBillboard;
    if (vs == "vs.fa4587f540fdc865510adf5801c8616d")
      return Shape::LitBillboard;
    return Shape::Unknown;
  }
}
