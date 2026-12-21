// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "loss.h"

#include <TargetConditionals.h>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <mutex>

namespace nwvk {
namespace {

std::atomic<const Device*> lostDevice{nullptr};
std::atomic<uint64_t> failures{0};

const char* Name(NSInteger code) {
    switch (code) {
    case MTLCommandBufferErrorInternal: return "internal";
    case MTLCommandBufferErrorTimeout: return "timeout";
    case MTLCommandBufferErrorPageFault: return "page fault";
    case MTLCommandBufferErrorAccessRevoked: return "access revoked";
    case MTLCommandBufferErrorNotPermitted: return "not permitted";
    case MTLCommandBufferErrorOutOfMemory: return "out of memory";
    case MTLCommandBufferErrorInvalidResource: return "invalid resource";
    case MTLCommandBufferErrorMemoryless: return "memoryless";
    case MTLCommandBufferErrorStackOverflow: return "stack overflow";
    default: return "unknown";
    }
}

struct Application {
    std::mutex mutex;
    std::condition_variable changed;
    bool background = false;
    std::atomic<bool> refused{false};

    Application() {
        const auto follow = [this](NSString* name, bool away) {
            [NSNotificationCenter.defaultCenter addObserverForName:name object:nil queue:nil
                                                        usingBlock:^(NSNotification*) {
                                                          std::scoped_lock lock{mutex};
                                                          background = away;
                                                          if (!away) refused = false;
                                                          changed.notify_all();
                                                        }];
        };
        follow(@"UIApplicationDidEnterBackgroundNotification", true);
        follow(@"UIApplicationWillEnterForegroundNotification", false);
    }
};

Application& App() {
    static auto* app = new Application;
    return *app;
}

}

bool Lost(const Device& device) noexcept {
    return lostDevice.load(std::memory_order_acquire) == &device;
}

void ReportFailedBuffer(Device& device, uint64_t submission, id<MTLCommandBuffer> buffer) {
    const NSInteger code = [buffer.error.domain isEqualToString:MTLCommandBufferErrorDomain] ? buffer.error.code : -1;
    bool fatal = code == MTLCommandBufferErrorAccessRevoked;
#if TARGET_OS_OSX
    fatal |= code == MTLCommandBufferErrorDeviceRemoved;
#endif
    if (code == MTLCommandBufferErrorNotPermitted) App().refused = true;
    const uint64_t count = ++failures;
    if (fatal || count <= 8 || std::has_single_bit(count)) {
        Log("Metal command buffer failed: code %ld (%s), buffer \"%s\" of submission %llu, %llu failed so far%s: %s",
            long(code), Name(code), buffer.label ? buffer.label.UTF8String : "", submission, count,
            fatal ? ", the device is lost" : "", buffer.error.localizedDescription.UTF8String);
    }
    if (fatal) lostDevice.store(&device, std::memory_order_release);
}

void WaitForForeground() {
    auto& app = App();
    if (!app.refused.load(std::memory_order_relaxed)) return;
    std::unique_lock lock{app.mutex};
    if (app.changed.wait_for(lock, std::chrono::seconds{5}, [&] { return !app.background; })) app.refused = false;
}

void ForgetFailures(const Device* device) {
    App();
    failures = 0;
    lostDevice.compare_exchange_strong(device, nullptr);
}

}
