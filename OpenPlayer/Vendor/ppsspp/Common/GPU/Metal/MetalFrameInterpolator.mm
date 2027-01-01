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

#include "ppsspp_config.h"

#import <Foundation/Foundation.h>

#include <algorithm>
#include <cmath>

#include "Common/GPU/Metal/MetalFrameInterpolator.h"
#include "Common/GPU/Metal/FrameInterpolationRequest.h"
#include "FrameInterpolationShaders.h"

static std::atomic<int> g_frameInterpolationRequested{0};

void MetalFrameInterpolationRequest(int refresh) {
	g_frameInterpolationRequested.store(refresh, std::memory_order_relaxed);
}

int MetalFrameInterpolationTakeRequest() {
	return g_frameInterpolationRequested.exchange(0, std::memory_order_relaxed);
}

void MetalFrameInterpolator::SetRefresh(int refresh) {
	const double period = refresh == 30 ? 1.0 / 30.0 : 1.0 / 60.0;
	if (period != period_) {
		period_ = period;
		interval_ = 0.0;
		engaged_ = false;
	}
}

MetalFrameInterpolator::MetalFrameInterpolator() {}

MetalFrameInterpolator::~MetalFrameInterpolator() {
	while (state_.load() == 1)
		[NSThread sleepForTimeInterval:0.005];
}

bool MetalFrameInterpolator::Ready(id<MTLDevice> device) {
	int expected = 0;
	if (state_.compare_exchange_strong(expected, 1)) {
		dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
			bool ok = core_.Prepare(device, nil);
			if (!ok) {
				MTLCompileOptions *options = [MTLCompileOptions new];
				options.languageVersion = MTLLanguageVersion2_4;
				NSError *error = nil;
				id<MTLLibrary> library = [device newLibraryWithSource:@(g_frameInterpolationMSL) options:options error:&error];
				if (!library)
					NSLog(@"NWFrameInterp: kernels unavailable: %@", error);
				ok = library && core_.Prepare(device, library);
			}
			state_.store(ok ? 2 : 3);
		});
	}
	return state_.load() == 2;
}

int MetalFrameInterpolator::Plan(double arrival, float *phase) {
	const double gap = lastArrival_ > 0.0 ? arrival - lastArrival_ : 0.0;
	lastArrival_ = arrival;
	if (gap > 0.25) {
		interval_ = 0.0;
		engaged_ = false;
	} else if (gap > 0.0) {
		interval_ = interval_ > 0.0 ? interval_ + (gap - interval_) * 0.25 : gap;
	}
	const double ratio = interval_ / period_;
	const bool was = engaged_;
	if (!engaged_ && ratio > 1.6)
		engaged_ = true;
	else if (engaged_ && (ratio < 1.15 || (ratio < 1.3 && arrival - engagedAt_ > 1.0)))
		engaged_ = false;
	if (engaged_ != was) {
		statsSwitches_++;
		engagedAt_ = arrival;
		NSLog(@"NWFrameInterp: %s at interval %.1f ms", engaged_ ? "on" : "idle", interval_ * 1000.0);
	}
	slots_ = engaged_ ? std::min(slots_ + gap / period_ - 1.0, 1.5) : 0.0;
	planned_ = 0.0;
	if (!engaged_) {
		chain_->Reset();
		return 0;
	}
	const int images = (int)std::clamp<long>(std::lround(interval_ / period_), 1, 4);
	if (slots_ < 0.95 || gap / period_ < 1.3 || !core_.HasPair() || gap > 0.25) {
		planned_ = chain_->Next(arrival, images, period_).first;
		return 0;
	}
	slots_ -= 1.0;
	*phase = std::clamp((float)(1.0 - period_ / gap), 0.3f, 0.7f);
	planned_ = chain_->Next(arrival, std::max(images, 2), period_).first;
	return 1;
}

