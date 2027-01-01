// SPDX-License-Identifier: BSD-3-Clause
#include "xenia/ui/metal/gpu_profile.h"
#include "xenia/ui/metal/frame_pipeline.h"

#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "NWFrameInterpolator.h"
#include "NWFrameTimeline.h"
#include "NWFrameUpscaler.h"
#include "nw_framegen.h"

namespace xe::ui::metal {
namespace {

std::atomic<int> generation{0}, scaling{0};
std::atomic<uint64_t> revision{1};
std::atomic<uint32_t> presented{0}, generated{0};

#if !TARGET_OS_IPHONE
bool Diagnostics() {
  static const bool enabled = std::getenv("X360C_FRAME_DIAG") != nullptr;
  return enabled;
}

void Measure(id<MTLCommandBuffer> cb, bool repeated) {
  static std::atomic<uint64_t> nanos{0};
  static std::atomic<unsigned> samples{0}, rejected{0};
  if (cb.GPUEndTime <= cb.GPUStartTime) return;
  const uint64_t ns = uint64_t((cb.GPUEndTime - cb.GPUStartTime) * 1e9);
  if (repeated) {
    ++rejected;
    return;
  }
  const uint64_t total = nanos.fetch_add(ns) + ns;
  const auto count = ++samples;
  if (count == 1 || count % 30 == 0) {
    std::fprintf(stderr, "interpolation samples=%u rejected=%u gpu_ns=%llu\n",
                 count, rejected.load(), (unsigned long long)total);
  }
}

void CapturePair(id<MTLCommandBuffer> cb, NWFrameInterpolator& frames,
                 id<MTLBuffer> verdict, float phase) {
  static const char* dir = std::getenv("X360C_PAIR_DIR");
  static std::atomic<bool> captured{false};
  if (!dir || captured.load()) return;
  const NSUInteger w = frames.Output().width, h = frames.Output().height;
  const NSUInteger pitch = (w * 4 + 255) & ~NSUInteger(255);
  const NSUInteger length = pitch * h;
  id<MTLBuffer> buffer = [cb.device newBufferWithLength:3 * length
                                                options:MTLResourceStorageModeShared];
  if (!buffer) return;
  const auto format = frames.Output().pixelFormat;
  id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
  NSUInteger offset = 0;
  for (id<MTLTexture> tex in @[frames.Previous(), frames.Output(), frames.Latest()]) {
    [blit copyFromTexture:tex sourceSlice:0 sourceLevel:0
             sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(w, h, 1)
                 toBuffer:buffer destinationOffset:offset
      destinationBytesPerRow:pitch destinationBytesPerImage:length];
    offset += length;
  }
  [blit endEncoding];
  [cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
    if (done.status != MTLCommandBufferStatusCompleted ||
        NWFrameInterpolator::Repeats(verdict)) return;
    auto* bytes = static_cast<const uint8_t*>(buffer.contents);
    NSUInteger different[2] = {};
    for (NSUInteger y = 0; y < h; ++y) {
      auto* row = reinterpret_cast<const uint32_t*>(bytes + y * pitch);
      for (NSUInteger x = 0; x < w; ++x) {
        different[0] += row[x] != row[x + length / 4];
        different[1] += row[x + length / 4] != row[x + length / 2];
      }
    }
    if (std::min(different[0], different[1]) < w * h / 200 ||
        captured.exchange(true)) return;
    char path[1024];
    std::snprintf(path, sizeof(path), "%s/pair.raw", dir);
    if (FILE* f = std::fopen(path, "wb")) {
      std::fprintf(f, "%zu %zu %zu %.6f\n", size_t(w), size_t(h), size_t(format), phase);
      for (NSUInteger y = 0; y < h * 3; ++y) {
        std::fwrite(bytes + y * pitch, 1, w * 4, f);
      }
      std::fclose(f);
    }
  }];
}
#endif

void Submit(id<MTLCommandBuffer> cb, id<CAMetalDrawable> drawable,
            double when, bool active, bool middle, id<MTLBuffer> verdict,
            const std::shared_ptr<NWPresentChain>& chain = nullptr, double planned = 0) {
  if (active) NWFrameInterpolator::WatchDisplayed(drawable);
  [cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
    if (done.status != MTLCommandBufferStatusCompleted) return;
    const bool repeated = middle && NWFrameInterpolator::Repeats(verdict);
    ++presented;
    if (middle && !repeated) ++generated;
    if (active) NWFrameInterpolator::NoteShown(!middle, middle);
#if !TARGET_OS_IPHONE
    if (middle && Diagnostics()) Measure(done, repeated);
#endif
  }];
  if (chain && when > 0) NWFrameInterpolator::PresentAt(cb, drawable, when, chain, planned);
  else if (when > 0) [cb presentDrawable:drawable atTime:when];
  else [cb presentDrawable:drawable];
  gpu_time::OutputBuffer((__bridge MTL::CommandBuffer*)cb, gpu_time::Present);
  [cb commit];
}

}

