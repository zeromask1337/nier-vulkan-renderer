#pragma once
#include "../dxvk/dxvk_image.h"
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace dxvk {

  class D3D11CommonTexture;

  // D3D11 may allocate a pool of full-screen targets and construct their
  // views at startup. Keep the validation and view metadata eager. Defer
  // image creation, initialization, and native views until the first use.
  struct NierRenderTarget {
    DxvkImageCreateInfo info;
    VkMemoryPropertyFlags memory;
    std::vector<VkFormat> formats;
    dxvk::mutex lock;
    std::atomic<bool> ready{false};
    Rc<DxvkImage> image;

    NierRenderTarget(const DxvkImageCreateInfo& src, VkMemoryPropertyFlags props)
    : info(src), memory(props) {
      if (src.viewFormatCount) {
        formats.assign(src.viewFormats, src.viewFormats + src.viewFormatCount);
        info.viewFormats = formats.data();
      } else {
        info.viewFormats = nullptr;
      }
      info.debugName = nullptr;
    }
  };

  struct NierRenderView {
    // The D3D11 view holds a private reference on its parent resource.
    D3D11CommonTexture* texture;
    DxvkImageViewKey key;
    dxvk::mutex lock;
    std::atomic<bool> ready{false};
    Rc<DxvkImageView> view;

    NierRenderView(D3D11CommonTexture* parent, const DxvkImageViewKey& info)
    : texture(parent), key(info) { }

    Rc<DxvkImageView> acquire();
  };

}
