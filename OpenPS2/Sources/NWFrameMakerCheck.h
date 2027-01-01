// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN
@interface NWFrameMakerCheck : NSObject
+ (BOOL)available;
+ (nullable NSDictionary<NSString *, NSNumber *> *)run;
+ (void)cancel;
@end
NS_ASSUME_NONNULL_END
