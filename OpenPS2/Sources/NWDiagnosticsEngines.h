// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#import <Foundation/Foundation.h>

typedef struct NWDiagPS2Sample {
    BOOL valid;
    float speed;
    float eeUsage, gsUsage, vuUsage;
    float iopUsage, gpuUsage;
    float eeMs, gsMs, gpuMs;
    float internalFPS;
    int frames;
    float p50, p95, maxMs;
    uint64_t frameNumber;
} NWDiagPS2Sample;

FOUNDATION_EXPORT void NWDiagReadPS2(NWDiagPS2Sample *out);