id<MTLTexture> MetalFrameInterpolator::OutputFor(id<MTLTexture> bound) {
	id<MTLTexture> out = core_.Output();
	if (!out || bound.textureType != MTLTextureType2DArray)
		return out;
	if (outputArraySource_ != out) {
		outputArray_ = [out newTextureViewWithPixelFormat:out.pixelFormat textureType:MTLTextureType2DArray levels:NSMakeRange(0, 1) slices:NSMakeRange(0, 1)];
		outputArraySource_ = out;
	}
	return outputArray_;
}

void MetalFrameInterpolator::WatchGPU(id<MTLCommandBuffer> cb) {
	[cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
		const double ms = (done.GPUEndTime - done.GPUStartTime) * 1000.0;
		if (ms <= 0.0)
			return;
		gpuCount_.fetch_add(1);
		double sum = gpuSum_.load();
		while (!gpuSum_.compare_exchange_weak(sum, sum + ms)) {}
		double mx = gpuMax_.load();
		while (ms > mx && !gpuMax_.compare_exchange_weak(mx, ms)) {}
	}];
}

void MetalFrameInterpolator::WatchPresented(id<CAMetalDrawable> drawable) {
#if TARGET_OS_SIMULATOR
	(void)drawable;
#else
	const double p = period_;
	[drawable addPresentedHandler:^(id<MTLDrawable> d) {
		const double t = d.presentedTime;
		if (t <= 0.0)
			return;
		const double before = lastPresented_.exchange(t);
		if (before <= 0.0)
			return;
		const int bucket = std::clamp((int)std::lround((t - before) / p), 0, 4);
		presentedBuckets_[bucket].fetch_add(1);
	}];
#endif
}

void MetalFrameInterpolator::Count(int generated) {
	const double now = CACurrentMediaTime();
	statsFrames_++;
	statsGenerated_ += generated;
	if (id<MTLTexture> latest = core_.Latest()) {
		width_ = (int)latest.width;
		height_ = (int)latest.height;
	}
	if (statsStart_ == 0.0)
		statsStart_ = now;
	if (now - statsStart_ < 2.0)
		return;
	const int gpuCount = gpuCount_.exchange(0);
	const double gpuSum = gpuSum_.exchange(0.0);
	const double gpuMax = gpuMax_.exchange(0.0);
	int b[5];
	for (int i = 0; i < 5; i++)
		b[i] = presentedBuckets_[i].exchange(0);
	const double span = now - statsStart_;
	int realWaits = 0;
	double realWaitMax = 0.0;
	const double realWait = deferred_.TakeWaitMs(&realWaits, &realWaitMax);
	NSLog(@"NWFrameInterp: %.1fs game %.1f fps, shown %.1f fps, interval %.1f ms (refresh %.1f ms), %s, %d switches, %dx%d game image, "
		  "gpu per game frame %.3f ms avg %.3f ms max (%d), presented gaps x0:%d x1:%d x2:%d x3:%d x4+:%d, "
		  "real frame drawable wait %.2f ms avg %.2f ms max (%d), 2D overlay in %d frames (%.1f rects)",
		span, statsFrames_ / span, (statsFrames_ + statsGenerated_) / span, interval_ * 1000.0, period_ * 1000.0,
		engaged_ ? "on" : "idle", statsSwitches_, width_, height_, gpuCount ? gpuSum / gpuCount : 0.0, gpuMax, gpuCount, b[0], b[1], b[2], b[3], b[4],
		realWaits ? realWait / realWaits : 0.0, realWaitMax, realWaits,
		statsOverlayFrames_, statsOverlayFrames_ ? (double)statsOverlay_ / statsOverlayFrames_ : 0.0);
	statsSwitches_ = 0;
	statsStart_ = now;
	statsFrames_ = 0;
	statsGenerated_ = 0;
	statsOverlay_ = 0;
	statsOverlayFrames_ = 0;
}

void MetalFrameInterpolator::Reset() {
	deferred_.Flush();
	core_.Reset();
	interval_ = 0.0;
	lastArrival_ = 0.0;
	engaged_ = false;
	planned_ = 0.0;
	chain_->Reset();
}
