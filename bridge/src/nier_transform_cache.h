#pragma once
#include "nier_geometry.h"

namespace dxvk::nier {
  // Immediate-context only. A generation represents the final view AND scale,
  // after projection and extent adjustment. The cookie just selects a slot.
  struct TransformCache {
    struct Slot {
      uint64_t key=0;
      Matrix model;
      Transform mvp;
    };
    Slot slots[32];
    uint32_t generation[2]={};

    void renew(bool shadow) {
      auto& g=generation[shadow];
      if (!++g) {
        for (auto& s : slots) s.key=0;
        ++g;
      }
    }

    uint64_t key(bool shadow) const {
      unsigned control=_mm_getcsr() & 0xffc0u;
      // Do not elide operations when an FP exception might trap. Include
      // rounding, DAZ and FTZ, ignoring only the sticky status flags.
      if ((control & 0x1f80u)!=0x1f80u || !generation[shadow]) return 0;
      return (uint64_t(generation[shadow])<<16) | control | unsigned(shadow);
    }

    const Transform* get(const Transform& view, uint64_t token, uint64_t cookie,
                         uint32_t instance, const Matrix& model, Transform& scratch,
                         bool* hit=nullptr) {
      auto& entry=slots[(cookie+17u*instance)&31u];
      if (token && entry.key==token && !std::memcmp(&model,&entry.model,sizeof(Matrix))) {
        if (hit) *hit=true;
        return &entry.mvp;
      }
      Transform world;
      if (!world.set(model)) return nullptr;
      if (!token) {
        scratch=view.compose(world);
        return &scratch;
      }
      entry.model=model;
      entry.mvp=view.compose(world);
      entry.key=token;
      return &entry.mvp;
    }
  };
}
