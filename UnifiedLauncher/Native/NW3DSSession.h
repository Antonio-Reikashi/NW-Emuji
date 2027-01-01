// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>
#import <QuartzCore/CAMetalLayer.h>
NS_ASSUME_NONNULL_BEGIN
FOUNDATION_EXPORT bool NW3DSUsesJIT(void);
@interface NW3DSSession : NSObject
@property(nonatomic,copy,nullable) void (^frameHandler)(UIImage * _Nullable image);
@property(nonatomic,copy,nullable) void (^metricsHandler)(NSDictionary<NSString *,id> *metrics);
@property(nonatomic,copy,nullable) void (^failureHandler)(NSString *message);
@property(atomic,readonly) BOOL usingMetal;
@property(atomic) BOOL requiresMetal;
@property(atomic) unsigned initialResolutionScale;
@property(atomic) BOOL requiresIsolatedStorage;
@property(atomic) BOOL benchmarkTracingEnabled;
@property(atomic,copy,readonly) NSDictionary<NSString *,id> *storageDiagnostics;
@property(atomic,readonly) uint64_t presentedFrames;
+ (BOOL)engineOptionsAvailable;
+ (BOOL)coreActive;
+ (NSDictionary<NSString *,NSNumber *> *)prepareProgress;
+ (void)skipPreparation;
+ (int64_t)pipelineBuilds;
- (void)setOutputFilter:(unsigned)filter flags:(unsigned)flags;
+ (nullable NSDictionary<NSString *,id> *)systemProfileInUserDirectory:(NSURL *)user;
+ (BOOL)saveStatesAvailable;
- (void)inspectStatesAtURLs:(NSArray<NSURL *> *)urls completion:(void (^)(NSArray<NSNumber *> *statuses))completion;
- (void)saveStateToURL:(NSURL *)url previewURL:(nullable NSURL *)preview completion:(void (^)(NSInteger status))completion;
- (void)loadStateFromURL:(NSURL *)url completion:(void (^)(NSInteger status))completion;
- (instancetype)initWithGameURL:(NSURL *)gameURL systemDirectory:(NSURL *)system saveDirectory:(NSURL *)saves;
- (void)startWithMetalLayer:(nullable CAMetalLayer *)layer completion:(void (^)(NSError * _Nullable error))completion NS_SWIFT_NAME(start(metalLayer:completion:));
- (void)setPaused:(BOOL)paused reason:(NSString *)reason;
- (void)setInputMask:(uint16_t)mask circleX:(float)x circleY:(float)y cstickX:(float)cx cstickY:(float)cy source:(NSString *)source;
- (void)setTouchX:(double)x y:(double)y down:(BOOL)down;
- (void)releaseInputs;
- (void)setSideBySide:(BOOL)sideBySide;
- (void)setSideBySide:(BOOL)sideBySide swapped:(BOOL)swapped;
+ (BOOL)layoutSwapAvailable;
- (void)setSideBySide:(BOOL)sideBySide swapped:(BOOL)swapped largeScreen:(unsigned)twentieths;
+ (BOOL)largeScreenAvailable;
+ (unsigned)largeScreenMaximum;
- (void)readTouch:(void(^)(BOOL pressed,unsigned x,unsigned y))done;
- (void)updateResolutionScale:(unsigned)scale;
- (void)setSpeedMultiplier:(unsigned)multiplier;
- (void)setBenchmarkStartVI:(uint64_t)start endVI:(uint64_t)end;
- (void)setBenchmarkAutoA:(BOOL)enabled;
- (nullable NSString *)configureBenchmarkInputPlan:(NSArray<NSDictionary<NSString *,NSNumber *> *> *)events stopAtVI:(uint64_t)stop NS_SWIFT_NAME(configureBenchmarkInputPlan(_:stopAtVI:));
- (void)resizeMetalWidth:(unsigned)width height:(unsigned)height;
- (void)captureForStudy:(void (^)(UIImage * _Nullable image,NSError * _Nullable error))completion NS_SWIFT_NAME(captureForStudy(completion:));
- (void)finishBenchmarkArtifacts:(void (^)(NSDictionary<NSString *,id> *artifacts))completion;
- (void)checkpointShaderCache:(void (^)(NSDictionary<NSString *,id> *checkpoint))completion;
- (void)stopWithCompletion:(void (^)(void))completion NS_SWIFT_NAME(stop(completion:));
@end
NS_ASSUME_NONNULL_END
