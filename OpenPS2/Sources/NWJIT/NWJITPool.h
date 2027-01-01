// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    NWJITStateUnavailableBuild = 0,
    NWJITStateNotDebuggable,
    NWJITStateWaiting,
    NWJITStatePreparing,
    NWJITStateActive,
    NWJITStateFailed,
} NWJITState;

typedef struct {
    uint8_t *rx;
    uint8_t *rw;
    size_t size;
} NWJITLease;

NWJITState NWJITCurrentState(void);
const char *NWJITLastError(void);

bool NWJITDebuggerAttached(void);
bool NWJITProcessDebugged(void);

bool NWJITPoolCreate(size_t bytes, bool detachWhenDone);

bool NWJITPoolLease(size_t bytes, NWJITLease *out);
void NWJITPoolRelease(const NWJITLease *lease);
size_t NWJITPoolFreeBytes(void);
bool NWJITPoolContains(const void *rx, size_t bytes);

void NWJITFlush(const void *rx, size_t bytes);

#ifdef __cplusplus
}
#endif
