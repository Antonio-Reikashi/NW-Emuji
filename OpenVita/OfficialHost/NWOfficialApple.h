// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWOfficialVita.h"
#if defined(__OBJC__)
#import <UIKit/UIKit.h>
NS_ASSUME_NONNULL_BEGIN
FOUNDATION_EXPORT NWOfficialInput NWOfficialReadControllerInput(void);
FOUNDATION_EXPORT NSNotificationName const NWOfficialSessionEventNotification;

@interface NWOfficialHostLifecycle : NSObject
- (instancetype)initWithHost:(NWOfficialVita *)host gameView:(UIView *)view;
- (void)synchronizeSession;
- (void)reconcileForPlayerResume;
- (NWOfficialResult)resume;
- (void)invalidate;
@end
NS_ASSUME_NONNULL_END
#endif
