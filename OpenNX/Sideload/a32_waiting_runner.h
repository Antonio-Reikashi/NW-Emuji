// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <optional>

#include "dynarmic/backend/a32_runner.h"
#include "dynarmic/backend/waiting_runner.h"
#include "dynarmic/interface/A32/config.h"

namespace Dynarmic::Backend {

class A32WaitingRunner final : public WaitingRunner<A32Runner, std::uint32_t> {
public:
    using WaitingRunner::WaitingRunner;

    std::array<std::uint32_t, 16>& Regs() override { return active->Regs(); }
    const std::array<std::uint32_t, 16>& Regs() const override { return std::as_const(*active).Regs(); }
    std::array<std::uint32_t, 64>& ExtRegs() override { return active->ExtRegs(); }
    const std::array<std::uint32_t, 64>& ExtRegs() const override { return std::as_const(*active).ExtRegs(); }
    std::uint32_t Cpsr() const override { return active->Cpsr(); }
    void SetCpsr(std::uint32_t value) override { active->SetCpsr(value); }
    std::uint32_t Fpscr() const override { return active->Fpscr(); }
    void SetFpscr(std::uint32_t value) override { active->SetFpscr(value); }

private:
    void Copy(const A32Runner& from, A32Runner& to) const override {
        to.Regs() = from.Regs();
        to.ExtRegs() = from.ExtRegs();
        to.SetCpsr(from.Cpsr());
        to.SetFpscr(from.Fpscr());
    }
};

inline std::unique_ptr<A32Runner> MakeA32SleepingRunner(A32::UserConfig recompiled, A32::UserConfig conf) {
    if (!conf.sleep_in_counter_polls || conf.enable_cycle_counting || !conf.page_table) {
        return MakeA32JitRunner(recompiled);
    }
    auto runs = std::make_unique<GuestRuns>();
    runs->callbacks = conf.callbacks;
    recompiled.guest_runs = runs.get();
    auto runner = std::make_unique<A32WaitingRunner>(MakeA32JitRunner(recompiled), std::move(runs));
    conf.guest_runs = runner->Runs();
    conf.fastmem_pointer = std::nullopt;
    conf.fastmem_exclusive_access = false;
    runner->SleepWith(MakeA32InterpreterRunner(conf));
    return runner;
}

}
