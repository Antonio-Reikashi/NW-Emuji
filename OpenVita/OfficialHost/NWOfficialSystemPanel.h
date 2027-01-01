// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWOfficialVita.h"
#if defined(__OBJC__)
#import <UIKit/UIKit.h>
NS_ASSUME_NONNULL_BEGIN
@interface NWOfficialSystemPanel : UIView
@property(nonatomic) CGRect viewportRect;
- (instancetype)initWithFrame:(CGRect)frame host:(NWOfficialVita *)host;
- (void)refresh;
- (void)invalidate;
@property(nonatomic, readonly) BOOL showingDialog;
@end
NS_ASSUME_NONNULL_END
#endif
