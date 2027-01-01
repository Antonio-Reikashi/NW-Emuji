// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dynarmic/backend/interp/counter_poll.h"

#include <algorithm>
#include <chrono>
#include <numeric>
#include <thread>

#ifdef __APPLE__
#    include <os/os_sync_wait_on_address.h>
#endif

#include "dynarmic/backend/interp/interp.h"
#include "dynarmic/common/atomic.h"

namespace Dynarmic::Backend::Interp {

namespace {

constexpr u64 max_instructions_between_reads = 512;
constexpr s64 first_sleep_after_ns = 64'000;
constexpr s64 wait_fraction = 8;
constexpr s64 max_sleep_ns = 50'000;
constexpr s64 min_sleep_ns = 8'000;
constexpr s64 min_paced_wait_ns = 1'000'000;
constexpr s64 max_pace_ns = 100'000'000;
constexpr s64 same_pace_ns = 200'000;
constexpr u32 regular_after = 3;
constexpr s64 awake_after_ns = 300'000;
constexpr u32 sleeps_per_estimate = 1024;

s64 HostTimeNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}

void WaitEnds::Ended(u64 place, s64 now) {
    auto it = std::find_if(places.begin(), places.end(), [&](const Place& p) { return p.place == place; });
    if (it == places.end()) {
        it = std::min_element(places.begin(), places.end(), [](const Place& a, const Place& b) { return a.last_end < b.last_end; });
        *it = Place{.place = place, .last_end = now};
        return;
    }
    const s64 gap = now - it->last_end;
    const s64 change = gap - it->period;
    it->regular = change > -same_pace_ns && change < same_pace_ns ? it->regular + 1 : 0;
    it->period = it->regular != 0 ? it->period + change / 4 : gap;
    it->last_end = now;
}

void WaitEnds::Slept(s64 asked, s64 slept) {
    const s64 late = std::clamp<s64>(slept - asked, 0, max_awake_before_ns);
    lateness[static_cast<std::size_t>(late / lateness_step_ns)]++;
    if (++sleeps < sleeps_per_estimate) {
        return;
    }
    sleeps = 0;
    const u32 total = std::accumulate(lateness.begin(), lateness.end(), u32{0});
    u32 later = 0;
    std::size_t step = lateness.size();
    while (step > 0 && (later + lateness[step - 1]) * 100 <= total) {
        later += lateness[--step];
    }
    awake_before_ns = std::clamp(static_cast<s64>(step) * lateness_step_ns, min_awake_before_ns, max_awake_before_ns);
    for (u32& n : lateness) {
        n /= 2;
    }
}

s64 WaitEnds::Allowed(s64 now, s64 ns, s64 parts) const {
    for (const Place& p : places) {
        if (p.regular < regular_after || p.period > max_pace_ns) {
            continue;
        }
        s64 expected = p.last_end + p.period;
        if (now > expected + awake_after_ns) {
            expected += p.period;
        }
        const s64 clear = expected - awake_before_ns - now;
        if (now > expected + awake_after_ns) {
            continue;
        }
        ns = std::min(ns, clear / parts);
    }
    return ns < min_sleep_ns ? 0 : ns;
}

bool WaitEnds::Ahead(u64 place, s64 now) const {
    return std::any_of(places.begin(), places.end(), [&](const Place& p) {
        return p.place == place && p.regular >= regular_after && p.period <= max_pace_ns && now <= p.last_end + p.period + awake_after_ns;
    });
}

u64 PreservedRegisters(const State* s, u64 last_value) {
    const std::size_t first = s->a32 ? 4 : 19;
    const std::size_t last = s->a32 ? 14 : 30;
    u64 digest = s->sp;
    for (std::size_t i = first; i <= last; i++) {
        const u64 reg = s->reg[i] == last_value ? 0 : s->reg[i];
        digest = (digest ^ reg) * 0x9E37'79B9'7F4A'7C15;
        digest ^= digest >> 32;
    }
    return digest | 1;
}

void SleepUntilHalt(State* s, s64 ns) {
    __atomic_store_n(&s->poll.asleep, 1, __ATOMIC_SEQ_CST);
    if (Atomic::Load(&s->halt_word) == 0) {
        const s64 begin = HostTimeNs();
#ifdef __APPLE__
        os_sync_wait_on_address_with_timeout(const_cast<u32*>(&s->halt_word), 0, sizeof(u32), OS_SYNC_WAIT_ON_ADDRESS_NONE,
                                             OS_CLOCK_MACH_ABSOLUTE_TIME, static_cast<u64>(ns));
#else
        std::this_thread::sleep_for(std::chrono::nanoseconds{ns});
#endif
        const s64 slept = HostTimeNs() - begin;
        __atomic_store_n(&s->poll.slept_ns, s->poll.slept_ns + slept, __ATOMIC_RELAXED);
        s->poll.ends.Slept(ns, slept);
        s->cb->CounterPollSlept(static_cast<u64>(slept), static_cast<u64>(s->poll.ends.AwakeBefore()));
    }
    __atomic_store_n(&s->poll.asleep, 0, __ATOMIC_RELAXED);
}

bool InPacedWait(const State* s) {
    return s->poll.paced && s->poll.begin_ns != 0 && s->poll.ends.Ahead(s->poll.link, s->poll.last_ns);
}

bool SleepInCounterPoll(State* s, u64 value) {
    CounterPoll& poll = s->poll;
    const u64 counts = s->executed_instructions;
    const u64 since_last = counts - poll.counts;
    const u64 last_value = poll.value;
    poll.counts = counts;
    poll.reads++;
    poll.value = value;
    const auto wait_ended = [&] {
        if (poll.begin_ns != 0 && poll.last_ns - poll.begin_ns > min_paced_wait_ns) {
            poll.ends.Ended(poll.link, poll.last_ns);
        }
        poll.begin_ns = 0;
    };
    if (since_last > max_instructions_between_reads) {
        wait_ended();
        poll.registers = 0;
        return false;
    }
    const u64 registers = PreservedRegisters(s, last_value);
    if (registers != poll.registers) {
        wait_ended();
        poll.registers = registers;
        return false;
    }
    const s64 now = HostTimeNs();
    if (poll.begin_ns == 0) {
        poll.begin_ns = now;
        poll.last_ns = now;
        poll.link = s->reg[s->a32 ? 14 : 30];
        return false;
    }
    poll.last_ns = now;
    const s64 waited = now - poll.begin_ns;
    if (waited < first_sleep_after_ns) {
        return false;
    }
    const bool paced = InPacedWait(s);
    const s64 ns = poll.ends.Allowed(now, paced ? max_paced_sleep_ns : std::min(waited / wait_fraction, max_sleep_ns), paced ? 2 : 1);
    if (ns == 0) {
        return false;
    }
    SleepUntilHalt(s, ns);
    poll.last_ns = HostTimeNs();
    return true;
}

void RequestHalt(State* s, u32 bits) {
    Atomic::Or(&s->halt_word, bits);
#ifdef __APPLE__
    if (__atomic_load_n(&s->poll.asleep, __ATOMIC_SEQ_CST) != 0) {
        os_sync_wake_by_address_any(const_cast<u32*>(&s->halt_word), sizeof(u32), OS_SYNC_WAKE_BY_ADDRESS_NONE);
    }
#endif
}

}
