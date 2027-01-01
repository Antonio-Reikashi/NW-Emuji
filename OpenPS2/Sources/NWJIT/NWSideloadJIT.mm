// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWSideloadJIT.h"
#import <UIKit/UIKit.h>
#include <atomic>
#include <cstdlib>
#include <mach/mach_time.h>
#include <unistd.h>
#include "NWJITPool.h"
#include "NWJITPoolTable.h"
#include "NWSigningCaps.h"

NSNotificationName const NWSideloadJITChanged = @"NWSideloadJITChanged";

extern "C" void NWPSPInstallJITPool(const NWJITPoolTable *table);
extern "C" void NW3DSInstallJITPool(const NWJITPoolTable *table);
extern "C" void NWVitaInstallJITPool(const NWJITPoolTable *table);

namespace {
constexpr uint64_t kPoolBytes = 336ull << 20;
constexpr double kAttachSeconds = 90;
NSString *const kCheckPending = @"nw.jit.pool-check";

std::atomic<NSInteger> g_phase{NWSideloadJITPhaseOff};
std::atomic<bool> g_busy{false};
NSString *g_failure;
double g_seconds;

void Publish(NWSideloadJITPhase phase, NSString *failure) {
    g_phase.store(phase);
    dispatch_async(dispatch_get_main_queue(), ^{
        g_failure = failure;
        [NSNotificationCenter.defaultCenter postNotificationName:NWSideloadJITChanged object:nil];
    });
}

double Now() {
    static mach_timebase_info_data_t base;
    if (!base.denom) mach_timebase_info(&base);
    return double(mach_absolute_time()) * base.numer / base.denom / 1e9;
}

void Prepare() {
    Publish(NWSideloadJITPhasePreparing, nil);
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    [defaults setBool:YES forKey:kCheckPending];
    [defaults synchronize];
    const double start = Now();
    const bool ok = NWJITPoolCreate(kPoolBytes, true);
    g_seconds = Now() - start;
    [defaults removeObjectForKey:kCheckPending];
    [defaults synchronize];
    NSLog(@"NWJIT pool %s in %.1f s (%s)", ok ? "ready" : "failed", g_seconds, NWJITLastError());
    Publish(ok ? NWSideloadJITPhaseActive : NWSideloadJITPhaseFailed, ok ? nil : @(NWJITLastError()));
}

[[maybe_unused]] void WaitAndPrepare() {
    const double deadline = Now() + kAttachSeconds;
    while (!NWJITDebuggerAttached()) {
        if (Now() > deadline) {
            Publish(NWSideloadJITPhaseFailed, @"timeout");
            return;
        }
        usleep(200 * 1000);
    }
    usleep(500 * 1000);
    Prepare();
}

void PrepareIfAttached() {
    const NWSideloadJITPhase phase = NWSideloadJITPhase(g_phase.load());
    const bool retry = phase == NWSideloadJITPhaseFailed && ([g_failure isEqualToString:@"timeout"] || [g_failure isEqualToString:@"no-tool"]);
    if (phase != NWSideloadJITPhaseOff && !retry) return;
    if (!NWJITDebuggerAttached() || g_busy.exchange(true)) return;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ Prepare(); g_busy = false; });
}
}

NSString *NWSideloadAppGroup(void) {
    char *group = NWSigningAppGroup();
    if (!group) return nil;
    NSString *name = @(group);
    free(group);
    return name;
}

@implementation NWSideloadJIT

+ (NWSideloadJITPhase)phase { return NWSideloadJITPhase(g_phase.load()); }
+ (NSString *)failure { return g_failure; }
+ (double)preparationSeconds { return g_seconds; }
+ (uint64_t)poolBytes { return NWJITCurrentState() == NWJITStateActive ? kPoolBytes : 0; }

+ (const void *)enginePool { return NWJITPoolTableForEngines(); }

+ (void)launch {
    NWPSPInstallJITPool(NWJITPoolTableForEngines());
    NW3DSInstallJITPool(NWJITPoolTableForEngines());
    NWVitaInstallJITPool(NWJITPoolTableForEngines());
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    if ([defaults boolForKey:kCheckPending]) {
        [defaults removeObjectForKey:kCheckPending];
        g_phase.store(NWSideloadJITPhaseHeldAfterCrash);
        return;
    }
#if !TARGET_OS_SIMULATOR
    if (!NWReadSigningCaps(nullptr).getTaskAllow) {
        g_phase.store(NWSideloadJITPhaseNotDebuggable);
        return;
    }
    PrepareIfAttached();
    [NSNotificationCenter.defaultCenter addObserverForName:UIApplicationDidBecomeActiveNotification object:nil
                                                     queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *) { PrepareIfAttached(); }];
#endif
}

+ (void)request {
    if (g_busy.exchange(true)) return;
    const NWSideloadJITPhase phase = self.phase;
    if (phase == NWSideloadJITPhaseActive || phase == NWSideloadJITPhaseNotDebuggable) {
        g_busy = false;
        return;
    }
#if TARGET_OS_SIMULATOR
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ Prepare(); g_busy = false; });
#else
    if (NWJITDebuggerAttached()) {
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ Prepare(); g_busy = false; });
        return;
    }
    NSURLComponents *url = [NSURLComponents componentsWithString:@"stikdebug://enable-jit"];
    url.queryItems = @[[NSURLQueryItem queryItemWithName:@"bundle-id" value:NSBundle.mainBundle.bundleIdentifier ?: @""],
                       [NSURLQueryItem queryItemWithName:@"pid" value:@(getpid()).stringValue],
                       [NSURLQueryItem queryItemWithName:@"script-name" value:@"universal.js"]];
    Publish(NWSideloadJITPhaseWaiting, nil);
    [UIApplication.sharedApplication openURL:url.URL options:@{} completionHandler:^(BOOL opened) {
        if (!opened) {
            Publish(NWSideloadJITPhaseFailed, @"no-tool");
            g_busy = false;
            return;
        }
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ WaitAndPrepare(); g_busy = false; });
    }];
#endif
}

+ (NSDictionary<NSString *, NSNumber *> *)memory {
    const NWSigningCaps caps = NWReadSigningCaps(nullptr);
    return @{@"signatureRead": @(caps.signatureRead),
             @"getTaskAllow": @(caps.getTaskAllow),
             @"increasedMemoryLimit": @(caps.increasedMemoryLimit),
             @"extendedVirtualAddressing": @(caps.extendedVirtualAddressing),
             @"memoryLimitBytes": @(caps.memoryLimitBytes),
             @"largestReservation": @(caps.largestReservation)};
}

@end
