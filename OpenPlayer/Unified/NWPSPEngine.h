// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import <UIKit/UIKit.h>
FOUNDATION_EXPORT void NWPSPStart(UIViewController *presenter, NSString *path);
typedef void (^NWPSPBootReady)(void);
typedef void (^NWPSPBootIntro)(NWPSPBootReady _Nonnull start);
FOUNDATION_EXPORT void NWPSPStartWithIntro(UIViewController *presenter, NSString *path, NWPSPBootIntro _Nullable intro);
FOUNDATION_EXPORT void NWPSPConfigure(UIViewController *presenter);
FOUNDATION_EXPORT void NWPSPReturnToLibrary(void);
FOUNDATION_EXPORT void NWPSPShutdown(void);
FOUNDATION_EXPORT void NWPSPEmbeddedInitialize(void);
FOUNDATION_EXPORT NSDictionary<NSString *, NSNumber *> *NWPSPConfigValues(void);
FOUNDATION_EXPORT BOOL NWPSPConfigSet(NSString *key, NSNumber *value);
FOUNDATION_EXPORT NSDictionary<NSString *, NSNumber *> *NWPSPConfigValuesForScope(BOOL global);
FOUNDATION_EXPORT BOOL NWPSPConfigSetForScope(NSString *key, NSNumber *value, BOOL global);
FOUNDATION_EXPORT void NWPSPSetUpscaleResolution(int scale);
FOUNDATION_EXPORT NSDictionary<NSString *, id> *NWPSPConfigInfo(void);
FOUNDATION_EXPORT BOOL NWPSPConfigDeleteGameProfile(void);
FOUNDATION_EXPORT NSString *NWPSPConfigNicknameForScope(BOOL global);
FOUNDATION_EXPORT BOOL NWPSPConfigSetNicknameForScope(NSString *nickname, BOOL global);
@class CAMetalLayer;
FOUNDATION_EXPORT void NWPSPSetHostChrome(UIViewController * chrome, void (^ layout)(CGRect viewport, BOOL playing, BOOL physical));
FOUNDATION_EXPORT void NWPSPSetPaused(BOOL paused);
FOUNDATION_EXPORT void NWPSPSetHostViewport(CGRect viewport);
enum {
    NWPSPButtonSelect = 0x1, NWPSPButtonStart = 0x8,
    NWPSPButtonUp = 0x10, NWPSPButtonRight = 0x20, NWPSPButtonDown = 0x40, NWPSPButtonLeft = 0x80,
    NWPSPButtonL = 0x100, NWPSPButtonR = 0x200,
    NWPSPButtonTriangle = 0x1000, NWPSPButtonCircle = 0x2000, NWPSPButtonCross = 0x4000, NWPSPButtonSquare = 0x8000,
};
FOUNDATION_EXPORT void NWPSPSetButtons(uint32_t buttons);
FOUNDATION_EXPORT void NWPSPSetAnalog(float x, float y);
FOUNDATION_EXPORT void NWPSPStateDirectory(void (^completion)(NSString * _Nullable firstState));
FOUNDATION_EXPORT void NWPSPSaveSlot(NSInteger slot, BOOL load, void (^ completion)(BOOL ok));
FOUNDATION_EXPORT BOOL NWPSPCanSwapUMD(void);
FOUNDATION_EXPORT void NWPSPSwapUMD(NSString *path, void (^completion)(BOOL ok));
FOUNDATION_EXPORT void NWPSPSetSpeed(int multiplier, BOOL silent);
FOUNDATION_EXPORT NSDictionary<NSString *, NSNumber *> * NWPSPReadSpeed(void);
FOUNDATION_EXPORT NSDictionary<NSString *, NSNumber *> * NWPSPGraphicsPreparation(void);
FOUNDATION_EXPORT NSDictionary<NSString *, NSNumber *> * NWPSPReadDiagnostics(void);
FOUNDATION_EXPORT void NWPSPSkipGraphicsPreparation(void);
FOUNDATION_EXPORT void NWPSPCaptureFrame(void (^ completion)(UIImage * image));
FOUNDATION_EXPORT void NWPSPStudy(void);
FOUNDATION_EXPORT void NWPSPReset(void);
FOUNDATION_EXPORT void NWPSPOpenSettings(void);
FOUNDATION_EXPORT int NWPSPAddExternalOutput(CAMetalLayer * layer, int width, int height);
FOUNDATION_EXPORT void NWPSPResizeExternalOutput(int output, int width, int height);
FOUNDATION_EXPORT void NWPSPRemoveExternalOutput(int output);
typedef void (*NWPSPAudioTapFunction)(int16_t *samples, uint32_t frames, uint32_t channels, uint32_t rate, uint64_t hostTime);
FOUNDATION_EXPORT void NWPSPSetAudioTap(NWPSPAudioTapFunction _Nullable tap);
FOUNDATION_EXPORT BOOL NWPSPUsesJIT(void);
