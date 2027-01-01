// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifdef __OBJC__
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <cstdint>
#include <memory>

class NWPresentChain;

class NWFrameInterpolator {
public:
	NWFrameInterpolator();
	~NWFrameInterpolator();
	NWFrameInterpolator(const NWFrameInterpolator &) = delete;
	NWFrameInterpolator &operator=(const NWFrameInterpolator &) = delete;

	bool Prepare(id<MTLDevice> device, id<MTLLibrary> library = nil);
	bool Ready() const;

	void Push(id<MTLCommandBuffer> cb, id<MTLTexture> source, MTLOrigin origin, MTLSize size);
	bool HasPair() const;
	void Estimate(id<MTLCommandBuffer> cb);
	void Synthesize(id<MTLCommandBuffer> cb, float phase, bool protect = true);
#if defined(NW_NATIVE_METAL_CHECK)
	bool Interpolate4(id<MTLCommandBuffer> producer, float phase, bool estimate = true);
	uint64_t Completed4() const;
#endif
	void Make(id<MTLCommandQueue> queue, const float *phases, int count,
		void (^each)(id<MTLCommandBuffer> cb, int index, id<MTLTexture> picture, id<MTLBuffer> verdict),
		void (^commit)(id<MTLCommandBuffer> cb, bool drawn));
	void AllowSystem(bool allow);
	bool UsedSystem() const;
	id<MTLTexture> Output() const;
	id<MTLTexture> Latest() const;
	id<MTLTexture> Previous() const;
	id<MTLBuffer> CopyVerdict(id<MTLCommandBuffer> cb);
	static bool Repeats(id<MTLBuffer> verdict);
	static float Change(id<MTLBuffer> verdict);
	static void Copy(id<MTLCommandBuffer> cb, id<MTLTexture> image, id<MTLTexture> target, MTLOrigin origin);
	void Reset();

	static void NoteShown(int game, int generated);
	static void WatchDisplayed(id<CAMetalDrawable> drawable);
	static void NoteDisplayed(double at, uint64_t identity);
	static bool Suspended();
	static void PresentAt(id<MTLCommandBuffer> cb, id<CAMetalDrawable> drawable, double at,
		const std::shared_ptr<NWPresentChain> &chain, double planned);

	void SetProtectedRegions(const float *xywh, int count);
	void SetLayerRegion(float x, float y, float width, float height);

private:
	struct Impl;
	Impl *impl_;
};

@class CAMetalLayer;

class NWDeferredPresent {
public:
	NWDeferredPresent();
	~NWDeferredPresent();
	NWDeferredPresent(const NWDeferredPresent &) = delete;
	NWDeferredPresent &operator=(const NWDeferredPresent &) = delete;

	id<MTLTexture> Target(id<MTLDevice> device, CAMetalLayer *layer);
	void Schedule(id<MTLCommandQueue> queue, CAMetalLayer *layer, double delay, double minimum);
	void ScheduleAt(id<MTLCommandQueue> queue, CAMetalLayer *layer, double delay, double at,
		const std::shared_ptr<NWPresentChain> &chain, double planned);
	void Flush();
	void Cancel();
	void SetCountDisplayed(bool count);
	double TakeWaitMs(int *count, double *maxMs);

private:
	struct State;
	State *state_;
};
#endif
