// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <optional>

#include "dynarmic/backend/a64_runner.h"
#include "dynarmic/backend/waiting_runner.h"

namespace Dynarmic::Backend {

class A64WaitingRunner final : public WaitingRunner<A64Runner, std::uint64_t> {
public:
    using WaitingRunner::WaitingRunner;

    std::uint64_t PC() const override { return active->PC(); }
    void SetPC(std::uint64_t value) override { active->SetPC(value); }
    std::uint64_t SP() const override { return active->SP(); }
    void SetSP(std::uint64_t value) override { active->SetSP(value); }
    std::array<std::uint64_t, 31>& Regs() override { return active->Regs(); }
    const std::array<std::uint64_t, 31>& Regs() const override { return std::as_const(*active).Regs(); }
    std::array<std::uint64_t, 64>& VecRegs() override { return active->VecRegs(); }
    const std::array<std::uint64_t, 64>& VecRegs() const override { return std::as_const(*active).VecRegs(); }
    std::uint32_t Fpcr() const override { return active->Fpcr(); }
    void SetFpcr(std::uint32_t value) override { active->SetFpcr(value); }
    std::uint32_t Fpsr() const override { return active->Fpsr(); }
    void SetFpsr(std::uint32_t value) override { active->SetFpsr(value); }
    std::uint32_t Pstate() const override { return active->Pstate(); }
    void SetPstate(std::uint32_t value) override { active->SetPstate(value); }
    bool IsExecuting() const override { return active->IsExecuting(); }

private:
    void Copy(const A64Runner& from, A64Runner& to) const override {
        to.SetPC(from.PC());
        to.SetSP(from.SP());
        to.Regs() = from.Regs();
        to.VecRegs() = from.VecRegs();
        to.SetFpcr(from.Fpcr());
        to.SetFpsr(from.Fpsr());
        to.SetPstate(from.Pstate());
    }
};

inline std::unique_ptr<A64Runner> MakeA64SleepingRunner(A64::UserConfig recompiled, A64::UserConfig conf) {
    if (!conf.sleep_in_counter_polls || conf.enable_cycle_counting || !conf.page_table) {
        return MakeA64JitRunner(recompiled);
    }
    auto runs = std::make_unique<GuestRuns>();
    runs->callbacks = conf.callbacks;
    recompiled.guest_runs = runs.get();
    auto runner = std::make_unique<A64WaitingRunner>(MakeA64JitRunner(recompiled), std::move(runs));
    conf.guest_runs = runner->Runs();
    conf.fastmem_pointer = std::nullopt;
    conf.fastmem_exclusive_access = false;
    runner->SleepWith(MakeA64InterpreterRunner(conf));
    return runner;
}

}
