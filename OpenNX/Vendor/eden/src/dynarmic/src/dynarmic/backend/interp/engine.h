// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <memory>
#include <optional>
#include <vector>

#include <boost/icl/interval_set.hpp>

#include "common/container/unordered_map.h"
#include "dynarmic/backend/interp/code_cache.h"
#include "dynarmic/backend/interp/interp.h"
#include "dynarmic/backend/interp/block_sampler.h"
#include "dynarmic/backend/interp/copy_loop.h"
#include "dynarmic/backend/interp/loop_wait.h"
#include "dynarmic/backend/interp/lower.h"
#include "dynarmic/ir/basic_block.h"

namespace Dynarmic::Backend::Interp {

struct EngineStats {
    u64 blocks_compiled = 0;
    u64 ir_instructions = 0;
    u64 records = 0;
    u64 register_accesses = 0;
    u64 register_accesses_elided = 0;
    u64 dispatcher_entries = 0;
    u64 cache_clears = 0;
    u64 branches_fused = 0;
    u64 memory_pairs_fused = 0;
    u64 blocks_chained = 0;
};

struct FusedChoices {
    std::array<Handler, 6> fn{};
    std::array<u32, 6> covers{};
    std::size_t size = 0;
};

class Engine {
public:
    explicit Engine(const A64::UserConfig& conf, const A32::UserConfig* a32 = nullptr);
    ~Engine();

    HaltReason Run(volatile u32* halt_reason);
    HaltReason Step(volatile u32* halt_reason);

    void ClearCache();
    void ResetRSB();
    void InvalidateCacheRanges(const boost::icl::interval_set<u64>& ranges);

    Block* Find(u64 location) const;
    Block* ResolveLink(LinkData* link);

    const A32::UserConfig* A32Config() const { return a32_conf; }
    State& GetState() { return *state; }
    const State& GetState() const { return *state; }

    EngineStats stats{};

    static constexpr std::size_t max_temps = 4096;

private:
    HaltReason Execute(volatile u32* halt_reason, bool single_step);
    Block* GetOrCompile(IR::LocationDescriptor location);
    Block* Compile(IR::LocationDescriptor location);
    std::size_t Build(IR::Block& ir, Off constants_base);
    void Translate(IR::Block& block, IR::LocationDescriptor location);
    u64 GuestPC(IR::LocationDescriptor location) const;
    std::optional<CopyLoop> CopyLoopAt(u64 pc) const;
    std::optional<FloatLoop> FloatLoopAt(u64 pc) const;
    u64 ExitValue(IR::LocationDescriptor location) const;
    bool UpperChanges(IR::LocationDescriptor next) const;
    bool SingleStepping(IR::LocationDescriptor location) const;
    void LowerTerminal(const IR::Term::Terminal& term, bool single_step);
    void LowerLeafTerminal(const IR::Term::LeafTerminal& term, bool single_step);
    void ForgetBlocks();
    void ForgetInvalidBlocks();

    const A64::UserConfig conf;
    const A32::UserConfig* const a32_conf;
    std::shared_ptr<CodeCache> cache;
    u8* const frame;
    State* state;
    std::optional<LoopWait> loop_wait;
    std::optional<BlockSampler> sampler;
    CodeCache::Participant participant;
    bool invalidated_since_run = false;
    CodeCache::ConstantChunk chunk;
    CodeCache::Prepared prepared;
    std::vector<std::size_t> link_offsets;
    std::vector<std::size_t> record_bytes;
    std::vector<std::size_t> record_starts;
    std::vector<FusedChoices> fused_choices;
    IR::Block ir_block;
    static constexpr std::size_t max_chained = 3;
    std::array<std::unique_ptr<IR::Block>, max_chained + 1> chain_blocks;
    std::vector<std::pair<u64, u64>> build_ranges;
    IR::LocationDescriptor lowering_location{0};
    LowerContext lower;
    std::array<LowerFn, IR::OpcodeCount> lower_table{};

    std::unique_ptr<FastEntry[]> fast_cache;
};

}
