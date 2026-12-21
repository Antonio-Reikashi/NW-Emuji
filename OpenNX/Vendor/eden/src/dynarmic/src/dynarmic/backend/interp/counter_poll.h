// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>

#include "common/common_types.h"

namespace Dynarmic::Backend::Interp {

struct State;

inline constexpr s64 max_paced_sleep_ns = 2'000'000;

class WaitEnds {
public:
    void Ended(u64 place, s64 now);
    s64 Allowed(s64 now, s64 ns, s64 parts = 1) const;
    bool Ahead(u64 place, s64 now) const;
    void Slept(s64 asked, s64 slept);
    s64 AwakeBefore() const { return awake_before_ns; }

private:
    struct Place {
        u64 place = 0;
        s64 last_end = 0;
        s64 period = 0;
        u32 regular = 0;
    };
    std::array<Place, 4> places{};

    static constexpr s64 min_awake_before_ns = 200'000;
    static constexpr s64 max_awake_before_ns = 1'000'000;
    static constexpr s64 lateness_step_ns = 50'000;
    s64 awake_before_ns = min_awake_before_ns;
    std::array<u32, max_awake_before_ns / lateness_step_ns + 1> lateness{};
    u32 sleeps = 0;
};

struct CounterPoll {
    u64 counts = 0;
    u64 registers = 0;
    u64 value = 0;
    u32 reads = 0;
    s64 slept_ns = 0;
    s64 last_ns = 0;
    u64 link = 0;
    WaitEnds ends;
    s64 begin_ns = 0;
    bool enabled = false;
    bool paced = false;
    volatile u32 asleep = 0;
};

bool SleepInCounterPoll(State* s, u64 value);

bool InPacedWait(const State* s);

template<typename F>
u64 ReadCounter(State* s, CounterPoll& poll, F&& read) {
    u64 value = read();
    if (poll.enabled && SleepInCounterPoll(s, value)) {
        value = read();
        poll.value = value;
    }
    return value;
}

u64 PreservedRegisters(const State* s, u64 last_value);

void SleepUntilHalt(State* s, s64 ns);

void RequestHalt(State* s, u32 bits);

}
