// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

typedef NS_ENUM(NSInteger, NWSideloadJITPhase) {
    NWSideloadJITPhaseOff = 0,
    NWSideloadJITPhaseNotDebuggable,
    NWSideloadJITPhaseWaiting,
    NWSideloadJITPhasePreparing,
    NWSideloadJITPhaseActive,
    NWSideloadJITPhaseFailed,
    NWSideloadJITPhaseHeldAfterCrash,
};

FOUNDATION_EXPORT NSNotificationName const NWSideloadJITChanged;

@interface NWSideloadJIT : NSObject
@property (class, readonly) NWSideloadJITPhase phase;
@property (class, readonly, nullable) NSString *failure;
@property (class, readonly) double preparationSeconds;
@property (class, readonly) uint64_t poolBytes;

@property (class, readonly) const void *enginePool;

+ (void)launch;
+ (void)request;

+ (NSDictionary<NSString *, NSNumber *> *)memory;
@end

FOUNDATION_EXPORT NSString *_Nullable NWSideloadAppGroup(void);

NS_ASSUME_NONNULL_END
