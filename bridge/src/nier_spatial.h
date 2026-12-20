#pragma once
#include "nier_geometry.h"

namespace dxvk::nier {

struct Illumination {
  struct Entry {
    double center[3], reach, cutoff, axis[3];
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
      Entry light={{a[0],a[1],a[2]},a[3],0,{}};
      if (stride==48) {
        if(!(a[3]>a[11] && a[3]>.0001f && a[11]>=0))return {};
      } else {
        if(!(a[16]>.00001f && a[17]>0 && a[3]>=0 && a[3]<=1 && a[11]>=0))return {};
        light.reach=1.0/double(a[16]);
        light.cutoff=a[3];
        for(unsigned j=0;j<3;j++)light.axis[j]=a[12+j];
      }
      result->list.push_back(light);
    }
    return result;
  }

  bool outside(const Bounds& box,const Matrix& model) const {
    // All coordinates are world coordinates after CB11. No perspective divide.
    double lo[3],hi[3];
    for(unsigned j=0;j<3;++j) {
      auto r=model.row[j];
      double l=r[3],h=l,mag=std::abs(l);
      for(unsigned k=0;k<3;++k) {
        double a=double(r[k])*box.lo[k], b=double(r[k])*box.hi[k];
        l+=std::min(a,b);h+=std::max(a,b);
        mag+=std::max(std::abs(a),std::abs(b));
      }
      if(!(std::isfinite(l)&&std::isfinite(h)&&mag<1e6))return false;
      const double expand=4.0+.0001*mag;
      lo[j]=l-expand;
      hi[j]=h+expand;
    }
    for (const Entry& e:list) {
      double near2=0, dot=0;
      for (unsigned j=0;j<3;j++) {
        const double a=e.center[j]-hi[j],b=e.center[j]-lo[j];
        const double d=std::max(std::max(a,-b),0.0);
        near2+=d*d;
        dot+=std::max(e.axis[j]*a,e.axis[j]*b);
      }
      if (near2>e.reach*e.reach*1.0001+1.) continue;
      if (type==2 && (dot+1.<0 || (dot+1.)*(dot+1.)<e.cutoff*e.cutoff*near2*.9999)) continue;
      return false;
    }
    return true;
  }
};
}