void BeginFrameSession() {
  presented = generated = 0;
  InvalidateFrameHistory();
}

void InvalidateFrameHistory() { ++revision; }
void SetFrameGeneration(int mode) {
  if (generation.exchange(mode) != mode) InvalidateFrameHistory();
}
void SetFrameUpscale(int mode) { scaling.store(mode); }
FrameStats ReadFrameStats() {
  const auto count = generated.load();
  return {presented.load(), count};
}

struct FramePipeline::State {
  NWFrameInterpolator frames;
  NWFrameUpscaler upscaler;
  std::shared_ptr<NWPresentChain> chain = std::make_shared<NWPresentChain>();
  bool paced = false;
  bool attempted = false;
  std::atomic<uint64_t> ready_revision{0};
  uint64_t epoch = 0, last_submission = 0;
  bool alternate = false;
  double last = 0, average = 0, fraction = 0, deadline = 0;
  unsigned intervals = 0;

  void Reset() {
    frames.Reset();
    chain->Reset();
    paced = false;
    last_submission = 0;
    last = average = fraction = deadline = 0;
    intervals = 0;
    ready_revision.store(0);
  }

  bool Prepare(id<MTLDevice> device) {
    if (attempted) return frames.Ready();
    attempted = true;
    dispatch_data_t data = dispatch_data_create(nw_framegen_metallib,
        sizeof(nw_framegen_metallib), nullptr, ^{});
    NSError* error = nil;
    id<MTLLibrary> library = [device newLibraryWithData:data error:&error];
    if (library && frames.Prepare(device, library)) return true;
    NSLog(@"Frame interpolation unavailable: %@", error);
    return false;
  }

  int Extra(int mode, double now, double& period) {
    double gap = last ? now - last : 0;
    last = now;
    paced = false;
    if (gap <= 0 || gap > 0.125) {
      frames.Reset();
      chain->Reset();
      average = fraction = deadline = 0;
      intervals = 0;
      return 0;
    }
    average += (gap - average) * (intervals ? 0.18 : 1.0);
    ++intervals;
    if (mode == 3) {
      period = std::clamp(average * 0.5, 1.0 / 60, 1.0 / 15);
      return 1;
    }
    period = mode == 1 ? 1.0 / 60 : 1.0 / 30;
    if (intervals < 4 || average < period * 1.12) {
      fraction = deadline = 0;
      chain->Reset();
      return 0;
    }
    paced = true;
    const double ratio = average / period;
    const double slots = std::abs(ratio - std::round(ratio)) < 0.08
                             ? std::round(ratio) : ratio;
    fraction += std::clamp(slots - 1, 0.0, 3.0);
    const int extra = int(fraction);
    fraction -= extra;
    return extra;
  }
};

FramePipeline::FramePipeline() : state_(std::make_unique<State>()) {
  state_->upscaler.SetPlainEnlargement(true);
}
FramePipeline::~FramePipeline() = default;

bool FramePipeline::SkipOutput() {
  auto& s = *state_;
  if (generation.load() != 3 || s.ready_revision.load() != revision.load() ||
      NWFrameInterpolator::Suspended()) {
    s.alternate = false;
    return false;
  }
  s.alternate = !s.alternate;
  return s.alternate;
}

