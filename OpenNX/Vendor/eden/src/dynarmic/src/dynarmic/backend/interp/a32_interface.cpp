// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <memory>
#include <mutex>

#include <boost/icl/interval_set.hpp>

#include "common/assert.h"
#include "dynarmic/backend/a32_runner.h"
#include "dynarmic/backend/interp/a32_bridge.h"
#include "dynarmic/backend/interp/engine.h"
#include "dynarmic/common/atomic.h"
#include "dynarmic/frontend/A32/a32_location_descriptor.h"

namespace Dynarmic::Backend::Interp {

namespace {

A64::UserConfig EngineConfig(const A32::UserConfig& a32, A32Bridge& bridge) {
    A64::UserConfig conf{};
    conf.callbacks = &bridge;
    conf.global_monitor = a32.global_monitor;
    conf.processor_id = a32.processor_id;
    conf.optimizations = a32.optimizations;
    conf.unsafe_optimizations = a32.unsafe_optimizations;
    if (a32.page_table) {
        conf.page_table = reinterpret_cast<void**>(a32.page_table->data());
        conf.page_table_address_space_bits = 32;
        conf.page_table_pointer_mask = a32.page_table_pointer_mask;
        conf.page_table_log2_stride = a32.page_table_log2_stride;
        conf.page_table_marked_bit = a32.page_table_marked_bit;
        conf.page_table_sign_extension = a32.page_table_sign_extension;
        conf.silently_mirror_page_table = false;
        conf.absolute_offset_page_table = a32.absolute_offset_page_table;
        conf.detect_misaligned_access_via_page_table = a32.detect_misaligned_access_via_page_table;
        conf.only_detect_misalignment_via_page_table_on_page_boundary = a32.only_detect_misalignment_via_page_table_on_page_boundary;
        conf.page_table_exclusive_access = true;
    }
    conf.hook_isb = a32.hook_isb;
    conf.wall_clock_cntpct = a32.wall_clock_cntpct;
    conf.check_halt_on_memory_access = a32.check_halt_on_memory_access;
    conf.enable_cycle_counting = a32.enable_cycle_counting;
    conf.sleep_in_counter_polls = a32.sleep_in_counter_polls;
    conf.sample_guest_blocks = a32.sample_guest_blocks;
    conf.fused_pairs = a32.fused_pairs;
    conf.paced_counter_sleeps = a32.paced_counter_sleeps;
    conf.timed_wait_stores = a32.timed_wait_stores;
    conf.wait_turns_chained = a32.wait_turns_chained;
    conf.wait_snapshots_exact = a32.wait_snapshots_exact;
    conf.watched_reads_direct = a32.watched_reads_direct;
    conf.code_cache_size = a32.code_cache_size;
    conf.use_interpreter = true;
    conf.share_interpreter_code_cache = false;
    return conf;
}

constexpr u32 fpscr_mode_mask = A32::LocationDescriptor::FPSCR_MODE_MASK;
constexpr u32 fpscr_status_mask = 0x0800'009F;

class A32InterpreterRunner final : public A32Runner {
public:
    explicit A32InterpreterRunner(const A32::UserConfig& conf_)
            : a32_conf{conf_}
            , bridge{a32_conf.callbacks}
            , engine{std::make_unique<Engine>(EngineConfig(a32_conf, bridge), &a32_conf)}
            , halt_reason{engine->GetState().halt_word} {
        bridge.Attach(&engine->GetState());
    }

    const std::uint64_t* ExecutedInstructions() const override {
        return &engine->GetState().executed_instructions;
    }

    HaltReason Run() override {
        PerformRequestedCacheInvalidation(static_cast<HaltReason>(Atomic::Load(&halt_reason)));
        bridge.Reload();
        const HaltReason hr = engine->Run(&halt_reason);
        bridge.Publish();
        PerformRequestedCacheInvalidation(hr);
        return hr;
    }

    HaltReason Step() override {
        PerformRequestedCacheInvalidation(static_cast<HaltReason>(Atomic::Load(&halt_reason)));
        bridge.Reload();
        const HaltReason hr = engine->Step(&halt_reason);
        bridge.Publish();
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
        invalid_cache_ranges.add(boost::icl::discrete_interval<u64>::closed(start_address, u64{start_address} + length - 1));
        HaltExecution(HaltReason::CacheInvalidation);
    }

    void Reset() override {
        State& s = engine->GetState();
        s.reg = {};
        s.pc = 0;
        s.cpsr_nzcv = 0;
        s.cpsr_q = 0;
        s.cpsr_ge = 0;
        s.cpsr_jaifm = 0;
        s.vec = {};
        s.exclusive_state = 0;
        s.fpsr = 0;
        s.fpsr_nzcv = 0;
        s.fpcr = 0;
        bridge.regs = {};
    }

    void HaltExecution(HaltReason hr) override {
        RequestHalt(&engine->GetState(), static_cast<u32>(hr));
    }

