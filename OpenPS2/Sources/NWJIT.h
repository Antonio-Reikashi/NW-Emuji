// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import <Foundation/Foundation.h>
FOUNDATION_EXPORT BOOL NWJITDevelopmentBuild(void);
FOUNDATION_EXPORT NSDictionary<NSString *,id> *NWJITStatusSnapshot(void);
FOUNDATION_EXPORT void NWJITPublishMemoryState(BOOL allocated,BOOL usesJIT);
