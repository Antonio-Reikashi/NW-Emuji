// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifdef __OBJC__
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <cstdint>

class NWFrameInterpolator;

class NWPacedPresent {
public:
	NWPacedPresent();
	~NWPacedPresent();
	NWPacedPresent(const NWPacedPresent &) = delete;
	NWPacedPresent &operator=(const NWPacedPresent &) = delete;

	bool Take(double now, double period, CAMetalLayer *layer, NWFrameInterpolator &core, bool instead = false);

	void Keep(id<MTLCommandBuffer> cb, NWFrameInterpolator &core, id<MTLTexture> frame, MTLSize size);

	void Produce(id<MTLCommandQueue> queue, NWFrameInterpolator &core,
		bool (^finish)(id<MTLCommandBuffer> cb, id<MTLTexture> picture, id<MTLTexture> target));

	bool Affordable() const;
	int Level() const;

	void Stop();

	struct Statistics {
		unsigned frames = 0;
		unsigned images = 0;
		unsigned distinct = 0;
		unsigned made = 0;
		unsigned repeats = 0;
		unsigned late = 0;
		unsigned waited = 0;
		double delay = 0;
		double lead = 0;
		double transit = 0;
		double spacing_p50 = 0, spacing_p95 = 0, spacing_max = 0;
		double gpu_per_second = 0;
		double ready_p95 = 0;
		bool system = false;
		int steps = 0;
		int level = 0;
	};
	Statistics TakeStatistics();

private:
	struct Impl;
	Impl *impl_;
};
#endif
