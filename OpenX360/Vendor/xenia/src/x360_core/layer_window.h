/*
 * Xbox 360 engine: a window over the app's CAMetalLayer, with its own UI
 * thread for presentation.
 * Released under the BSD license - see LICENSE in the root for more details.
 */

#ifndef X360_CORE_LAYER_WINDOW_H_
#define X360_CORE_LAYER_WINDOW_H_

#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "xenia/ui/presenter.h"
#include "xenia/ui/surface_metal_layer.h"
#include "xenia/ui/window.h"
#include "xenia/ui/windowed_app_context.h"

namespace x360core {

class LayerAppContext;
class LayerWindow;

class PresentationThread {
 public:
  using FrameFn = std::function<void()>;

  PresentationThread(void* layer, uint32_t width, uint32_t height,
                     FrameFn on_painted);
  ~PresentationThread();

  void Call(std::function<void()> fn);
  void AttachPresenter(xe::ui::Presenter* presenter);
  void Resize(uint32_t width, uint32_t height);

  void RequestPaint();
  void NotifyPending();
  void Quit();

 private:
  void Main(void* layer, uint32_t width, uint32_t height);

  std::thread thread_;
  std::mutex lock_;
  std::condition_variable cv_;
  bool ready_ = false;
  bool pending_ = false;
  bool paint_ = false;
  bool resized_ = false;
  uint32_t new_width_ = 0;
  uint32_t new_height_ = 0;
  bool quit_ = false;
  std::unique_ptr<LayerAppContext> context_;
  std::unique_ptr<LayerWindow> window_;
  FrameFn on_painted_;
};

}

#endif
