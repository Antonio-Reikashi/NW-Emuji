// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#import <Metal/Metal.h>
#include <TargetConditionals.h>

#if defined(NW_FRAMEGEN_SYSTEM) && !TARGET_OS_SIMULATOR && \
	__has_include(<VideoToolbox/VTFrameProcessor_LowLatencyFrameInterpolation.h>)
#define NW_SYSTEM_INTERPOLATION 1
#import <QuartzCore/QuartzCore.h>
#import <VideoToolbox/VideoToolbox.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace NWSystemInterpolation {

struct Picture {
	CVPixelBufferRef buffer = nullptr;
	id<MTLTexture> luma, chroma;
	std::atomic<int> uses{0};

	bool Make(id<MTLDevice> device, NSDictionary *attributes) {
		NSMutableDictionary *wanted = [attributes mutableCopy];
		wanted[(id)kCVPixelBufferMetalCompatibilityKey] = @YES;
		CVPixelBufferPoolRef pool = nullptr;
		CVPixelBufferPoolCreate(nullptr, nullptr, (__bridge CFDictionaryRef)wanted, &pool);
		if (pool)
			CVPixelBufferPoolCreatePixelBuffer(nullptr, pool, &buffer);
		CVPixelBufferPoolRelease(pool);
		IOSurfaceRef surface = buffer ? CVPixelBufferGetIOSurface(buffer) : nullptr;
		if (!surface || CVPixelBufferGetPlaneCount(buffer) != 2)
			return false;
		auto plane = [&](size_t index, MTLPixelFormat format) {
			MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
				width:CVPixelBufferGetWidthOfPlane(buffer, index) height:CVPixelBufferGetHeightOfPlane(buffer, index) mipmapped:NO];
			desc.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
			return [device newTextureWithDescriptor:desc iosurface:surface plane:index];
		};
		luma = plane(0, MTLPixelFormatR8Unorm);
		chroma = plane(1, MTLPixelFormatRG8Unorm);
		return luma && chroma;
	}
	~Picture() { CVPixelBufferRelease(buffer); }
	API_AVAILABLE(macos(26.0), ios(26.0)) VTFrameProcessorFrame *Frame(int64_t time) const {
		return [[VTFrameProcessorFrame alloc] initWithBuffer:buffer presentationTimeStamp:CMTimeMake(time, 1000)];
	}
};

struct Session {
	static constexpr int kMost = 7;

	VTFrameProcessor *processor API_AVAILABLE(macos(26.0), ios(26.0)) = nil;
	int width = 0, height = 0;
	std::array<Picture, 4> sources;
	std::array<Picture, 14> results;
	int64_t pairs = 0;
	std::atomic<double> cost{0.006}, finished{0};
	std::atomic<int> state{0};

	static std::pair<int, int> Fit(int w, int h) {
		constexpr double most = 1280.0 * 720.0, side = 1280.0;
		const double scale = std::min({1.0, std::sqrt(most / (double(w) * h)), side / w, side / h});
		if (scale >= 1.0)
			return {w, h};
		return {std::max(2, int(w * scale) & ~1), std::max(2, int(h * scale) & ~1)};
	}

	void Open(id<MTLDevice> device) {
		if (@available(macOS 26.0, iOS 26.0, tvOS 26.0, *))
			OpenSupported(device);
		else
			state.store(-1, std::memory_order_release);
	}
	void OpenSupported(id<MTLDevice> device) API_AVAILABLE(macos(26.0), ios(26.0), tvos(26.0)) {
		VTLowLatencyFrameInterpolationConfiguration *conf = VTLowLatencyFrameInterpolationConfiguration.isSupported ?
			[[VTLowLatencyFrameInterpolationConfiguration alloc] initWithFrameWidth:width frameHeight:height numberOfInterpolatedFrames:1] : nil;
		VTFrameProcessor *made = conf ? [VTFrameProcessor new] : nil;
		bool ok = made && [made startSessionWithConfiguration:conf error:nil];
		for (Picture &p : sources)
			ok = ok && p.Make(device, conf.sourcePixelBufferAttributes);
		for (Picture &p : results)
			ok = ok && p.Make(device, conf.destinationPixelBufferAttributes);
		processor = made;
		if (ok) {
			VTLowLatencyFrameInterpolationParameters *job = [[VTLowLatencyFrameInterpolationParameters alloc]
				initWithSourceFrame:sources[1].Frame(1000) previousFrame:sources[0].Frame(0) interpolationPhase:@[ @0.5f ]
				destinationFrames:@[ results[0].Frame(500) ]];
			ok = job && [made processWithParameters:job error:nil];
			const double begin = CACurrentMediaTime();
			ok = ok && [made processWithParameters:job error:nil];
			cost = CACurrentMediaTime() - begin;
		}
		state.store(ok ? 1 : -1, std::memory_order_release);
	}
	~Session() {
		if (@available(macOS 26.0, iOS 26.0, *))
			[processor endSession];
	}

	template <size_t N>
	static Picture *Idle(std::array<Picture, N> &all) {
		for (Picture &p : all)
			if (p.uses.load(std::memory_order_acquire) == 0)
				return &p;
		return nullptr;
	}
	static void Use(const std::shared_ptr<Session> &self, Picture *picture, id<MTLCommandBuffer> cb) {
		picture->uses.fetch_add(1, std::memory_order_relaxed);
		std::shared_ptr<Session> keep = self;
		[cb addCompletedHandler:^(id<MTLCommandBuffer>) {
			(void)keep;
			picture->uses.fetch_sub(1, std::memory_order_release);
		}];
	}
	int Fineness(double limit) const {
		const double each = cost.load(std::memory_order_relaxed);
		return each > limit ? 0 : std::clamp(int(limit / each), 1, 3);
	}
	static int Place(float phase, int fineness) {
		const int step = 8 >> fineness;
		return std::clamp(int(std::lround(phase * 8.0f / float(step))) * step, step, 8 - step);
	}
	static void Time(const std::shared_ptr<Session> &self, id<MTLCommandBuffer> cb, bool made) {
		std::shared_ptr<Session> keep = self;
		const double given = CACurrentMediaTime();
		[cb addCompletedHandler:^(id<MTLCommandBuffer>) {
			const double now = CACurrentMediaTime(), before = std::max(given, keep->finished.exchange(now));
			const double old = keep->cost.load(std::memory_order_relaxed);
			if (made && now > before && now - before < 0.2)
				keep->cost.store(old + (now - before - old) * 0.1, std::memory_order_relaxed);
		}];
	}
	bool Middle(id<MTLCommandBuffer> cb, const Picture &older, int from, const Picture &newer, int to, const Picture &into) {
		if (@available(macOS 26.0, iOS 26.0, tvOS 26.0, *)) {
			const int64_t begin = pairs * 1000;
			VTLowLatencyFrameInterpolationParameters *job = [[VTLowLatencyFrameInterpolationParameters alloc]
				initWithSourceFrame:newer.Frame(begin + to * 125) previousFrame:older.Frame(begin + from * 125)
				interpolationPhase:@[ @0.5f ] destinationFrames:@[ into.Frame(begin + (from + to) * 125 / 2) ]];
			if (!job)
				return false;
			[processor processWithCommandBuffer:cb parameters:job];
			return true;
		}
		return false;
	}
};

}
#else
#define NW_SYSTEM_INTERPOLATION 0
#endif
