// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "engine.h"
#include "frame_pipeline.h"

#import <Foundation/Foundation.h>
#include <pthread.h>

#include <atomic>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace {

struct Area {
  double x, y, w, h;
};

Area Fit(double width, double height, double aspect) {
  double w = width, h = width / aspect;
  if (h > height) {
    h = height;
    w = height * aspect;
  }
  w = std::round(w);
  h = std::round(h);
  return {std::floor((width - w) / 2), std::floor((height - h) / 2), w, h};
}

class Presenter {
 public:
  void Surface(void* layer, uint32_t width, uint32_t height) {
    bool here;
    {
      std::lock_guard<std::mutex> guard(lock_);
      next_ = (__bridge CAMetalLayer*)layer;
      next_width_ = width;
      next_height_ = height;
      moved_ = again_ = true;
      here = !running_;
    }
    if (here) Settle();
    wake_.notify_all();
  }

  void Start() {
    if (thread_.joinable()) return;
    {
      std::lock_guard<std::mutex> guard(lock_);
      quit_ = false;
      running_ = true;
    }
    shown_ = 0;
    xboxc::BeginFrameSession();
    thread_ = std::thread([this] { Main(); });
  }

  void Stop() {
    {
      std::lock_guard<std::mutex> guard(lock_);
      quit_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
    {
      std::unique_lock<std::mutex> guard(lock_);
      running_ = false;
      wake_.wait_for(guard, std::chrono::seconds(1), [this] { return busy_ == 0; });
    }
    Settle();
  }

  void Wake() {
    {
      std::lock_guard<std::mutex> guard(lock_);
      fresh_ = true;
    }
    wake_.notify_all();
  }

  void Redraw() {
    {
      std::lock_guard<std::mutex> guard(lock_);
      again_ = true;
    }
    wake_.notify_all();
  }

 private:
  void Settle() {
    std::lock_guard<std::mutex> surface(surface_lock_);
    CAMetalLayer* next;
    {
      std::lock_guard<std::mutex> guard(lock_);
      if (!moved_) return;
      moved_ = false;
      next = next_;
      width_ = next_width_;
      height_ = next_height_;
    }
    if (next != layer_) pipeline_.Disconnect();
    layer_ = next;
    if (layer_ && device_) Configure();
  }

  void Configure() {
    layer_.device = device_;
    layer_.pixelFormat = MTLPixelFormatBGRA8Unorm;
    layer_.maximumDrawableCount = 3;
    layer_.allowsNextDrawableTimeout = YES;
    if (width_ && height_) layer_.drawableSize = CGSizeMake(width_, height_);
  }

  bool Prepare(id<MTLDevice> device) {
    if (device == device_) return pipe_ != nil;
    device_ = device;
    queue_ = [device newCommandQueue];
    static NSString* const text =
        @"#include <metal_stdlib>\n"
         "using namespace metal;\n"
         "struct V { float4 at [[position]]; float2 uv; };\n"
         "vertex V picture_v(uint i [[vertex_id]]) {\n"
         "  float2 p = float2(i & 1, i >> 1);\n"
         "  return {float4(p.x * 2 - 1, 1 - p.y * 2, 0, 1), p};\n"
         "}\n"
         "fragment float4 picture_f(V v [[stage_in]], texture2d<float> t [[texture(0)]]) {\n"
         "  constexpr sampler s(filter::linear, address::clamp_to_edge);\n"
         "  return float4(t.sample(s, v.uv).rgb, 1);\n"
         "}\n";
    NSError* error = nil;
    id<MTLLibrary> library = [device newLibraryWithSource:text options:nil error:&error];
    MTLRenderPipelineDescriptor* want = [MTLRenderPipelineDescriptor new];
    want.vertexFunction = [library newFunctionWithName:@"picture_v"];
    want.fragmentFunction = [library newFunctionWithName:@"picture_f"];
    want.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    pipe_ = library ? [device newRenderPipelineStateWithDescriptor:want error:&error] : nil;
    std::lock_guard<std::mutex> guard(surface_lock_);
    if (layer_) Configure();
    return pipe_ != nil;
  }

  bool Draw(id<MTLCommandBuffer> cb, id<MTLTexture> target, id<MTLTexture> source, const Area& at, int upscale) {
    if (!source) return false;
    if (upscale) {
      id<MTLTexture> larger = pipeline_.Scale(cb, source, NSUInteger(at.w), NSUInteger(at.h), true);
      if (larger) source = larger;
    }
    MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = target;
    pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
    [enc setRenderPipelineState:pipe_];
    [enc setViewport:MTLViewport{at.x, at.y, at.w, at.h, 0, 1}];
    [enc setFragmentTexture:source atIndex:0];
    [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    [enc endEncoding];
    return true;
  }

  void Paint(bool again) {
    FrameView f;
    if (!engine_frame_take(&f)) return;
    id<MTLTexture> source = (__bridge_transfer id<MTLTexture>)f.texture;
    f.texture = nullptr;
    if (f.swap_id == shown_ && !again) {
      engine_frame_give(&f);
      return;
    }
    engine_frame_wait(&f);
    if (!source || !Prepare(source.device)) {
      engine_frame_give(&f);
      return;
    }
    std::lock_guard<std::mutex> guard(surface_lock_);
    id<CAMetalDrawable> drawable = layer_ ? [layer_ nextDrawable] : nil;
    id<MTLCommandBuffer> cb = drawable ? [queue_ commandBuffer] : nil;
    if (!cb) {
      engine_frame_give(&f);
      return;
    }
    const double w = drawable.texture.width, h = drawable.texture.height;
    const Area at = Fit(w, h, engine_aspect());
    if (pipeline_.NeedsRegion()) {
      pipeline_.SetRegion(float(at.x / w), float(at.y / h), float(at.w / w), float(at.h / h));
    }
    auto draw = [&](id<MTLCommandBuffer> buffer, id<CAMetalDrawable> target, id<MTLTexture> picture, bool, int up) {
      return Draw(buffer, target.texture, picture, at, up);
    };
    {
      std::lock_guard<std::mutex> count(lock_);
      ++busy_;
    }
    const bool shown = pipeline_.Present(queue_, layer_, cb, drawable, source, f.swap_id, draw);
    id<MTLCommandBuffer> last = [queue_ commandBuffer];
    [last addCompletedHandler:^(id<MTLCommandBuffer>) {
      engine_frame_give(&f);
      {
        std::lock_guard<std::mutex> count(this->lock_);
        --this->busy_;
      }
      this->wake_.notify_all();
    }];
    [last commit];
    if (shown) shown_ = f.swap_id;
  }

  void Main() {
    pthread_setname_np("Xbox Present");
    pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    for (;;) {
      bool again;
      {
        std::unique_lock<std::mutex> guard(lock_);
        wake_.wait(guard, [this] { return fresh_ || again_ || quit_; });
        if (quit_) return;
        again = again_;
        fresh_ = again_ = false;
      }
      @autoreleasepool {
        Settle();
        Paint(again);
      }
    }
  }

  std::mutex lock_, surface_lock_;
  std::condition_variable wake_;
  std::thread thread_;
  bool fresh_ = false, again_ = false, quit_ = false, running_ = false, moved_ = false;
  CAMetalLayer* next_ = nil;
  uint32_t next_width_ = 0, next_height_ = 0;
  int busy_ = 0;
  uint32_t shown_ = 0;
  CAMetalLayer* layer_ = nil;
  uint32_t width_ = 0, height_ = 0;
  id<MTLDevice> device_ = nil;
  id<MTLCommandQueue> queue_ = nil;
  id<MTLRenderPipelineState> pipe_ = nil;
  xboxc::FramePipeline pipeline_;
};

Presenter& Shared() {
  static Presenter* one = new Presenter;
  return *one;
}

}

extern "C" {

void present_surface(void* layer, uint32_t width, uint32_t height) { Shared().Surface(layer, width, height); }
void present_start(void) { Shared().Start(); }
void present_stop(void) { Shared().Stop(); }
void present_wake(void) { Shared().Wake(); }
void present_redraw(void) { Shared().Redraw(); }
void present_modes(int upscale, int frame_gen) {
  if (upscale >= 0) xboxc::SetFrameUpscale(upscale);
  if (frame_gen >= 0) xboxc::SetFrameGeneration(frame_gen == 3 ? 1 : frame_gen);
}
void present_counts(uint32_t* presented, uint32_t* generated) {
  const auto s = xboxc::ReadFrameStats();
  *presented = s.presented;
  *generated = s.generated;
}

}
