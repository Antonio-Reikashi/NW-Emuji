// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NW_TURBO_HOLD 2.0
#define NW_TURBO_SHORTEST 0.04
#define NW_TURBO_LONGEST 5.0

typedef struct NWTurbo {
    uint64_t held;
    uint64_t repeating;
    uint64_t up;
    uint64_t gap;
    uint64_t tap;
    double due[64];
    double frame;
    uint32_t round;
} NWTurbo;

void NWTurboConfigure(bool enabled, double interval, bool keeps);
bool NWTurboEnabled(void);
void NWTurboStop(void);

uint64_t NWTurboFilter(NWTurbo *turbo, uint64_t held, uint64_t keys, double now, double rate, double poll);
double NWTurboNext(const NWTurbo *turbo);
bool NWTurboBusy(const NWTurbo *turbo);

#ifdef __cplusplus
}
#endif
