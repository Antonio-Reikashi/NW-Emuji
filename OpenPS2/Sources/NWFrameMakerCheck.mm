// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWFrameMakerCheck.h"

#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#include <TargetConditionals.h>
#ifndef NW_FRAME_MAKER_CHECK
#define NW_FRAME_MAKER_CHECK 0
#endif
#if NW_FRAME_MAKER_CHECK && !TARGET_OS_SIMULATOR
#import <MetalFX/MetalFX.h>
#import <VideoToolbox/VideoToolbox.h>
#endif
#include <sys/resource.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <string>
#include <vector>

#if !__has_feature(objc_arc)
#error "NWFrameMakerCheck.mm must be compiled with -fobjc-arc"
#endif

namespace {
std::atomic<bool> g_cancel{false};

#if NW_FRAME_MAKER_CHECK && !TARGET_OS_SIMULATOR
double ThreadlessCpuMs() {
	rusage usage{};
	getrusage(RUSAGE_SELF, &usage);
	return (usage.ru_utime.tv_sec + usage.ru_stime.tv_sec) * 1e3 + (usage.ru_utime.tv_usec + usage.ru_stime.tv_usec) / 1e3;
}

double At(std::vector<double> v, double p) {
	if (v.empty())
		return -1;
	std::sort(v.begin(), v.end());
	return v[std::min(v.size() - 1, size_t(p * double(v.size())))];
}

float Picture(float x, float y) {
	return 0.5f + 0.16f * std::sin(x * 0.021f + y * 0.013f) + 0.12f * std::sin(x * 0.09f - y * 0.057f) +
		0.10f * std::sin(x * 0.23f) * std::sin(y * 0.19f) + 0.08f * std::sin((x + y) * 0.41f);
}

void Draw(CVPixelBufferRef buffer, float dx, float dy) {
	CVPixelBufferLockBaseAddress(buffer, 0);
	const size_t w = CVPixelBufferGetWidth(buffer), h = CVPixelBufferGetHeight(buffer), row = CVPixelBufferGetBytesPerRowOfPlane(buffer, 0);
	auto *luma = static_cast<uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(buffer, 0));
	for (size_t y = 0; y < h; y++)
		for (size_t x = 0; x < w; x++)
			luma[y * row + x] = uint8_t(16.5f + 219.0f * std::clamp(Picture(x - dx, y - dy), 0.0f, 1.0f));
	std::memset(CVPixelBufferGetBaseAddressOfPlane(buffer, 1), 128, CVPixelBufferGetBytesPerRowOfPlane(buffer, 1) * CVPixelBufferGetHeightOfPlane(buffer, 1));
	CVPixelBufferUnlockBaseAddress(buffer, 0);
}

double Likeness(CVPixelBufferRef buffer, float dx, float dy) {
	CVPixelBufferLockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
	const size_t w = CVPixelBufferGetWidth(buffer), h = CVPixelBufferGetHeight(buffer), row = CVPixelBufferGetBytesPerRowOfPlane(buffer, 0);
	const auto *luma = static_cast<const uint8_t *>(CVPixelBufferGetBaseAddressOfPlane(buffer, 0));
	double sum = 0;
	size_t n = 0;
	for (size_t y = 64; y + 64 < h; y += 2)
		for (size_t x = 64; x + 64 < w; x += 2, n++) {
			const double d = luma[y * row + x] - (16.0 + 219.0 * std::clamp(Picture(x - dx, y - dy), 0.0f, 1.0f));
			sum += d * d;
		}
	CVPixelBufferUnlockBaseAddress(buffer, kCVPixelBufferLock_ReadOnly);
	return n && sum > 0 ? 10 * std::log10(219.0 * 219.0 * double(n) / sum) : 99;
}

struct Maker {
	VTFrameProcessor *processor = nil;
	std::vector<CVPixelBufferRef> buffers;
	VTLowLatencyFrameInterpolationParameters *job = nil;
	double start_ms = -1;
	NSInteger error = 0;

