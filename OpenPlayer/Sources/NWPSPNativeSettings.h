// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later
#import <Foundation/Foundation.h>

@interface NWPSPNativeSettings : NSObject
+ (void)open:(void (^)(NSDictionary *schema, NSString *error))completion
      closed:(dispatch_block_t)closed;
+ (void)command:(NSString *)command values:(NSDictionary *)values
      completion:(void (^)(NSDictionary *schema, NSString *error, BOOL nativePanel))completion;
+ (void)nativeRootVisible:(void (^)(BOOL visible))completion;
@end
