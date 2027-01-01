// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>

#include "dynarmic/interface/A64/config.h"
#include "dynarmic/interface/halt_reason.h"

namespace Dynarmic::Backend {

class A64Runner {
public:
    virtual ~A64Runner() = default;

    virtual HaltReason Run() = 0;
    virtual HaltReason Step() = 0;
    virtual void ClearCache() = 0;
    virtual void InvalidateCacheRange(std::uint64_t start_address, std::size_t length) = 0;
    virtual void Reset() = 0;
    virtual void HaltExecution(HaltReason hr) = 0;
    virtual void ClearHalt(HaltReason hr) = 0;

    virtual std::uint64_t PC() const = 0;
    virtual void SetPC(std::uint64_t value) = 0;
    virtual std::uint64_t SP() const = 0;
    virtual void SetSP(std::uint64_t value) = 0;
    virtual std::array<std::uint64_t, 31>& Regs() = 0;
    virtual const std::array<std::uint64_t, 31>& Regs() const = 0;
    virtual std::array<std::uint64_t, 64>& VecRegs() = 0;
    virtual const std::array<std::uint64_t, 64>& VecRegs() const = 0;
    virtual std::uint32_t Fpcr() const = 0;
    virtual void SetFpcr(std::uint32_t value) = 0;
    virtual std::uint32_t Fpsr() const = 0;
    virtual void SetFpsr(std::uint32_t value) = 0;
    virtual std::uint32_t Pstate() const = 0;
    virtual void SetPstate(std::uint32_t value) = 0;
    virtual void ClearExclusiveState() = 0;
    virtual bool IsExecuting() const = 0;
    virtual std::string Disassemble() const = 0;
    virtual const std::uint64_t* ExecutedInstructions() const { return nullptr; }
};

std::unique_ptr<A64Runner> MakeA64JitRunner(const A64::UserConfig& conf);
std::unique_ptr<A64Runner> MakeA64InterpreterRunner(const A64::UserConfig& conf);

void SetInterpreterOverride(bool enabled);
bool InterpreterOverride();

}
