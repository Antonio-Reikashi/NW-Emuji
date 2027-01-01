// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "dynarmic/interface/guest_runs.h"
#include "dynarmic/interface/halt_reason.h"

namespace Dynarmic::Backend {

template<typename Base, typename Address>
class WaitingRunner : public Base {
public:
    WaitingRunner(std::unique_ptr<Base> recompiler_, std::unique_ptr<GuestRuns> runs_)
            : recompiler{std::move(recompiler_)}, runs{std::move(runs_)}, active{recompiler.get()} {
        runs->runner = recompiler.get();
        runs->look = [](void* runner) { static_cast<Base*>(runner)->HaltExecution(look_halt); };
    }

    GuestRuns* Runs() { return runs.get(); }

    void SleepWith(std::unique_ptr<Base> sleeper_) { sleeper = std::move(sleeper_); }

    HaltReason Run() override {
        while (true) {
            __atomic_store_n(&runs->running, true, __ATOMIC_RELAXED);
            HaltReason hr = recompiler->Run();
            __atomic_store_n(&runs->running, false, __ATOMIC_RELAXED);
            const bool look = Has(hr, look_halt);
            hr = Collect(hr);
            if (!!hr) {
                return hr;
            }
            if (look) {
                Move(*recompiler, *sleeper);
                const bool clock_wait = runs->clock_wait;
                const std::uint64_t begin = HostTicks();
                hr = Collect(sleeper->Run());
                if (clock_wait) {
                    runs->clock.Tried(begin);
                    runs->clock_wait = false;
                }
                Move(*sleeper, *recompiler);
                if (!!hr) {
                    return hr;
                }
            }
        }
    }

    HaltReason Step() override { return Collect(recompiler->Step()); }

    void ClearCache() override {
        recompiler->ClearCache();
        sleeper->ClearCache();
    }

    void InvalidateCacheRange(Address start_address, std::size_t length) override {
        recompiler->InvalidateCacheRange(start_address, length);
        sleeper->InvalidateCacheRange(start_address, length);
    }

    void Reset() override { active->Reset(); }

    void HaltExecution(HaltReason hr) override {
        __atomic_fetch_or(&asked, static_cast<std::uint32_t>(hr), __ATOMIC_SEQ_CST);
        recompiler->HaltExecution(asked_halt);
        sleeper->HaltExecution(asked_halt);
    }

    void ClearHalt(HaltReason hr) override {
        __atomic_fetch_and(&asked, ~static_cast<std::uint32_t>(hr), __ATOMIC_SEQ_CST);
    }

    void ClearExclusiveState() override { active->ClearExclusiveState(); }
    std::string Disassemble() const override { return recompiler->Disassemble(); }

protected:
    virtual void Copy(const Base& from, Base& to) const = 0;

    std::unique_ptr<Base> recompiler;
    std::unique_ptr<GuestRuns> runs;
    std::unique_ptr<Base> sleeper;
    Base* active;

private:
    static constexpr HaltReason look_halt = static_cast<HaltReason>(0x00200000);
    static constexpr HaltReason asked_halt = static_cast<HaltReason>(0x00010000);

    HaltReason Collect(HaltReason hr) {
        return (hr & ~(look_halt | asked_halt)) | static_cast<HaltReason>(__atomic_exchange_n(&asked, 0u, __ATOMIC_SEQ_CST));
    }

    void Move(const Base& from, Base& to) {
        Copy(from, to);
        to.ClearExclusiveState();
        active = &to;
    }

    std::uint32_t asked = 0;
};

}
