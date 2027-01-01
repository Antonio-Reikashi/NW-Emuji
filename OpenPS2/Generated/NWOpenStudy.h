// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later
#import <UIKit/UIKit.h>
#import "NWWayfinderLayout.h"
FOUNDATION_EXPORT void NWOpenStudyPresent(UIViewController *host,UIImage *image,void (^resume)(void));
FOUNDATION_EXPORT void NWOpenServiceSettings(UIViewController *host);
FOUNDATION_EXPORT void NWOpenServiceVerify(UIViewController *host);
FOUNDATION_EXPORT void NWOpenServiceCheck(void);
FOUNDATION_EXPORT void NWOpenStudyPreview(UIViewController *host);
