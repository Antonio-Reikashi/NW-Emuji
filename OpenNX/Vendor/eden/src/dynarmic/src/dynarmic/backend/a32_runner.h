// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "dynarmic/interface/A32/config.h"
#include "dynarmic/interface/halt_reason.h"

namespace Dynarmic::Backend {

class A32Runner {
public:
    virtual ~A32Runner() = default;

    virtual const std::uint64_t* ExecutedInstructions() const { return nullptr; }
    virtual HaltReason Run() = 0;
    virtual HaltReason Step() = 0;
    virtual void ClearCache() = 0;
    virtual void InvalidateCacheRange(std::uint32_t start_address, std::size_t length) = 0;
    virtual void Reset() = 0;
    virtual void HaltExecution(HaltReason hr) = 0;
    virtual void ClearHalt(HaltReason hr) = 0;

    virtual std::array<std::uint32_t, 16>& Regs() = 0;
    virtual const std::array<std::uint32_t, 16>& Regs() const = 0;
    virtual std::array<std::uint32_t, 64>& ExtRegs() = 0;
    virtual const std::array<std::uint32_t, 64>& ExtRegs() const = 0;
    virtual std::uint32_t Cpsr() const = 0;
    virtual void SetCpsr(std::uint32_t value) = 0;
    virtual std::uint32_t Fpscr() const = 0;
    virtual void SetFpscr(std::uint32_t value) = 0;
    virtual void ClearExclusiveState() = 0;
    virtual std::string Disassemble() const = 0;
};

#ifdef DYNARMIC_A32_CODE_EMITTER
std::unique_ptr<A32Runner> MakeA32JitRunner(const A32::UserConfig& conf);
#endif
std::unique_ptr<A32Runner> MakeA32InterpreterRunner(const A32::UserConfig& conf);

bool InterpreterOverride();

}
