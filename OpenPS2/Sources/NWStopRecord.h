// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum NWStopKind { NWStopNone = 0, NWStopSignal, NWStopException, NWStopExit } NWStopKind;
typedef enum NWStopState { NWStopStateStarting = 0, NWStopStateActive, NWStopStateAway, NWStopStateClosed } NWStopState;

enum { NWStopFrames = 32, NWStopImages = 48 };

typedef struct NWStopImage {
    uint64_t base, end;
    uint8_t uuid[16];
    char name[32];
} NWStopImage;

typedef struct NWStopRecord {
    uint32_t magic, size, build, kind, state;
    int32_t signal;
    uint32_t mainThread, frameCount, imageCount;
    uint64_t bootSeconds, startSeconds, stopSeconds;
    char exception[48];
    uint64_t frames[NWStopFrames];
    NWStopImage images[NWStopImages];
} NWStopRecord;

bool NWStopOpen(const char *path, uint32_t build, NWStopRecord *previous);
void NWStopSetState(NWStopState state);
void NWStopReadImages(void);
void NWStopNoteSignal(int signal, const void *context);
void NWStopNoteException(const char *name, const uintptr_t *addresses, int count);
void NWStopNoteExit(void);
void NWStopClose(void);
uint64_t NWStopBootSeconds(void);
bool NWStopReadPrevious(NWStopRecord *out);

#ifdef __cplusplus
}
#endif
