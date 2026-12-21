// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

extern "C" {
int NWVU1NextExecute(unsigned cycles);
void NWVU1NextReset(void);
int NWVU1NextRelease(void);
unsigned long long NWVU1NextStat(unsigned i);
const char* NWVU1NextStatName(unsigned i);
}
