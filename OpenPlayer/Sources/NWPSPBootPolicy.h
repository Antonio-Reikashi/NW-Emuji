// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

enum class NWPSPBootDecision { Allowed, JitUnavailable, InvalidCore };
constexpr NWPSPBootDecision NWPSPBootCPUDecision(int core,bool canJit) {
    switch(core) {
    case 0: case 2:return NWPSPBootDecision::Allowed;
    case 1: case 3:return canJit?NWPSPBootDecision::Allowed:NWPSPBootDecision::JitUnavailable;
    default:return NWPSPBootDecision::InvalidCore;
    }
}
