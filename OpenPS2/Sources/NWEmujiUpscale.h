// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>

NS_ASSUME_NONNULL_BEGIN

@interface NWEmujiUpscale : NSObject
@property (class, nonatomic) BOOL active;
@property (class, nonatomic) float sharpness;
+ (void)startGPUMeter;
+ (double)gpuBusyShare;
@property (class, nonatomic) BOOL logging;
@end

NS_ASSUME_NONNULL_END
