// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWOfficialVita.h"
#if defined(__OBJC__)
#import <UIKit/UIKit.h>
NS_ASSUME_NONNULL_BEGIN
@interface NWOfficialTouchSurface : UIView
@property(nonatomic) NSInteger touchMode;
@property(nonatomic) BOOL rearPanelForNewTouches;
@property(nonatomic) CGRect viewportRect;
- (instancetype)initWithFrame:(CGRect)frame host:(NWOfficialVita *)host;
- (void)cancelAllTouches;
- (void)invalidate;
@end
NS_ASSUME_NONNULL_END
#endif
