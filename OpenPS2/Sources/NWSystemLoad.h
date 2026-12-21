// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NWSystemLoad {
    double processor;
    double memory;
    double graphics;
    double temperature;
    int battery;
} NWSystemLoad;

NWSystemLoad NWReadSystemLoad(void);
NWSystemLoad NWLastSystemLoad(void);

#ifdef __cplusplus
}
#endif
