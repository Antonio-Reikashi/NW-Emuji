// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifdef __OBJC__
#import <Metal/Metal.h>
#if defined(NW_NATIVE_METAL_CHECK) && defined(NW_METAL_PRESENT)
#include "NWMetal.h"
#endif

class NWFrameUpscaler {
public:
	NWFrameUpscaler();
	~NWFrameUpscaler();
	NWFrameUpscaler(const NWFrameUpscaler &) = delete;
	NWFrameUpscaler &operator=(const NWFrameUpscaler &) = delete;

	static bool Requested();
	static float RequestedSharpness();

	bool Ready(id<MTLDevice> device);

	id<MTLTexture> Upscale(id<MTLCommandBuffer> cb, id<MTLTexture> source, MTLOrigin origin, MTLSize size,
		NSUInteger width, NSUInteger height);
	bool UpscaleInto(id<MTLCommandBuffer> cb, id<MTLTexture> source, MTLOrigin origin, MTLSize size, id<MTLTexture> target);

#if defined(NW_NATIVE_METAL_CHECK) && defined(NW_METAL_PRESENT)
	NWMetal::Submission PrepareSpatial(id<MTLCommandQueue> queue, id<MTLTexture> source,
		id<MTLTexture> output, NWMetal::Timeline sync, NSURL *testURL = nil);
#endif

	void SetPlainEnlargement(bool plain);
	void SetProtectedRegions(const float *xywh, int count);
	void SetLayerRegion(float x, float y, float width, float height);

	const char *Path() const;
	void Reset();

private:
	struct Impl;
	Impl *impl_;
};
#endif
