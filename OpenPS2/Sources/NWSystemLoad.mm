// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <objc/runtime.h>

#include "NWSystemLoad.h"

#include <TargetConditionals.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <mach/mach.h>
#include <os/proc.h>
#include <time.h>

#if NW_LOAD_REGISTRY && !TARGET_OS_SIMULATOR
#include <IOKit/IOKitLib.h>
#define NW_HAS_REGISTRY 1
#endif

namespace {

double Processor() {
    static uint64_t busyBefore = 0, allBefore = 0;
    host_cpu_load_info_data_t info{};
    mach_msg_type_number_t count = HOST_CPU_LOAD_INFO_COUNT;
    const mach_port_t host = mach_host_self();
    const kern_return_t result = host_statistics(host, HOST_CPU_LOAD_INFO, reinterpret_cast<host_info_t>(&info), &count);
    mach_port_deallocate(mach_task_self(), host);
    if (result != KERN_SUCCESS)
        return -1;
    uint64_t all = 0;
    for (const natural_t ticks : info.cpu_ticks)
        all += ticks;
    const uint64_t busy = all - info.cpu_ticks[CPU_STATE_IDLE];
    const bool first = allBefore == 0;
    const uint64_t span = all - allBefore, used = busy - busyBefore;
    allBefore = all;
    busyBefore = busy;
    if (first || span == 0 || span > UINT32_MAX || used > span)
        return -1;
    return 100.0 * double(used) / double(span);
}

double Memory() {
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) != KERN_SUCCESS)
        return -1;
    const double used = double(info.phys_footprint), left = double(os_proc_available_memory());
    if (left > 0)
        return 100.0 * used / (used + left);
    const double total = double([NSProcessInfo processInfo].physicalMemory);
    return total > 0 ? 100.0 * used / total : -1;
}

class GraphicsTime {
public:
    double Share() {
        static std::once_flag once;
        std::call_once(once, [this] { Observe(); });
        const double now = Seconds();
        std::lock_guard lock(mutex);
        const double span = now - readAt, used = busy;
        const bool first = readAt == 0 || span > kIdleAfter;
        busy = 0;
        readAt = now;
        wantedUntil.store(now + kIdleAfter, std::memory_order_relaxed);
        return first || !observing || span <= 0 ? -1 : std::min(100.0, 100.0 * used / span);
    }

private:
    static constexpr double kIdleAfter = 6;

    static double Seconds() { return double(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)) / 1e9; }

    void Add(double start, double end) {
        std::lock_guard lock(mutex);
        start = std::max(start, coveredTo);
        if (end <= start)
            return;
        busy += end - start;
        coveredTo = end;
    }

    void Observe() {
        id<MTLCommandBuffer> sample = [[MTLCreateSystemDefaultDevice() newCommandQueue] commandBuffer];
        const Method method = sample ? class_getInstanceMethod(object_getClass(sample), @selector(commit)) : nullptr;
        if (!method)
            return;
        using Commit = void (*)(id, SEL);
        static Commit original;
        original = reinterpret_cast<Commit>(method_getImplementation(method));
        method_setImplementation(method, imp_implementationWithBlock(^(id<MTLCommandBuffer> buffer) {
          if (Seconds() < wantedUntil.load(std::memory_order_relaxed)) {
              [buffer addCompletedHandler:^(id<MTLCommandBuffer> done) { Add(done.GPUStartTime, done.GPUEndTime); }];
          }
          original(buffer, @selector(commit));
        }));
        observing = true;
    }

    std::mutex mutex;
    std::atomic<double> wantedUntil{0};
    double busy = 0, coveredTo = 0, readAt = 0;
    bool observing = false;
};

#if NW_HAS_REGISTRY
NSNumber *Number(id value) { return [value isKindOfClass:NSNumber.class] ? value : nil; }

id Property(io_service_t service, CFStringRef key) {
    return CFBridgingRelease(IORegistryEntryCreateCFProperty(service, key, kCFAllocatorDefault, 0));
}

double RegistryGraphics() {
    io_iterator_t services = IO_OBJECT_NULL;
    if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOAccelerator"), &services) != KERN_SUCCESS)
        return -1;
    double busiest = -1;
    while (const io_service_t service = IOIteratorNext(services)) {
        const id statistics = Property(service, CFSTR("PerformanceStatistics"));
        if ([statistics isKindOfClass:NSDictionary.class]) {
            if (NSNumber *share = Number(statistics[@"Device Utilization %"]))
                busiest = std::max(busiest, share.doubleValue);
        }
        IOObjectRelease(service);
    }
    IOObjectRelease(services);
    return std::min(busiest, 100.0);
}

void Battery(NWSystemLoad &load) {
    const io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IOServiceMatching("IOPMPowerSource"));
    if (service == IO_OBJECT_NULL)
        return;
    NSNumber *charge = Number(Property(service, CFSTR("CurrentCapacity")));
    NSNumber *full = Number(Property(service, CFSTR("MaxCapacity")));
    if (charge && full.intValue == 100 && charge.intValue >= 0 && charge.intValue <= 100)
        load.battery = charge.intValue;
    if (NSNumber *heat = Number(Property(service, CFSTR("Temperature")))) {
        const double degrees = heat.doubleValue / 100.0;
        if (degrees > 0 && degrees < 100)
            load.temperature = degrees;
    }
    IOObjectRelease(service);
}
#endif

std::mutex g_lastLock;
NWSystemLoad g_last{-1, -1, -1, -1, -1};
uint64_t g_lastAt = 0;

}

extern "C" NWSystemLoad NWLastSystemLoad(void) {
    std::lock_guard lock(g_lastLock);
    const bool recent = g_lastAt != 0 && clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - g_lastAt < 5'000'000'000ull;
    return recent ? g_last : NWSystemLoad{-1, -1, -1, -1, -1};
}

extern "C" NWSystemLoad NWReadSystemLoad(void) {
    static GraphicsTime graphics;
    NWSystemLoad load{Processor(), Memory(), -1, -1, -1};
    @autoreleasepool {
        load.graphics = graphics.Share();
#if NW_HAS_REGISTRY
        if (const double share = RegistryGraphics(); share >= 0)
            load.graphics = share;
        Battery(load);
#endif
    }
    std::lock_guard lock(g_lastLock);
    g_last = load;
    g_lastAt = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
    return load;
}
