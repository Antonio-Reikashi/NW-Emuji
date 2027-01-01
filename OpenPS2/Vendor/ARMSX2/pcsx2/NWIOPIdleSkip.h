// SPDX-FileCopyrightText: 2026 Nihongo Wayfinder contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if defined(NW_NOJIT_IOP_IDLE_SKIP) && NW_NOJIT_IOP_IDLE_SKIP && (!defined(NW_IOS_STATIC_EXECUTION) || !NW_IOS_STATIC_EXECUTION)
#error "NW_NOJIT_IOP_IDLE_SKIP requires NW_IOS_STATIC_EXECUTION"
#endif
#include <algorithm>
#include <cstdint>
#include <limits>

namespace NWIOPIdleSkip
{
struct Policy
{
    bool enabled = false;
    bool ps2Mode = false;
    bool quietReleaseExecution = false;
    bool stableBranchBoundary = false;
    bool pendingDeviceInterrupt = false;
    bool pendingHardwareIRQ = false;
    std::uint64_t counterDeadline = std::numeric_limits<std::uint64_t>::max();
};

template<class Registers, class ReadWords, class EventTest>
bool TrySkip(Registers& regs, const Policy& policy, ReadWords&& readWords,
             EventTest&& eventTest, std::uint64_t& skippedPairs)
{
#if !defined(NW_NOJIT_IOP_IDLE_SKIP) || !NW_NOJIT_IOP_IDLE_SKIP
    (void)regs; (void)policy; (void)readWords; (void)eventTest; (void)skippedPairs;
    return false;
#else
    if (!policy.enabled || !policy.ps2Mode || !policy.quietReleaseExecution ||
        !policy.stableBranchBoundary || policy.pendingDeviceInterrupt ||
        policy.pendingHardwareIRQ)
        return false;
    if ((regs.pc & 3) || regs.pc > 0x1ffff8u || regs.pc == 0 ||
        regs.pc == 0x890 || regs.pc == 0x1630 || regs.code != 0 ||
        regs.iopCycleEE < 16 || regs.iopNextEventCycle <= regs.cycle)
        return false;
    std::uint32_t branch = 0, delay = 0;
    if (!readWords(regs.pc, branch, delay) || delay != 0)
        return false;
    const bool selfBEQ = branch == 0x1000ffffu;
    const bool selfJ = branch == (0x08000000u | (regs.pc >> 2));
    if (!selfBEQ && !selfJ)
        return false;
    const std::uint64_t deadline = std::min(regs.iopNextEventCycle, policy.counterDeadline);
    if (deadline <= regs.cycle) return false;
    const std::uint64_t byBudget = static_cast<std::uint32_t>(regs.iopCycleEE) / 16;
    const std::uint64_t byEvent = (deadline - regs.cycle) / 2;
    const std::uint64_t pairs = std::min({byBudget, byEvent, std::uint64_t(4096)});
    if (pairs == 0)
        return false;
    regs.cycle += pairs * 2;
    regs.iopCycleEE -= static_cast<std::int32_t>((pairs - 1) * 16);
    eventTest();
    regs.iopCycleEE -= 16;
    skippedPairs += pairs;
    return true;
#endif
}
}
