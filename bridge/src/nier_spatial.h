#pragma once
#include "nier_geometry.h"
#include <limits>

namespace dxvk::nier {

struct Illumination {
  struct Entry {
    double center[3], reach2, cutoff2, unscaledCutoff2, axis[3];
  };
  struct WorldBox {
    double lo[3], hi[3];
    bool valid;
  };
  uint32_t type=0;
  std::vector<Entry> list;
  // The disabled spotlight has a varying type tag. Its cutoff and
  // direction are exactly zero, so max(dot(direction, L), 0) > cutoff
  // cannot succeed. All other words must match the empty record.
  static bool emptySpot(const void* src, uint32_t length, uint32_t stride) {
    if (!src || length!=80 || stride!=80) return false;
    uint32_t words[20];
    std::memcpy(words,src,sizeof(words));
    if ((words[7] & 0x7f800000u)==0x7f800000u || words[19]!=1u) return false;
    words[7]=0;
    for (unsigned j=0;j<19;++j) if (words[j]) return false;
    return true;
  }

  static std::unique_ptr<Illumination> make(const void* src,uint32_t len,uint32_t stride){
    if (!src || (stride!=48 && stride!=80) || !len || len%stride || len/stride>128)
      return {};
    auto result=std::make_unique<Illumination>();
    result->type=stride==48?1:2;
    if (emptySpot(src,len,stride)) return result;
    for (uint32_t off=0;off<len;off+=stride){
      float a[20]={};
      std::memcpy(a,static_cast<const uint8_t*>(src)+off,stride);
      for (uint32_t k: {0u,1u,2u,3u,7u,8u,9u,10u,11u,12u,13u,14u,16u,17u})
        if (!(std::abs(a[k])<1e6f)) return {};
      Entry light={{a[0],a[1],a[2]},0,0,0,{}};
      double reach=a[3];
      if (stride==48) {
        if(!(a[3]>a[11] && a[3]>.0001f && a[11]>=0))return {};
      } else {
        if(!(a[16]>.00001f && a[17]>0 && a[3]>=0 && a[3]<=1 && a[11]>=0))return {};
        reach=1.0/double(a[16]);
        light.unscaledCutoff2=double(a[3])*a[3];
        light.cutoff2=light.unscaledCutoff2*0.9999;
        for(unsigned j=0;j<3;j++)light.axis[j]=a[12+j];
      }
      light.reach2=reach*reach*1.0001+1.0;
      result->list.push_back(light);
    }
    return result;
  }

  static WorldBox expand(const Bounds& box,const Matrix& model) {
    // All coordinates are world coordinates after CB11. No perspective divide.
    WorldBox wb{};
    for(unsigned j=0;j<3;++j) {
      auto r=model.row[j];
      double l=r[3],h=l,mag=std::abs(l);
      auto add=[&](unsigned k) {
        double a=double(r[k])*box.lo[k], b=double(r[k])*box.hi[k];
        l+=std::min(a,b);h+=std::max(a,b);
        mag+=std::max(std::abs(a),std::abs(b));
      };
      add(0); add(1); add(2);
      if(!(std::isfinite(l)&&std::isfinite(h)&&mag<1e6))return wb;
      const double padding=4.0+.0001*mag;
      wb.lo[j]=l-padding;
      wb.hi[j]=h+padding;
    }
    wb.valid=true;
    return wb;
  }

  bool outside(const WorldBox& wb) const {
    if (!wb.valid) return false;
    // Process X and Y in parallel, then add Z in the original order.
    const auto lo=_mm_loadu_pd(wb.lo), hi=_mm_loadu_pd(wb.hi);
    auto sumXY=[](__m128d xy) {
      return _mm_cvtsd_f64(_mm_add_sd(xy,_mm_unpackhi_pd(xy,xy)));
    };
    auto distance2=[&](const Entry& e) {
#if defined(__FMA__)
      // Keep the original accumulation where d*d + near2 can round once.
      double near2=0;
      for (unsigned j=0;j<3;j++) {
        const double a=e.center[j]-wb.hi[j],b=e.center[j]-wb.lo[j];
        const double d=std::max(std::max(a,-b),0.0);
        near2+=d*d;
      }
      return near2;
#else
      const auto xy=_mm_loadu_pd(e.center);
      // Negate after subtraction to preserve directed rounding as well.
      const auto negB=_mm_xor_pd(_mm_sub_pd(xy,lo),_mm_set1_pd(-0.0));
      const auto delta=_mm_max_pd(negB,_mm_sub_pd(xy,hi));
      const auto d=_mm_max_pd(_mm_setzero_pd(),delta);
      const double a=e.center[2]-wb.hi[2],b=e.center[2]-wb.lo[2];
      const double z=std::max(std::max(a,-b),0.0);
      return sumXY(_mm_mul_pd(d,d))+z*z;
#endif
    };
    if (type==1) {
      for (const Entry& e:list)
        if (!(distance2(e)>e.reach2)) return false;
      return true;
    }
    for (const Entry& e:list) {
      const double near2=distance2(e);
      if (near2>e.reach2) continue;
      const auto xy=_mm_loadu_pd(e.center), axis=_mm_loadu_pd(e.axis);
      const auto dotXY=_mm_max_pd(_mm_mul_pd(axis,_mm_sub_pd(xy,lo)),
                                  _mm_mul_pd(axis,_mm_sub_pd(xy,hi)));
      const double a=e.center[2]-wb.hi[2],b=e.center[2]-wb.lo[2];
      const double dot=sumXY(dotXY)+std::max(e.axis[2]*a,e.axis[2]*b);
      if (dot+1.0<0.0) continue;
      const double dot2=(dot+1.0)*(dot+1.0);
      double limit=e.cutoff2*near2;
      // Scaling before near2 can change rounding at the cone boundary.
      // Use the original multiplication order there to preserve strict <.
      if (std::abs(dot2-limit)<=4*std::numeric_limits<double>::epsilon()*limit)
        limit=e.unscaledCutoff2*near2*0.9999;
      if (dot2<limit) continue;
      return false;
    }
    return true;
  }

  bool outside(const Bounds& box,const Matrix& model) const {
    return outside(expand(box,model));
  }
};
}
