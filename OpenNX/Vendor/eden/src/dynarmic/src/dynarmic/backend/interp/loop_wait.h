// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstddef>

#include "common/common_types.h"

namespace Dynarmic::Backend::Interp {

struct State;

class WrittenWords {
public:
    void Note(State& s, u64 address, std::size_t bytes, bool exclusive);
    void Clear() {
        count = 0;
        overflow = false;
    }
    void ForgetLocks() { lock_count = 0; }
    bool Overflow() const { return overflow; }
    bool Restored(State& s, u64 lowest_sp, u64 sp) const;
    bool LocksFree(State& s) const;
    std::size_t Changed(State& s, u64 lowest_sp, u64 sp, std::size_t limit) const;

private:
    struct Word {
        u64 address;
        u64 before;
    };
    struct Lock {
        u64 address;
        u64 bytes;
    };
    std::array<Word, 96> words;
    std::array<Lock, 16> locks;
    std::size_t count = 0;
    std::size_t lock_count = 0;
    bool overflow = false;
};

class LoopWait {
public:
    explicit LoopWait(State& s);
    ~LoopWait();

    LoopWait(const LoopWait&) = delete;
    LoopWait& operator=(const LoopWait&) = delete;

    s64 Step();

    bool Looking() const { return looking; }
    void Stop();

private:
    static constexpr u32 max_loop_steps = 512;

    struct Snapshot {
        u64 pc = 0;
        u64 sp = 0;
        u64 registers = 0;
        u64 preserved = 0;
        u32 counter_reads = 0;
    };
    struct ExactRegisters {
        u32 flags = 0;
        u32 exclusive = 0;
        std::array<u64, 31> reg{};
        std::array<u64, 64> vec{};
        std::array<u64, 13> kept{};
    };
    Snapshot Take() const;
    void TakeExact();
    bool SameAsAnchor(bool timed) const;
    bool WorthLooking();
    bool AtRest() const;
    void SetAnchor(u32 limit);
    void Watch(bool on);
    void EndRuns();
    s64 Miss();
    bool IsKnown(u64 pc) const;


    State& state;
    void** const page_table;
    void** const empty_table;
    WrittenWords written;

    bool looking = false;
    bool repeating = false;
    bool watching = false;
    bool seeking = false;
    Snapshot anchor;
    ExactRegisters exact;
    u64 lowest_sp = 0;
    u32 steps = 0;
    u32 steps_limit = 0;
    u32 unwatched_turns = 0;
    s64 repeating_since = 0;
    bool skipping = false;
    u32 full_steps = 0;
    u64 full_lowest_sp = 0;
    u64 full_instructions = 0;
    u64 turn_start = 0;

    s64 next_look_ns = 0;
    u32 backoff = 0;
    u32 known_skip = 0;
    bool from_known = false;
    u64 known_sp = 0;
    std::array<u64, 1024> known{};
    std::array<u64, max_loop_steps> path;
};

}
