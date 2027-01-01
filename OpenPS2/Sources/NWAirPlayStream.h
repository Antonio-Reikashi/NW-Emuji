// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import <Foundation/Foundation.h>
#import <CoreVideo/CoreVideo.h>
#import <CoreGraphics/CoreGraphics.h>

@class CAMetalLayer;

NS_ASSUME_NONNULL_BEGIN

#ifdef __cplusplus
extern "C" {
#endif
void NWStreamAudioSetActive(bool capture, bool mutePhone);
void NWStreamAudioTapF32(float *samples, uint32_t frames, uint32_t channels, uint32_t rate, uint64_t hostTime);
void NWStreamAudioTapS16(int16_t *samples, uint32_t frames, uint32_t channels, uint32_t rate, uint64_t hostTime);
uint32_t NWStreamAudioRead(float *destination, uint32_t maxFrames, double *endTime);
uint64_t NWStreamAudioPushedFrames(void);
void NWStreamAudioReset(void);
void NWListenAudioInstallHooks(void);
void NWListenAudioSetActive(bool active);
uint32_t NWListenAudioRead(float *destination, uint32_t maxFrames);
uint64_t NWListenAudioPushedFrames(void);
uint32_t NWListenAudioSources(void);
#ifdef __cplusplus
}
#endif

@interface NWAirPlayCapture : NSObject
+ (void)installHooks;
+ (void)refreshEngineTaps;
- (instancetype)initWithWidth:(int)width height:(int)height fps:(int)fps;
@property(nonatomic, readonly) int width;
@property(nonatomic, readonly) int height;
@property(atomic) BOOL stamp;
@property(atomic, copy, nullable) void (^onFrame)(CVPixelBufferRef buffer, double time, uint32_t counter, double gpuMilliseconds);
@property(nonatomic, weak, nullable) CAMetalLayer *metalSource;
@property(atomic) CGRect sourceRect;
- (void)submitImage:(CGImageRef)image time:(double)time;
@property(atomic, readonly) uint64_t capturedFrames;
@property(atomic, readonly) uint64_t droppedFrames;
- (void)stop;
@end

NS_ASSUME_NONNULL_END
