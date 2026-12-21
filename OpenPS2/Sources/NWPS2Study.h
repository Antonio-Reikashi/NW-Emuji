// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import <UIKit/UIKit.h>
FOUNDATION_EXPORT void NWPS2Capture(void (^done)(UIImage *,NSString *,dispatch_block_t));
FOUNDATION_EXPORT void NWPS2OpenSettings(UIViewController *);
FOUNDATION_EXPORT void NWPS2RuntimeReport(void);

typedef struct {
    double gameFPS;
    double videoFPS;
    double speedPercent;
    BOOL gameFPSValid;
    BOOL speedValid;
    double updatedAt;
    BOOL valid;
    BOOL paused;
} NWPS2FPSSnapshot;
FOUNDATION_EXPORT void NWPS2PublishFrameRates(float gameFPS, BOOL gameFPSValid, float videoFPS, float speedPercent);
FOUNDATION_EXPORT NWPS2FPSSnapshot NWPS2ReadVideoFPS(void);
