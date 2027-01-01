// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    void *context;
    void (*video)(void *, const uint32_t *, unsigned, unsigned, size_t);
    void (*audio)(void *, const int16_t *, size_t);
} NW3DSCallbacks;
bool NW3DSOpen(const char *systemDirectory, const char *saveDirectory, NW3DSCallbacks callbacks);
bool NW3DSLoad(const char *path);
bool NW3DSRunFrame(void);
void NW3DSInput(uint16_t buttons, int16_t circleX, int16_t circleY,
                int16_t cstickX, int16_t cstickY, bool touch, int16_t touchX, int16_t touchY);
void NW3DSPause(bool paused);
void NW3DSClose(void);
const char *NW3DSError(void);
const char *NW3DSUserDirectory(void);
const char *NW3DSShaderCacheDirectory(void);
bool NW3DSStoragePathsValid(void);
const char *NW3DSCPUBackend(void);
bool NW3DSUsesJIT(void);
unsigned NW3DSSampleRate(void);
void NW3DSSetLayout(bool sideBySide);
void NW3DSSetLayoutSwap(bool swapped);
void NW3DSSetLargeScreen(unsigned twentieths);
unsigned NW3DSLargeScreenMaximum(void);
bool NW3DSReadTouch(unsigned *x, unsigned *y);
bool NW3DSSetResolutionScale(unsigned scale);
bool NW3DSSetOption(const char *key, const char *value);
unsigned NW3DSResolutionScale(void);
typedef struct {double game_fps,system_fps,emulation_speed;uint64_t game_frames;} NW3DSMetrics;
bool NW3DSReadMetrics(NW3DSMetrics *metrics);
typedef struct {uint64_t unsupported_instructions;uint32_t last_pc,last_raw_or_prefix,last_core;bool last_thumb;} NW3DSInstructionDiagnostics;
bool NW3DSReadInstructionDiagnostics(NW3DSInstructionDiagnostics *diagnostics);
bool NW3DSCopyFrameRGBA(uint32_t *pixels,size_t capacityPixels,unsigned *width,unsigned *height);
bool NW3DSAttachMetalLayer(void *layer);
void NW3DSResizeMetalLayer(unsigned pixelWidth,unsigned pixelHeight);
const char *NW3DSRenderer(void);
typedef struct {
    uint64_t frameSerial,gameFrames;
    double fenceWaitMs,acquireMs,queueLockWaitMs,queueSubmitMs,queuePresentMs,resizeMs;
    uint32_t swapchainGeneration,presentStatus;
} NW3DSGPUTimings;
void NW3DSSetGPUTimingEnabled(bool enabled);
bool NW3DSReadGPUTimings(NW3DSGPUTimings *timings);
bool NW3DSFlushShaderCache(void);
typedef struct {
    uint64_t presents;uint32_t presentBuckets[5];double presentMaxMs;
    uint32_t glassSamples,glassMissed;uint32_t glassBuckets[5];double glassMaxMs;
    double acquireMaxMs,submitMaxMs;
    uint64_t pipelineBuilds;double pipelineBuildMs,pipelineBuildMaxMs;
    uint64_t pipelineWaits;double pipelineWaitMs,pipelineWaitMaxMs;
    uint64_t skippedDraws;
    uint64_t ioReads,ioBytes;double ioReadMs,ioMaxMs;
    uint64_t ioEmuReads;double ioEmuReadMs;
} NW3DSPacingStats;
bool NW3DSReadPacingStats(NW3DSPacingStats *stats,bool reset);
void NW3DSSetPresentTime(double hostSeconds);
void NW3DSSetOutputFilter(unsigned filter,unsigned flags);
typedef struct {uint32_t prepared,total;bool preparing;double lastPrepareMs;} NW3DSPrepareProgress;
bool NW3DSReadPrepareProgress(NW3DSPrepareProgress *progress);
void NW3DSSkipPreparation(void);
typedef enum {
    NW3DS_STATE_OK = 0,
    NW3DS_STATE_MISSING = 1,
    NW3DS_STATE_CORRUPT = 2,
    NW3DS_STATE_OTHER_GAME = 3,
    NW3DS_STATE_INCOMPATIBLE = 4,
    NW3DS_STATE_OTHER_VERSION = 5,
} NW3DSStateStatus;
typedef struct {uint64_t titleID,createdUnix,bytes;char revision[41];char build[21];} NW3DSStateInfo;
int NW3DSInspectState(const char *path,uint64_t expectedTitle,NW3DSStateInfo *info);
bool NW3DSSaveState(const char *path);
bool NW3DSLoadState(const char *path);
const char *NW3DSStateRevision(void);
const char *NW3DSBuildTag(void);
bool NW3DSReadCPU(uint32_t *pc,uint32_t *r0);
#ifdef __cplusplus
}
#endif
