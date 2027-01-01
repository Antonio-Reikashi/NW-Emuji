// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWJITPool.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t size;
    NWJITState (*state)(void);
    bool (*lease)(size_t bytes, NWJITLease *out);
    void (*release)(const NWJITLease *lease);
    size_t (*freeBytes)(void);
    void (*flush)(const void *rx, size_t bytes);
} NWJITPoolTable;

const NWJITPoolTable *NWJITPoolTableForEngines(void);

#ifdef __cplusplus
}
#endif