	bool Open(int width, int height, int images = 2) {
		VTLowLatencyFrameInterpolationConfiguration *conf =
			[[VTLowLatencyFrameInterpolationConfiguration alloc] initWithFrameWidth:width frameHeight:height numberOfInterpolatedFrames:images];
		if (!conf) {
			error = -1;
			return false;
		}
		processor = [VTFrameProcessor new];
		NSError *issue = nil;
		const double begin = CACurrentMediaTime();
		if (![processor startSessionWithConfiguration:conf error:&issue]) {
			error = issue.code ?: -2;
			processor = nil;
			return false;
		}
		start_ms = (CACurrentMediaTime() - begin) * 1000;
		for (NSDictionary *attributes in @[ conf.sourcePixelBufferAttributes, conf.sourcePixelBufferAttributes,
				 conf.destinationPixelBufferAttributes, conf.destinationPixelBufferAttributes ]) {
			CVPixelBufferPoolRef pool = nullptr;
			CVPixelBufferRef buffer = nullptr;
			CVPixelBufferPoolCreate(nullptr, nullptr, (__bridge CFDictionaryRef)attributes, &pool);
			if (pool)
				CVPixelBufferPoolCreatePixelBuffer(nullptr, pool, &buffer);
			CVPixelBufferPoolRelease(pool);
			if (!buffer || CVPixelBufferGetPlaneCount(buffer) != 2) {
				CVPixelBufferRelease(buffer);
				error = -3;
				return false;
			}
			buffers.push_back(buffer);
		}
		Draw(buffers[0], 0, 0);
		Draw(buffers[1], 20, 8);
		auto frame = [&](int i, int time) {
			return [[VTFrameProcessorFrame alloc] initWithBuffer:buffers[i] presentationTimeStamp:CMTimeMake(time, 100)];
		};
		job = [[VTLowLatencyFrameInterpolationParameters alloc] initWithSourceFrame:frame(1, 4) previousFrame:frame(0, 0)
			interpolationPhase:@[ @0.25f, @0.5f ] destinationFrames:@[ frame(2, 1), frame(3, 2) ]];
		if (!job)
			error = -4;
		return job != nil;
	}
	double Run() {
		NSError *issue = nil;
		const double begin = CACurrentMediaTime();
		if (![processor processWithParameters:job error:&issue]) {
			error = issue.code ?: -5;
			return -1;
		}
		return (CACurrentMediaTime() - begin) * 1000;
	}
	~Maker() {
		[processor endSession];
		for (CVPixelBufferRef buffer : buffers)
			CVPixelBufferRelease(buffer);
	}
};

