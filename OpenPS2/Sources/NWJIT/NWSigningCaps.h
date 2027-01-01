// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool signatureRead;
    bool getTaskAllow;
    bool increasedMemoryLimit;
    bool extendedVirtualAddressing;
    uint64_t memoryLimitBytes;
    uint64_t largestReservation;
} NWSigningCaps;

char *NWSigningAppGroup(void);

NWSigningCaps NWReadSigningCaps(const char *executablePath);

#ifdef __cplusplus
}
#endif