bool FramePipeline::NeedsRegion() const {
  return generation.load() != 0 || scaling.load() == 2;
}

void FramePipeline::SetRegion(float x, float y, float width, float height) {
  state_->frames.SetLayerRegion(x, y, width, height);
  state_->upscaler.SetLayerRegion(x, y, width, height);
}

void FramePipeline::Disconnect() {
  state_->Reset();
  state_->upscaler.Reset();
}

id<MTLTexture> FramePipeline::Scale(id<MTLCommandBuffer> cb, id<MTLTexture> input,
                                    NSUInteger width, NSUInteger height, bool enlarge) {
  auto& up = state_->upscaler;
  const bool smaller = input.width < width && input.height < height;
  const bool larger = input.width * 2 >= width * 3 && input.height * 2 >= height * 3;
  if (!(larger || (enlarge && smaller)) || !up.Ready(cb.device)) return nil;
  auto image = up.Upscale(cb, input, MTLOriginMake(0, 0, 0),
                          MTLSizeMake(input.width, input.height, 1), width, height);
#if !TARGET_OS_IPHONE
  if (Diagnostics() && image) {
    static std::atomic<bool> reported{false};
    if (!reported.exchange(true)) {
      std::fprintf(stderr, "spatial path=%s output=%zux%zu\n", up.Path(),
                   size_t(image.width), size_t(image.height));
    }
  }
#endif
  return image;
}

bool FramePipeline::Present(id<MTLCommandQueue> queue, CAMetalLayer* layer,
                            id<MTLCommandBuffer> cb, id<CAMetalDrawable> drawable,
                            id<MTLTexture> source, uint64_t submission, const Draw& draw) {
  auto& s = *state_;
  if (!cb || !drawable.texture) return false;
  const uint64_t epoch = revision.load();
  const int mode = generation.load(), upscale = scaling.load();
  const bool active = mode && source && submission && !NWFrameInterpolator::Suspended();
  if (s.epoch != epoch || (!active && s.last)) {
    s.Reset();
    s.epoch = epoch;
  }
  int extra = 0;
  double period = 0;
  const double now = CACurrentMediaTime();
  if (active && submission != s.last_submission && s.Prepare(queue.device)) {
    s.last_submission = submission;
    extra = s.Extra(mode, now, period);
    if (mode == 3 || extra || s.fraction > 0) {
      s.frames.Push(cb, source, MTLOriginMake(0, 0, 0),
                    MTLSizeMake(source.width, source.height, 1));
      if (s.frames.Latest()) s.ready_revision.store(epoch);
      if (!s.frames.HasPair()) extra = 0;
    } else {
      s.frames.Reset();
    }
  }
  double show = 0, planned = 0;
  if (active && s.paced && period > 0) planned = s.chain->Next(now, extra + 1, period).first;
  const bool chained = planned > 0;
  if (extra) {
    s.frames.Estimate(cb);
    id<MTLBuffer> verdict = s.frames.CopyVerdict(cb);
    show = chained ? planned : std::clamp(s.deadline, now, now + period);
    for (int n = 1; n <= extra; ++n) {
      const float phase = float(n) / float(extra + 1);
      s.frames.Synthesize(cb, phase, n == 1);
      if (!s.frames.Output() || !draw(cb, drawable, s.frames.Output(), false, upscale)) {
        s.Reset();
        return false;
      }
#if !TARGET_OS_IPHONE
      if (Diagnostics() && n == 1) CapturePair(cb, s.frames, verdict, phase);
#endif
      Submit(cb, drawable, chained ? s.chain->Target(show) : show, true, true, verdict,
             chained ? s.chain : nullptr, show);
      show += period;
      drawable = [layer nextDrawable];
      cb = [queue commandBuffer];
      if (!drawable.texture || !cb) {
        s.Reset();
        return false;
      }
    }
    s.deadline = show + period;
  }
  if (!draw(cb, drawable, source, true, upscale)) return false;
  if (chained && !extra) show = planned;
  Submit(cb, drawable, chained ? s.chain->Target(show) : show, active, false, nil,
         chained ? s.chain : nullptr, show);
  return true;
}

}