    void ClearHalt(HaltReason hr) override {
        Atomic::And(&halt_reason, ~static_cast<u32>(hr));
    }

    std::array<std::uint32_t, 16>& Regs() override { return bridge.regs; }
    const std::array<std::uint32_t, 16>& Regs() const override { return bridge.regs; }

    std::array<std::uint32_t, 64>& ExtRegs() override {
        return *reinterpret_cast<std::array<std::uint32_t, 64>*>(engine->GetState().vec.data());
    }
    const std::array<std::uint32_t, 64>& ExtRegs() const override {
        return *reinterpret_cast<const std::array<std::uint32_t, 64>*>(engine->GetState().vec.data());
    }

    std::uint32_t Cpsr() const override {
        const State& s = engine->GetState();
        const u32 upper = static_cast<u32>(s.pc >> 32);
        u32 cpsr = s.cpsr_nzcv | s.cpsr_q | s.cpsr_jaifm;
        cpsr |= (s.cpsr_ge & 0x8000'0000) ? 1u << 19 : 0;
        cpsr |= (s.cpsr_ge & 0x0080'0000) ? 1u << 18 : 0;
        cpsr |= (s.cpsr_ge & 0x0000'8000) ? 1u << 17 : 0;
        cpsr |= (s.cpsr_ge & 0x0000'0080) ? 1u << 16 : 0;
        cpsr |= (upper & 2) ? 1u << 9 : 0;
        cpsr |= (upper & 1) ? 1u << 5 : 0;
        cpsr |= upper & 0b11111100'00000000;
        cpsr |= (upper & 0b00000011'00000000) << 17;
        return cpsr;
    }

    void SetCpsr(std::uint32_t cpsr) override {
        State& s = engine->GetState();
        s.cpsr_nzcv = cpsr & 0xF000'0000;
        s.cpsr_q = cpsr & (1u << 27);
        s.cpsr_ge = 0;
        s.cpsr_ge |= (cpsr & (1u << 19)) ? 0xFF00'0000 : 0;
        s.cpsr_ge |= (cpsr & (1u << 18)) ? 0x00FF'0000 : 0;
        s.cpsr_ge |= (cpsr & (1u << 17)) ? 0x0000'FF00 : 0;
        s.cpsr_ge |= (cpsr & (1u << 16)) ? 0x0000'00FF : 0;
        s.cpsr_jaifm = cpsr & 0x0100'01DF;
        u32 upper = static_cast<u32>(s.pc >> 32) & 0xFFFF'0000;
        upper |= (cpsr & (1u << 9)) ? 2 : 0;
        upper |= (cpsr & (1u << 5)) ? 1 : 0;
        upper |= cpsr & 0b11111100'00000000;
        upper |= (cpsr >> 17) & 0b00000011'00000000;
        s.pc = (s.pc & 0xFFFF'FFFF) | (u64{upper} << 32);
    }

    std::uint32_t Fpscr() const override {
        const State& s = engine->GetState();
        return (static_cast<u32>(s.pc >> 32) & 0xFFFF'0000) | (s.fpsr & fpscr_status_mask) | s.fpsr_nzcv;
    }

    void SetFpscr(std::uint32_t fpscr) override {
        State& s = engine->GetState();
        const u32 upper = (static_cast<u32>(s.pc >> 32) & 0x0000'FFFF) | (fpscr & fpscr_mode_mask);
        s.pc = (s.pc & 0xFFFF'FFFF) | (u64{upper} << 32);
        s.fpcr = fpscr & fpscr_mode_mask;
        s.fpsr = fpscr & fpscr_status_mask;
        s.fpsr_nzcv = fpscr & 0xF000'0000;
    }

    void ClearExclusiveState() override {
        engine->GetState().exclusive_state = 0;
    }

    std::string Disassemble() const override {
        return {};
    }

private:
    void PerformRequestedCacheInvalidation(HaltReason hr) {
        if (!Has(hr, HaltReason::CacheInvalidation)) {
            return;
        }
        std::unique_lock lock{invalidation_mutex};
        ClearHalt(HaltReason::CacheInvalidation);
        if (invalidate_entire_cache) {
            engine->ClearCache();
            invalidate_entire_cache = false;
            invalid_cache_ranges.clear();
            return;
        }
        if (!invalid_cache_ranges.empty()) {
            engine->InvalidateCacheRanges(invalid_cache_ranges);
            invalid_cache_ranges.clear();
        }
    }

    const A32::UserConfig a32_conf;
    A32Bridge bridge;
    std::unique_ptr<Engine> engine;
    volatile u32& halt_reason;
    std::mutex invalidation_mutex;
    boost::icl::interval_set<u64> invalid_cache_ranges;
    bool invalidate_entire_cache = false;
};

}

}

namespace Dynarmic::Backend {

std::unique_ptr<A32Runner> MakeA32InterpreterRunner(const A32::UserConfig& conf) {
    return std::make_unique<Interp::A32InterpreterRunner>(conf);
}

}
