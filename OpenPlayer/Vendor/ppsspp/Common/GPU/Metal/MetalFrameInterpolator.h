// Copyright (c) 2012- PPSSPP Project.

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License 2.0 for more details.

// A copy of the GPL 2.0 should have been included with the program.
// If not, see http://www.gnu.org/licenses/

// Official git repository and contact information can be found at
// https://github.com/hrydgard/ppsspp and http://www.ppsspp.org/.

#pragma once

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <atomic>
#include <memory>

#include "NWFrameInterpolator.h"
#include "NWFrameTimeline.h"

class MetalFrameInterpolator {
public:
	MetalFrameInterpolator();
	~MetalFrameInterpolator();

	bool Ready(id<MTLDevice> device);
	int Plan(double arrival, float *phase);
	NWFrameInterpolator &Core() { return core_; }
	NWDeferredPresent &Deferred() { return deferred_; }
	id<MTLTexture> OutputFor(id<MTLTexture> bound);
	double Period() const { return period_; }
	double ShowAt(int image) const { return planned_ > 0.0 ? chain_->Target(planned_ + image * period_) : 0.0; }
	double Planned(int image) const { return planned_ > 0.0 ? planned_ + image * period_ : 0.0; }
	const std::shared_ptr<NWPresentChain> &Chain() const { return chain_; }
	void SetRefresh(int refresh);

	void WatchGPU(id<MTLCommandBuffer> cb);
	void WatchPresented(id<CAMetalDrawable> drawable);
	void Count(int generated);
	void CountOverlay(int rects) { statsOverlay_ += rects; statsOverlayFrames_ += rects > 0 ? 1 : 0; }
	void Reset();

private:
	NWFrameInterpolator core_;
	NWDeferredPresent deferred_;
	std::atomic<int> state_{0};
	id<MTLTexture> outputArray_;
	__unsafe_unretained id<MTLTexture> outputArraySource_ = nil;

	double period_ = 1.0 / 60.0;
	std::shared_ptr<NWPresentChain> chain_ = std::make_shared<NWPresentChain>();
	double planned_ = 0.0;
	double lastArrival_ = 0.0;
	double interval_ = 0.0;
	double slots_ = 0.0;
	bool engaged_ = false;
	double engagedAt_ = 0.0;
	int statsSwitches_ = 0;

	double statsStart_ = 0.0;
	int statsFrames_ = 0, statsGenerated_ = 0, statsOverlay_ = 0, statsOverlayFrames_ = 0;
	int width_ = 0, height_ = 0;
	std::atomic<int> gpuCount_{0};
	std::atomic<double> gpuSum_{0.0}, gpuMax_{0.0};
	std::atomic<double> lastPresented_{0.0};
	std::atomic<int> presentedBuckets_[5] = {};
};
