/*
 * Xbox 360 engine: picture output.
 * Released under the BSD license - see LICENSE in the root for more details.
 */

#include "x360_core/video_output.h"

#include <atomic>
#include <mutex>

#include "xenia/gpu/null/null_graphics_system.h"
#include "xenia/ui/presenter.h"

#if X360C_WITH_METAL || X360C_WITH_VULKAN
#define X360C_WITH_PICTURE 1
#include "x360_core/layer_window.h"
#endif
#if X360C_WITH_METAL
#include "xenia/gpu/metal/metal_graphics_system.h"
#elif X360C_WITH_VULKAN
#include "xenia/gpu/vulkan/vulkan_graphics_system.h"
#endif

namespace x360core {

namespace {
struct Output {
  std::mutex lock;
  void* layer = nullptr;
  uint32_t width = 0, height = 0;
  float scale = 1.0f;
  std::mutex frame_lock;
  x360c_frame_fn frame_fn = nullptr;
  void* frame_ctx = nullptr;
  std::atomic<uint64_t> painted{0};
#if X360C_WITH_PICTURE
  std::unique_ptr<PresentationThread> presentation;
#endif
};
Output& output() {
  static Output* o = new Output();
  return *o;
}

void OnPainted() {
  Output& o = output();
  uint64_t index = o.painted.fetch_add(1, std::memory_order_relaxed);
  x360c_frame_fn fn;
  void* ctx;
  {
    std::lock_guard<std::mutex> guard(o.frame_lock);
    fn = o.frame_fn;
    ctx = o.frame_ctx;
  }
  if (fn) {
    fn(ctx, index);
  }
}
}

void SetSurface(void* metal_layer, uint32_t width, uint32_t height,
                float scale) {
  Output& o = output();
  std::lock_guard<std::mutex> guard(o.lock);
  bool same_layer = metal_layer == o.layer;
  o.layer = metal_layer;
  o.width = width;
  o.height = height;
  o.scale = scale;
#if X360C_WITH_PICTURE
  if (o.presentation && same_layer && width && height) {
    o.presentation->Resize(width, height);
  }
#else
  (void)same_layer;
#endif
}

void SetFrameCallback(x360c_frame_fn fn, void* ctx) {
  Output& o = output();
  std::lock_guard<std::mutex> guard(o.frame_lock);
  o.frame_fn = fn;
  o.frame_ctx = ctx;
}

std::unique_ptr<xe::gpu::GraphicsSystem> CreateGraphicsSystem() {
#if X360C_WITH_METAL
  if (output().layer) {
    return std::make_unique<xe::gpu::metal::MetalGraphicsSystem>();
  }
#elif X360C_WITH_VULKAN
  if (output().layer) {
    return std::make_unique<xe::gpu::vulkan::VulkanGraphicsSystem>();
  }
#endif
  return std::make_unique<xe::gpu::null::NullGraphicsSystem>();
}

void AttachPresentation(xe::gpu::GraphicsSystem* graphics) {
#if X360C_WITH_PICTURE
  Output& o = output();
  if (!graphics || !graphics->presenter()) {
    return;
  }
  void* layer;
  uint32_t width, height;
  {
    std::lock_guard<std::mutex> guard(o.lock);
    layer = o.layer;
    width = o.width;
    height = o.height;
  }
  if (!layer) {
    return;
  }
  auto presentation =
      std::make_unique<PresentationThread>(layer, width, height, OnPainted);
  presentation->AttachPresenter(graphics->presenter());
  std::lock_guard<std::mutex> guard(o.lock);
  if (o.layer == layer && o.width && o.height &&
      (o.width != width || o.height != height)) {
    presentation->Resize(o.width, o.height);
  }
  o.presentation = std::move(presentation);
#else
  (void)graphics;
#endif
}

void DetachPresentation() {
#if X360C_WITH_PICTURE
  Output& o = output();
  std::unique_ptr<PresentationThread> presentation;
  {
    std::lock_guard<std::mutex> guard(o.lock);
    presentation = std::move(o.presentation);
  }
  if (presentation) {
    presentation->AttachPresenter(nullptr);
  }
#endif
}

int CaptureFrame(xe::gpu::GraphicsSystem* graphics, uint8_t* pixels,
                 uint32_t capacity, uint32_t* width, uint32_t* height) {
  if (!graphics || !graphics->presenter()) {
    return -1;
  }
  xe::ui::RawImage image;
  if (!graphics->presenter()->CaptureGuestOutput(image) || !image.width ||
      !image.height) {
    return -1;
  }
  if (width) *width = image.width;
  if (height) *height = image.height;
  const size_t row = size_t(image.width) * 4;
  if (!pixels || capacity < row * image.height) {
    return 1;
  }
  for (uint32_t y = 0; y < image.height; ++y) {
    const uint8_t* src = image.data.data() + image.stride * y;
    uint8_t* dst = pixels + row * y;
    for (uint32_t x = 0; x < image.width; ++x) {
      dst[x * 4 + 0] = src[x * 4 + 0];
      dst[x * 4 + 1] = src[x * 4 + 1];
      dst[x * 4 + 2] = src[x * 4 + 2];
      dst[x * 4 + 3] = 0xFF;
    }
  }
  return 0;
}

}
