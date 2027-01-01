// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import <UIKit/UIKit.h>
#include "NWOfficialVita.h"
#include "NWOfficialConfig.h"

NS_ASSUME_NONNULL_BEGIN

FOUNDATION_EXPORT bool NWVitaUsesJIT(void);

typedef NS_ENUM(NSInteger, NWVitaPlayPause) {
    NWVitaPlayPauseUser = 1,
    NWVitaPlayPauseMenu = 2,
};

@interface NWVitaPlayHost : NSObject
+ (instancetype)shared;
@property(nonatomic, readonly) NSString *storageRoot;
@property(nonatomic, readonly) NSString *vitaRoot;
- (BOOL)prepare:(NSString *_Nullable *_Nullable)error;
@property(nonatomic, readonly) BOOL ready;
@property(nonatomic, readonly, nullable) NWOfficialVita *handle;

@property(nonatomic, readonly) BOOL mainFirmware;
@property(nonatomic, readonly) BOOL firmwareHLEAvailable;
@property(nonatomic, readonly) BOOL fontFirmware;
@property(nonatomic, readonly) BOOL cpuAvailable;
@property(nonatomic, readonly) BOOL running;
@property(nonatomic, readonly) BOOL paused;
@property(nonatomic, readonly) BOOL importing;
@property(nonatomic, readonly, nullable) NSString *runningTitleID;

@property(nonatomic, readonly) UIView *gameView;

@property(nonatomic) double sessionResolution;
- (BOOL)startTitle:(NSString *)titleID error:(NSString *_Nullable *_Nullable)error;
- (void)stop;
- (void)setPaused:(BOOL)paused reason:(NWVitaPlayPause)reason;
@property(class, nonatomic, readonly) BOOL canSetSpeed;
- (void)setSpeed:(NSInteger)times;
- (void)setTouchButtons:(uint32_t)buttons left:(CGPoint)left right:(CGPoint)right;
- (void)releaseInput;
- (void)reloadPreferences;
+ (int)regionConfirmButtonForTitle:(NSString *)titleID;
@property(class, nonatomic) BOOL automaticConfirmButton;
- (void)captureFrame:(void (^)(UIImage *_Nullable image))completion;
- (NSDictionary<NSString *, NSNumber *> *)metrics;
- (void)skipGraphicsPreparation;
@property(nonatomic, readonly, nullable) NSString *stateRevision;
- (BOOL)saveState:(NSString *)path error:(NSString *_Nullable *_Nullable)error;
- (BOOL)loadState:(NSString *)path incompatible:(BOOL *_Nullable)incompatible error:(NSString *_Nullable *_Nullable)error;
@property(nonatomic, readonly) NSInteger lastStateResult;
@property(class, nonatomic, readonly) NSNotificationName sessionEndedNotification;

@end

NS_ASSUME_NONNULL_END
