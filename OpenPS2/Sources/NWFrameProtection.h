// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>

NS_ASSUME_NONNULL_BEGIN

@interface NWFrameProtection : NSObject
+ (void)setCrop:(CGRect)crop;
+ (void)replaceRects:(const float *_Nullable)rects count:(NSInteger)count within:(CGRect)area;
+ (BOOL)trackRects:(const float *_Nullable)rects count:(NSInteger)count time:(double)time interval:(double)interval;
+ (void)clear;
+ (NSInteger)copyRects:(float *)rects max:(NSInteger)max crop:(float *)crop;
@end

NS_ASSUME_NONNULL_END
