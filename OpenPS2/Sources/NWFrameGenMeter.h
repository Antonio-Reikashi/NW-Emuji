// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface NWFrameGenMeter : NSObject
+ (void)noteGameFrames:(NSInteger)game generated:(NSInteger)generated;
+ (void)noteDisplayedAt:(double)presentedTime;
+ (void)noteDisplayedAt:(double)presentedTime identity:(uint64_t)identity;
+ (BOOL)readGameRate:(double *)game shownRate:(double *)shown;
+ (void)reset;
+ (void)setSuspended:(BOOL)suspended;
+ (BOOL)suspended;
@end

NS_ASSUME_NONNULL_END
