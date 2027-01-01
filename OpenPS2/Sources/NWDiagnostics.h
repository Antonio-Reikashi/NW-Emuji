// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#ifdef __OBJC__
#import <Foundation/Foundation.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum NWDiagCounter {
    NWDiagShaderCompiles = 0,
    NWDiagShaderCompileMicros,
    NWDiagTextureDecodes,
    NWDiagTextureInvalidations,
    NWDiagReadbacks,
    NWDiagBlockCompiles,
    NWDiagBlockInvalidations,
    NWDiagDrawableWaits,
    NWDiagDrawableWaitMicros,
    NWDiagFrameSlotWaits,
    NWDiagFrameSlotWaitMicros,
    NWDiagCodecErrors,
    NWDiagGuestFaults,
    NWDiagCacheResets,
    NWDiagCounterCount = 24
} NWDiagCounter;

void NWDiagCount(NWDiagCounter counter, int64_t delta);
void NWDiagName(const char *kind, const char *name);
void NWDiagFrame(void);

typedef struct NWDiagThreadTime {
    char name[32];
    double cpuMs;
    double performanceMs;
} NWDiagThreadTime;

int NWDiagReadThreads(NWDiagThreadTime *rows, int capacity, double *totalMs);
double NWDiagPerformanceGHz(void);
double NWDiagFootprintMB(void);
int NWDiagReadFrameTimes(float *p50, float *p95, float *maxMs);
int NWDiagPercentiles(const float *values, int count, float *p50, float *p95, float *maxMs);
uint64_t NWDiagFrameCount(void);
void NWDiagReadCounters(int64_t *values, int count);
int NWDiagCopyNames(char *buffer, int capacity);
void NWDiagBeginSession(void);
uint64_t NWDiagThreadCPUMicros(void);

typedef enum NWDiagPhase {
    NWDiagPhaseIdle = 0, NWDiagPhaseBooting, NWDiagPhaseRunning, NWDiagPhasePaused, NWDiagPhaseLoadingState,
    NWDiagPhaseSavingState, NWDiagPhaseFastForward, NWDiagPhaseEnding
} NWDiagPhase;

enum { NWDiagCrumbBytes = 64, NWDiagCrumbVersion = 1 };

void NWDiagCrumbBegin(uint32_t session, uint32_t console, const char *path, uint8_t *pad);
void NWDiagCrumbSetPhase(NWDiagPhase phase);
void NWDiagCrumbSetEvent(uint32_t code);
void NWDiagCrumbSetFrames(uint64_t frames);
void NWDiagCrumbTick(uint32_t samples);
void NWDiagCrumbEnd(void);
void NWDiagCrashTarget(int fd, const void *marker, size_t length);
void NWDiagInstallCrashHandlers(void);
int NWDiagReadCrumbFile(const char *path, uint8_t *out);
void NWDiagDevCrash(int kind);

#ifdef __cplusplus
}
#endif

#ifdef __OBJC__
NS_ASSUME_NONNULL_BEGIN
@interface NWDiagnosticsSink : NSObject
+ (void)count:(uint32_t)counter delta:(int64_t)delta;
+ (void)name:(const char *)name kind:(const char *)kind;
+ (void)frame;
@end
NS_ASSUME_NONNULL_END
#endif
