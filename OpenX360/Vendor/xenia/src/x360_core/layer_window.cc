/*
 * Xbox 360 engine: a window over the app's CAMetalLayer, with its own UI
 * thread for presentation.
 * Released under the BSD license - see LICENSE in the root for more details.
 */

#include "x360_core/layer_window.h"

#include "xenia/base/threading.h"

#include <pthread.h>

namespace x360core {

class LayerAppContext final : public xe::ui::WindowedAppContext {
 public:
  explicit LayerAppContext(PresentationThread& owner) : owner_(owner) {}
  void Pump() { ExecutePendingFunctionsFromUIThread(); }

 protected:
  void NotifyUILoopOfPendingFunctions() override { owner_.NotifyPending(); }
  void PlatformQuitFromUIThread() override { owner_.Quit(); }

 private:
  PresentationThread& owner_;
};

class LayerWindow final : public xe::ui::Window {
 public:
  LayerWindow(xe::ui::WindowedAppContext& context, PresentationThread& owner,
              void* layer, uint32_t width, uint32_t height)
      : Window(context, "", width, height),
        owner_(owner),
        layer_(layer),
        width_(width),
        height_(height) {}
  ~LayerWindow() override { EnterDestructor(); }

  void Paint() { OnPaint(); }

  void Resize(uint32_t width, uint32_t height) {
    width_ = width;
    height_ = height;
    if (surface_) {
      surface_->SetLayerSize(width, height);
    }
    WindowDestructionReceiver receiver(this);
    OnActualSizeUpdate(width, height, receiver);
  }

 protected:
  bool OpenImpl() override {
    WindowDestructionReceiver receiver(this);
    OnActualSizeUpdate(width_, height_, receiver);
    return true;
  }

  void RequestCloseImpl() override {
    WindowDestructionReceiver receiver(this);
    OnBeforeClose(receiver);
    if (receiver.IsWindowDestroyed()) {
      return;
    }
    OnAfterClose();
  }

  std::unique_ptr<xe::ui::Surface> CreateSurfaceImpl(
      xe::ui::Surface::TypeFlags allowed_types) override {
    surface_ = nullptr;
    if (!layer_ || !(allowed_types & xe::ui::Surface::kTypeFlag_MetalLayer)) {
      return nullptr;
    }
    auto surface =
        std::make_unique<xe::ui::MetalLayerSurface>(layer_, width_, height_);
    surface_ = surface.get();
    return surface;
  }

  void RequestPaintImpl() override { owner_.RequestPaint(); }

 private:
  PresentationThread& owner_;
  void* layer_;
  uint32_t width_;
  uint32_t height_;
  xe::ui::MetalLayerSurface* surface_ = nullptr;
};

PresentationThread::PresentationThread(void* layer, uint32_t width,
                                       uint32_t height, FrameFn on_painted)
    : on_painted_(std::move(on_painted)) {
  thread_ = std::thread([this, layer, width, height]() {
    xe::threading::set_name("Presentation");
    xe::threading::set_latency_critical();
    Main(layer, width, height);
  });
  std::unique_lock<std::mutex> guard(lock_);
  cv_.wait(guard, [this]() { return ready_; });
}

PresentationThread::~PresentationThread() {
  Quit();
  if (thread_.joinable()) {
    thread_.join();
  }
}

void PresentationThread::Main(void* layer, uint32_t width, uint32_t height) {
  pthread_setname_np("X360 Present");
  pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
  context_ = std::make_unique<LayerAppContext>(*this);
  window_ =
      std::make_unique<LayerWindow>(*context_, *this, layer, width, height);
  window_->Open();
  {
    std::lock_guard<std::mutex> guard(lock_);
    ready_ = true;
  }
  cv_.notify_all();
  for (;;) {
    bool paint, resize;
    uint32_t new_width, new_height;
    {
      std::unique_lock<std::mutex> guard(lock_);
      cv_.wait(guard,
               [this]() { return pending_ || paint_ || resized_ || quit_; });
      if (quit_) {
        break;
      }
      paint = paint_;
      resize = resized_;
      new_width = new_width_;
      new_height = new_height_;
      pending_ = false;
      paint_ = false;
      resized_ = false;
    }
    context_->Pump();
    if (resize) {
      window_->Resize(new_width, new_height);
    }
    if (paint) {
      window_->Paint();
      if (on_painted_) {
        on_painted_();
      }
    }
  }
  window_->SetPresenter(nullptr);
  window_.reset();
  context_.reset();
}

void PresentationThread::Call(std::function<void()> fn) {
  context_->CallInUIThreadSynchronous(std::move(fn));
}

void PresentationThread::AttachPresenter(xe::ui::Presenter* presenter) {
  Call([this, presenter]() { window_->SetPresenter(presenter); });
}

void PresentationThread::Resize(uint32_t width, uint32_t height) {
  {
    std::lock_guard<std::mutex> guard(lock_);
    new_width_ = width;
    new_height_ = height;
    resized_ = true;
  }
  cv_.notify_all();
}

void PresentationThread::RequestPaint() {
  {
    std::lock_guard<std::mutex> guard(lock_);
    paint_ = true;
  }
  cv_.notify_all();
}

void PresentationThread::NotifyPending() {
  {
    std::lock_guard<std::mutex> guard(lock_);
    pending_ = true;
  }
  cv_.notify_all();
}

void PresentationThread::Quit() {
  {
    std::lock_guard<std::mutex> guard(lock_);
    quit_ = true;
  }
  cv_.notify_all();
}

}
