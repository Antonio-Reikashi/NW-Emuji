// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void NWExitGuardRearm(void);

void NWExitGuardSetEngineStop(void (*stop)(void));

#ifdef __cplusplus
}
#endif
