// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Metal/Metal.h>

NS_ASSUME_NONNULL_BEGIN

@interface NWRetroFrames : NSObject
@property (nonatomic, readonly) BOOL generated;
- (nullable id<MTLTexture>)next:(id<MTLTexture>)frame changed:(BOOL)changed to30:(BOOL)to30 commands:(id<MTLCommandBuffer>)commands;
- (BOOL)push:(id<MTLTexture>)frame commands:(id<MTLCommandBuffer>)commands;
- (nullable id<MTLTexture>)pictureAt:(float)phase commands:(id<MTLCommandBuffer>)commands;
- (void)reset;
+ (BOOL)suspended;
+ (void)noteGame:(BOOL)game generated:(BOOL)generated;
@end

NS_ASSUME_NONNULL_END