struct Load {
	id<MTLCommandQueue> queue;
	id<MTLComputePipelineState> kernel;
	id<MTLBuffer> out;
	explicit Load(id<MTLDevice> device) {
		queue = [device newCommandQueue];
		id<MTLLibrary> library = [device newLibraryWithSource:@"#include <metal_stdlib>\nusing namespace metal;\n"
			"kernel void load(device float *o [[buffer(0)]], uint i [[thread_position_in_grid]]) {"
			" float v = float(i); for (int k = 0; k < 400; k++) v = fma(v, 0.999f, sin(v)); o[i & 1023] = v; }" options:nil error:nil];
		id<MTLFunction> function = [library newFunctionWithName:@"load"];
		kernel = function ? [device newComputePipelineStateWithFunction:function error:nil] : nil;
		out = [device newBufferWithLength:4096 options:MTLResourceStorageModePrivate];
	}
	double Run() {
		id<MTLCommandBuffer> cb = [queue commandBuffer];
		id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
		[enc setComputePipelineState:kernel];
		[enc setBuffer:out offset:0 atIndex:0];
		[enc dispatchThreads:MTLSizeMake(1 << 20, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
		[enc endEncoding];
		[cb commit];
		[cb waitUntilCompleted];
		return (cb.GPUEndTime - cb.GPUStartTime) * 1000;
	}
};
#endif
}

@implementation NWFrameMakerCheck

+ (BOOL)available { return NW_FRAME_MAKER_CHECK; }

+ (void)cancel { g_cancel.store(true); }

+ (NSDictionary<NSString *, NSNumber *> *)run {
#if !NW_FRAME_MAKER_CHECK
	return nil;
#else
	g_cancel.store(false);
	NSMutableDictionary<NSString *, NSNumber *> *result = [NSMutableDictionary new];
#if TARGET_OS_SIMULATOR
	result[@"vt"] = result[@"fx"] = @0;
	return result;
#else
	id<MTLDevice> device = MTLCreateSystemDefaultDevice();
	const bool supported = VTLowLatencyFrameInterpolationConfiguration.isSupported;
	result[@"vt"] = @(supported);
	result[@"fx"] = @(device && [MTLFXFrameInterpolatorDescriptor supportsDevice:device]);
	result[@"heatBefore"] = @(NSProcessInfo.processInfo.thermalState);
	if (!supported)
		return result;
	result[@"vtSide"] = result[@"vtPixels"] = @(-1);
	if (@available(macOS 27.0, iOS 27.0, *)) {
		result[@"vtSide"] = @([VTLowLatencyFrameInterpolationConfiguration maximumDimensionForSpatialScaleFactor:1]);
		result[@"vtPixels"] = @([VTLowLatencyFrameInterpolationConfiguration maximumPixelCountForSpatialScaleFactor:1]);
	}
	const int limits[][2] = {{960, 540}, {1158, 652}, {1280, 720}, {1600, 900}, {1920, 1080}};
	for (int images = 1; images <= 3; images++) {
		int lines = 0;
		for (const auto &size : limits) {
			if (g_cancel.load())
				return nil;
			@autoreleasepool {
				Maker maker;
				if (!maker.Open(size[0], size[1], images) || maker.Run() < 0)
					break;
				lines = size[1];
			}
		}
		result[[NSString stringWithFormat:@"lines%d", images]] = @(lines);
	}
	const int sizes[][2] = {{960, 540}, {1158, 652}, {1920, 1080}};
	for (const auto &size : sizes) {
		@autoreleasepool {
			if (g_cancel.load())
				return nil;
			NSString *tag = [NSString stringWithFormat:@"_%d", size[1]];
			Maker maker;
			std::vector<double> times;
			double cpu = 0;
			if (maker.Open(size[0], size[1])) {
				result[[@"start" stringByAppendingString:tag]] = @(maker.start_ms);
				for (int i = 0; i < 3; i++)
					maker.Run();
				const double before = ThreadlessCpuMs();
				for (int i = 0; i < 40 && !g_cancel.load(); i++) {
					const double ms = maker.Run();
					if (ms < 0)
						break;
					times.push_back(ms);
				}
				cpu = times.empty() ? -1 : (ThreadlessCpuMs() - before) / double(times.size());
			}
			result[[@"p50" stringByAppendingString:tag]] = @(At(times, 0.5));
			result[[@"p95" stringByAppendingString:tag]] = @(At(times, 0.95));
			result[[@"cpu" stringByAppendingString:tag]] = @(cpu);
			if (maker.error)
				result[[@"err" stringByAppendingString:tag]] = @(maker.error);
			if (size[1] != 652 || times.empty())
				continue;
			result[@"db"] = @(Likeness(maker.buffers[3], 10, 4));
			result[@"dbRepeat"] = @(Likeness(maker.buffers[1], 10, 4));

			Load load(device);
			if (load.kernel) {
				std::vector<double> alone, shared;
				for (int i = 0; i < 30; i++)
					alone.push_back(load.Run());
				dispatch_group_t group = dispatch_group_create();
				auto stop = std::make_shared<std::atomic<bool>>(false);
				__block std::vector<double> busy;
				Maker *worker = &maker;
				dispatch_group_async(group, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
					while (!stop->load()) {
						@autoreleasepool {
							const double ms = worker->Run();
							if (ms < 0)
								break;
							busy.push_back(ms);
						}
					}
				});
				for (int i = 0; i < 60; i++)
					shared.push_back(load.Run());
				stop->store(true);
				dispatch_group_wait(group, DISPATCH_TIME_FOREVER);
				result[@"gpuAlone"] = @(At(alone, 0.5));
				result[@"gpuShared"] = @(At(shared, 0.5));
				result[@"p50_busy"] = @(At(busy, 0.5));
			}

			std::vector<double> first, last;
			const double begin = CACurrentMediaTime();
			for (int i = 0; i < 400; i++) {
				@autoreleasepool {
					if (g_cancel.load())
						return nil;
					const double ms = maker.Run();
					if (ms < 0)
						break;
					(i < 100 ? first : last).push_back(ms);
					if (i >= 100 && i < 300)
						last.clear();
					const double next = begin + (i + 1) * 0.05 - CACurrentMediaTime();
					if (next > 0)
						[NSThread sleepForTimeInterval:next];
				}
			}
			result[@"longFirst"] = @(At(first, 0.95));
			result[@"longLast"] = @(At(last, 0.95));
		}
	}
	result[@"heatAfter"] = @(NSProcessInfo.processInfo.thermalState);
	for (NSString *key in result.allKeys)
		result[key] = @(std::round(result[key].doubleValue * 100) / 100);
	return g_cancel.load() ? nil : result;
#endif
#endif
}

@end
