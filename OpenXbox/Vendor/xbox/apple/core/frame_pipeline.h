// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace xboxc {

struct FrameStats {
  uint32_t presented;
  uint32_t generated;
};

void BeginFrameSession();
void InvalidateFrameHistory();
void SetFrameGeneration(int mode);
void SetFrameUpscale(int mode);
FrameStats ReadFrameStats();

}

#ifdef __OBJC__
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <functional>
#include <memory>

namespace xboxc {

class FramePipeline {
 public:
  FramePipeline();
  ~FramePipeline();
  bool SkipOutput();
  bool NeedsRegion() const;
  void Disconnect();
  void SetRegion(float x, float y, float width, float height);
  using Draw = std::function<bool(id<MTLCommandBuffer>, id<CAMetalDrawable>,
                                  id<MTLTexture>, bool, int)>;
  bool Present(id<MTLCommandQueue> queue, CAMetalLayer* layer,
               id<MTLCommandBuffer> buffer, id<CAMetalDrawable> drawable,
               id<MTLTexture> source, uint64_t submission, const Draw& draw);
  id<MTLTexture> Scale(id<MTLCommandBuffer> cb, id<MTLTexture> input,
                       NSUInteger width, NSUInteger height, bool enlarge);

 private:
  struct State;
  std::unique_ptr<State> state_;
};

}
#endif
