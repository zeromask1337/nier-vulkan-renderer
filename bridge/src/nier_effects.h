#pragma once
#include <vulkan/vulkan.h>
#include <string_view>

namespace dxvk::nier_effects {
  constexpr auto hdr=VK_FORMAT_B10G11R11_UFLOAT_PACK32;

  // Identify the original linked mist shader once at pipeline creation.
  // This is a workload hint only. The image and coverage checks below
  // still run on the current frame before any redirection.
  constexpr unsigned mistBytes=5740u;
  constexpr std::string_view mistKey="c8e9ae13e28935374a13afd949b1c36bdca13927";

  // Start cold. Require two dense frames, leave after one sparse frame or
  // a heavy fog batch. Only workload observations affect the next frame.
  struct Workload {
    unsigned sprites=0;
    unsigned dense=0;
    bool blocked=false;
    void observe() { if (sprites<12) ++sprites; }
    void reject() { blocked=true; }
    bool eligible() const { return dense==2 && !blocked; }
    void finish() {
      if (blocked || sprites<(dense==2 ? 8u : 12u)) dense=0;
      else if (dense<2) ++dense;
      sprites=0;
      blocked=false;
    }
  };
  template<typename Info>
  bool whole(const Info& i) {
    return i.type==VK_IMAGE_TYPE_2D && i.format==hdr && i.extent.width==2560 &&
      i.extent.height==1440 && i.extent.depth==1 && i.mipLevels==1 && i.numLayers==1 &&
      i.tiling==VK_IMAGE_TILING_OPTIMAL && !i.shared && !i.transient &&
      !(i.flags & (VK_IMAGE_CREATE_SPARSE_BINDING_BIT | VK_IMAGE_CREATE_ALIAS_BIT));
  }

  // A redirected display copy establishes that the game is returning to
  // composite effects. Only the exact output of that full resolve can seed
  // the private color target. All three images must still be current.
  template<typename Scene,typename Image,typename History>
  bool current(const Scene& scene,const Image& expected,const Image& scratch,const Image& resolved,
               uint64_t sceneVersion,uint64_t scratchVersion,uint64_t resolvedVersion,const History& history) {
    if(!scene || expected!=scene || !scratch || !resolved || scratch==scene ||
       resolved==scene || resolved==scratch || sceneVersion!=scene->nierVersion() ||
       scratchVersion!=scratch->nierVersion() || resolvedVersion!=resolved->nierVersion())return false;
    const auto& a=scene->info();
    const auto& b=scratch->info();
    const auto& c=resolved->info();
    if(!whole(a) || a.sampleCount!=VK_SAMPLE_COUNT_8_BIT || !(a.usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) ||
       !whole(b) || b.sampleCount!=VK_SAMPLE_COUNT_1_BIT || !(b.usage & VK_IMAGE_USAGE_TRANSFER_DST_BIT) ||
       !whole(c) || c.sampleCount!=VK_SAMPLE_COUNT_1_BIT || !(c.usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT))return false;
    for(const auto& entry:history)
      if(entry.src==scene && entry.dst==resolved && entry.format==hdr &&
         entry.srcVersion==sceneVersion && entry.dstVersion==resolvedVersion)return true;
    return false;
  }

  inline bool fullResolve(const VkImageResolve& r,VkFormat format,VkResolveModeFlagBits mode,
                          VkResolveModeFlagBits stencil) {
    auto plane=[](const VkImageSubresourceLayers& l){
      return l.aspectMask==VK_IMAGE_ASPECT_COLOR_BIT && !l.mipLevel && !l.baseArrayLayer && l.layerCount==1;
    };
    auto zero=[](const VkOffset3D& o){return !o.x && !o.y && !o.z;};
    return format==hdr && mode==VK_RESOLVE_MODE_AVERAGE_BIT && stencil==VK_RESOLVE_MODE_NONE &&
      plane(r.srcSubresource) && plane(r.dstSubresource) && zero(r.srcOffset) && zero(r.dstOffset) &&
      r.extent.width==2560 && r.extent.height==1440 && r.extent.depth==1;
  }

  // Nothing to expand when no mixed draw touched the seed, or when the
  // original 8x image has been replaced by a newer write.
  constexpr bool copyBack(bool late,bool sceneCurrent,bool seedCurrent) {
    return !late || (sceneCurrent && !seedCurrent);
  }
}
