// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWEmujiUpscale.h"
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <objc/runtime.h>
#include <os/lock.h>

namespace {
std::atomic<bool> g_active{false};
std::atomic<float> g_sharpness{0.5f};
std::atomic<bool> g_logging{false};

os_unfair_lock g_lock = OS_UNFAIR_LOCK_INIT;
double g_windowStart = 0, g_busy = 0, g_lastEnd = 0, g_share = -1;
long g_buffers = 0;
double g_logStart = 0, g_logBusy = 0;
long g_logBuffers = 0;

void Record(double start, double end) {
    if (!(end > start) || start <= 0)
        return;
    os_unfair_lock_lock(&g_lock);
    const double from = std::max(start, g_lastEnd);
    const double busy = end > from ? end - from : 0;
    g_lastEnd = std::max(g_lastEnd, end);
    const double now = CACurrentMediaTime();
    if (g_windowStart == 0)
        g_windowStart = now;
    g_busy += busy;
    g_buffers++;
    if (now - g_windowStart >= 1.0) {
        g_share = std::min(1.0, g_busy / (now - g_windowStart));
        g_windowStart = now;
        g_busy = 0;
        g_buffers = 0;
    }
    g_logBusy += busy;
    g_logBuffers++;
    if (g_logStart == 0)
        g_logStart = now;
    const bool log = g_logging.load(std::memory_order_relaxed) && now - g_logStart >= 2.0;
    double logMs = 0, logSpan = 0;
    long logBuffers = 0;
    if (log) {
        logSpan = now - g_logStart;
        logMs = g_logBusy * 1000.0 / logSpan;
        logBuffers = g_logBuffers;
        g_logStart = now;
        g_logBusy = 0;
        g_logBuffers = 0;
    }
    os_unfair_lock_unlock(&g_lock);
    if (log) {
        fprintf(stdout, "NWGPU busy_ms_per_s=%.1f buffers_per_s=%.0f upscale=%d\n", logMs, logBuffers / logSpan,
            g_active.load() ? 1 : 0);
        fflush(stdout);
    }
}

using CommitIMP = void (*)(id, SEL);
void Hook(Class cls) {
    static CommitIMP originals[4];
    static Class hooked[4];
    static int count = 0;
    for (int i = 0; i < count; i++)
        if (hooked[i] == cls)
            return;
    if (count == 4)
        return;
    const SEL sel = @selector(commit);
    Method method = class_getInstanceMethod(cls, sel);
    if (!method)
        return;
    const int slot = count++;
    hooked[slot] = cls;
    originals[slot] = (CommitIMP)method_getImplementation(method);
    IMP replacement = imp_implementationWithBlock(^(id buffer) {
        [(id<MTLCommandBuffer>)buffer addCompletedHandler:^(id<MTLCommandBuffer> done) {
            Record(done.GPUStartTime, done.GPUEndTime);
        }];
        originals[slot](buffer, sel);
    });
    if (!class_addMethod(cls, sel, replacement, method_getTypeEncoding(method)))
        method_setImplementation(class_getInstanceMethod(cls, sel), replacement);
}
}

@implementation NWEmujiUpscale

+ (BOOL)active { return g_active.load(std::memory_order_relaxed); }
+ (void)setActive:(BOOL)active { g_active.store(active, std::memory_order_relaxed); }
+ (float)sharpness { return g_sharpness.load(std::memory_order_relaxed); }
+ (void)setSharpness:(float)sharpness { g_sharpness.store(std::clamp(sharpness, 0.0f, 1.0f), std::memory_order_relaxed); }
+ (BOOL)logging { return g_logging.load(std::memory_order_relaxed); }
+ (void)setLogging:(BOOL)logging { g_logging.store(logging, std::memory_order_relaxed); }

+ (void)startGPUMeter {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        id<MTLCommandQueue> queue = [device newCommandQueue];
        if (!queue)
            return;
        Hook([[queue commandBuffer] class]);
        Hook([[queue commandBufferWithUnretainedReferences] class]);
    });
}

+ (double)gpuBusyShare {
    os_unfair_lock_lock(&g_lock);
    double share = g_share;
    if (g_windowStart > 0 && CACurrentMediaTime() - g_windowStart > 3.0)
        share = -1;
    os_unfair_lock_unlock(&g_lock);
    return share;
}

@end
