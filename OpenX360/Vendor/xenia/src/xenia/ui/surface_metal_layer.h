/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_UI_SURFACE_METAL_LAYER_H_
#define XENIA_UI_SURFACE_METAL_LAYER_H_

#include <atomic>
#include <cstdint>

#include "xenia/ui/surface.h"

namespace xe {
namespace ui {

class MetalLayerSurface final : public Surface {
 public:
  MetalLayerSurface(void* layer, uint32_t width, uint32_t height)
      : layer_(layer), width_(width), height_(height) {}
  TypeIndex GetType() const override { return kTypeIndex_MetalLayer; }
  void* layer() const { return layer_; }
  void SetLayerSize(uint32_t width, uint32_t height) {
    width_.store(width);
    height_.store(height);
  }

 protected:
  bool GetSizeImpl(uint32_t& width_out, uint32_t& height_out) const override {
    width_out = width_.load();
    height_out = height_.load();
    return width_out && height_out;
  }

 private:
  void* layer_;
  std::atomic<uint32_t> width_;
  std::atomic<uint32_t> height_;
};

}
}

#endif
