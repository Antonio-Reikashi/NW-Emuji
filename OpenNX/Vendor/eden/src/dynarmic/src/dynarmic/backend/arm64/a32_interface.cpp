// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

/* This file is part of the dynarmic project.
 * Copyright (c) 2021 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#include <memory>
#include <mutex>

#include <boost/icl/interval_set.hpp>
#include "common/assert.h"
#include "common/common_types.h"

#include "dynarmic/backend/arm64/a32_address_space.h"
#include "dynarmic/backend/arm64/a32_core.h"
#include "dynarmic/backend/arm64/a32_jitstate.h"
#include "dynarmic/common/atomic.h"
#include "dynarmic/interface/A32/a32.h"

#include "dynarmic/backend/a32_runner.h"

namespace Dynarmic::A32 {

using namespace Backend::Arm64;

namespace {

struct Arm64Runner final : Backend::A32Runner {
    explicit Arm64Runner(const A32::UserConfig& conf)
            : conf(conf)
            , current_address_space(conf)
            , core(conf) {}

    HaltReason Run() override {
        PerformRequestedCacheInvalidation(static_cast<HaltReason>(Atomic::Load(&halt_reason)));
        HaltReason hr = core.Run(current_address_space, current_state, &halt_reason);
        PerformRequestedCacheInvalidation(hr);
        return hr;
    }

    HaltReason Step() override {
        PerformRequestedCacheInvalidation(static_cast<HaltReason>(Atomic::Load(&halt_reason)));
        HaltReason hr = core.Step(current_address_space, current_state, &halt_reason);
        PerformRequestedCacheInvalidation(hr);
        return hr;
    }

    void ClearCache() override {
        std::unique_lock lock{invalidation_mutex};
        invalidate_entire_cache = true;
        HaltExecution(HaltReason::CacheInvalidation);
    }

    void InvalidateCacheRange(std::uint32_t start_address, std::size_t length) override {
        std::unique_lock lock{invalidation_mutex};
        invalid_cache_ranges.add(boost::icl::discrete_interval<u32>::closed(start_address, static_cast<u32>(start_address + length - 1)));
        HaltExecution(HaltReason::CacheInvalidation);
    }

    void Reset() override {
        current_state = {};
    }

    void HaltExecution(HaltReason hr) override {
        Atomic::Or(&halt_reason, static_cast<u32>(hr));
        Atomic::Barrier();
    }

    void ClearHalt(HaltReason hr) override {
        Atomic::And(&halt_reason, ~static_cast<u32>(hr));
        Atomic::Barrier();
    }

    std::array<std::uint32_t, 16>& Regs() override {
        return current_state.regs;
    }

    const std::array<std::uint32_t, 16>& Regs() const override {
        return current_state.regs;
    }

    std::array<std::uint32_t, 64>& ExtRegs() override {
        return current_state.ext_regs;
    }

    const std::array<std::uint32_t, 64>& ExtRegs() const override {
        return current_state.ext_regs;
    }

    std::uint32_t Cpsr() const override {
        return current_state.Cpsr();
    }

    void SetCpsr(std::uint32_t value) override {
        current_state.SetCpsr(value);
    }

    std::uint32_t Fpscr() const override {
        return current_state.Fpscr();
    }

    void SetFpscr(std::uint32_t value) override {
        current_state.SetFpscr(value);
    }

    void ClearExclusiveState() override {
        current_state.exclusive_state = false;
    }

    std::string Disassemble() const override {
        return {};
    }

private:
    void PerformRequestedCacheInvalidation(HaltReason hr) {
        if (Has(hr, HaltReason::CacheInvalidation)) {
            std::unique_lock lock{invalidation_mutex};

            ClearHalt(HaltReason::CacheInvalidation);

            if (invalidate_entire_cache) {
                current_address_space.ClearCache();

                invalidate_entire_cache = false;
                invalid_cache_ranges.clear();
                return;
            }

            if (!invalid_cache_ranges.empty()) {
                current_address_space.InvalidateCacheRanges(invalid_cache_ranges);

                invalid_cache_ranges.clear();
                return;
            }
        }
    }

    A32::UserConfig conf;
    A32JitState current_state{};
    A32AddressSpace current_address_space;
    A32Core core;

    volatile u32 halt_reason = 0;

    std::mutex invalidation_mutex;
    boost::icl::interval_set<u32> invalid_cache_ranges;
    bool invalidate_entire_cache = false;
};

}  // namespace

}  // namespace Dynarmic::A32

namespace Dynarmic::Backend {

std::unique_ptr<A32Runner> MakeA32JitRunner(const A32::UserConfig& conf) {
    return std::make_unique<A32::Arm64Runner>(conf);
}

}  // namespace Dynarmic::Backend
