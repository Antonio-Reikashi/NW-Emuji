// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dynarmic/backend/interp/loop_wait.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

#ifndef _WIN32
#    include <sys/mman.h>
#endif
#ifdef __APPLE__
#    include <pthread/qos.h>
#endif

#include "dynarmic/backend/interp/code_cache.h"
#include "dynarmic/backend/interp/interp.h"
#include "dynarmic/common/atomic.h"

namespace Dynarmic::Backend::Interp {

namespace {

constexpr s64 check_period_ns = 2'000'000;
constexpr s64 recently_ns = 100'000'000;
constexpr s64 slow_check_period_ns = 16'000'000;
constexpr s64 idle_check_period_ns = 50'000'000;
constexpr u64 busy_instructions = 50'000;
constexpr u32 first_loop_steps = 64;
constexpr u32 max_unwatched_turns = 7;
constexpr u32 max_backoff = 64;
constexpr u32 known_backoff = 4;
constexpr u64 known_stack_bytes = 4096;
constexpr u64 leaf_frame_bytes = 256;
constexpr s64 max_sleep_ns = 50'000;
constexpr s64 wait_fraction = 8;
constexpr s64 min_paced_wait_ns = 1'000'000;

s64 HostTimeNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

struct Watched {
    State* state;
    u64 counts = 0;
    s64 slept_ns = 0;
};

struct Watcher {
    std::mutex mutex;
    std::condition_variable engines_changed;
    std::vector<Watched> engines;
    bool started = false;

    void Run() {
#ifdef __APPLE__
        pthread_setname_np("GuestWaits");
        pthread_set_qos_class_self_np(QOS_CLASS_USER_INITIATED, 0);
#endif
        s64 last_busy = 0, last_sleep = 0, period = check_period_ns;
        while (true) {
            std::this_thread::sleep_for(std::chrono::nanoseconds{period});
            std::unique_lock lock{mutex};
            engines_changed.wait(lock, [this] { return !engines.empty(); });
            const s64 now = HostTimeNs();
            for (Watched& w : engines) {
                const u64 counts = __atomic_load_n(&w.state->executed_instructions, __ATOMIC_RELAXED);
                const u64 done = (counts - w.counts) & ((u64{1} << store_count_shift) - 1);
                w.counts = counts;
                if (done >= busy_instructions) {
                    last_busy = now;
                    Atomic::Or(&w.state->halt_word, look_request);
                }
                const s64 slept = __atomic_load_n(&w.state->poll.slept_ns, __ATOMIC_RELAXED);
                if (slept != w.slept_ns) {
                    w.slept_ns = slept;
                    last_sleep = now;
                }
            }
            period = now - last_sleep < recently_ns ? check_period_ns
                   : now - last_busy < recently_ns  ? slow_check_period_ns
                                                    : idle_check_period_ns;
        }
    }
};

Watcher& SharedWatcher() {
    static Watcher& watcher = *new Watcher;
    return watcher;
}

void** EmptyTable(const State& s) {
    if (s.page_table == nullptr) {
        return nullptr;
    }
#ifdef _WIN32
    return nullptr;
#else
    const std::size_t bytes = std::size_t{1} << (s.page_table_index_bits + s.page_table_log2_stride);
    static std::mutex mutex;
    static std::vector<std::pair<std::size_t, void**>> tables;
    std::lock_guard lock{mutex};
    for (const auto& [size, table] : tables) {
        if (size == bytes) {
            return table;
        }
    }
    void* const p = mmap(nullptr, bytes, PROT_READ, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE, -1, 0);
    void** const table = p == MAP_FAILED ? nullptr : static_cast<void**>(p);
    if (table) {
        tables.emplace_back(bytes, table);
    }
    return table;
#endif
}

constexpr u64 Mix(u64 digest, u64 value) {
    digest = (digest ^ value) * 0x9E37'79B9'7F4A'7C15;
    return digest ^ (digest >> 32);
}

u64 StackPointer(const State& s) {
    return s.a32 ? s.reg[13] : s.sp;
}

}

void WrittenWords::Note(State& s, u64 address, std::size_t bytes, bool exclusive) {
    for (u64 word = address & ~u64{7}; word < address + bytes; word += 8) {
        const auto end = words.begin() + count;
        if (std::find_if(words.begin(), end, [&](const Word& w) { return w.address == word; }) != end) {
            continue;
        }
        if (count == words.size()) {
            overflow = true;
            return;
        }
        words[count++] = Word{word, s.cb->MemoryRead(word, 8)};
    }
    if (exclusive) {
        const auto end = locks.begin() + lock_count;
        if (std::find_if(locks.begin(), end, [&](const Lock& l) { return l.address == address; }) == end) {
            if (lock_count == locks.size()) {
                overflow = true;
                return;
            }
            locks[lock_count++] = Lock{address, std::min<u64>(bytes, 8)};
        }
    }
}

bool WrittenWords::Restored(State& s, u64 lowest_sp, u64 sp) const {
    return std::all_of(words.begin(), words.begin() + count, [&](const Word& w) {
        return (w.address < sp && w.address >= lowest_sp - leaf_frame_bytes) || s.cb->MemoryRead(w.address, 8) == w.before;
    });
}

bool WrittenWords::LocksFree(State& s) const {
    return std::all_of(locks.begin(), locks.begin() + lock_count, [&](const Lock& l) { return s.cb->MemoryRead(l.address, l.bytes) == 0; });
}

LoopWait::LoopWait(State& s)
        : state{s}, page_table{s.page_table}, empty_table{EmptyTable(s)} {
    Watcher& watcher = SharedWatcher();
    std::lock_guard lock{watcher.mutex};
    watcher.engines.push_back(Watched{&state});
    if (!watcher.started) {
        watcher.started = true;
        std::thread{[&watcher] { watcher.Run(); }}.detach();
    }
    watcher.engines_changed.notify_one();
}

LoopWait::~LoopWait() {
    Watcher& watcher = SharedWatcher();
    std::lock_guard lock{watcher.mutex};
    std::erase_if(watcher.engines, [this](const Watched& w) { return w.state == &state; });
}

LoopWait::Snapshot LoopWait::Take() const {
    u64 digest = Mix(state.cpsr_nzcv, state.exclusive_state);
    for (const u64 reg : state.reg) {
        digest = Mix(digest, reg);
    }
    for (const u64 element : state.vec) {
        digest = Mix(digest, element);
    }
    return Snapshot{
        .pc = state.pc,
        .sp = StackPointer(state),
        .registers = digest,
        .preserved = PreservedRegisters(&state, state.poll.value),
        .counter_reads = state.poll.reads,
    };
}

bool LoopWait::IsKnown(u64 pc) const {
    return known[(pc >> 2) % known.size()] == pc;
}

bool LoopWait::AtRest() const {
    return state.exclusive_state == 0 && written.LocksFree(state);
}

bool LoopWait::WorthLooking() {
    if (page_table && !empty_table) {
        return false;
    }
    from_known = false;
    if (known_skip != 0) {
        known_skip--;
    } else if (known_sp - StackPointer(state) < known_stack_bytes && IsKnown(state.pc)) {
        from_known = true;
        return true;
    }
    return HostTimeNs() >= next_look_ns;
}

void LoopWait::Watch(bool on) {
    watching = on;
    state.page_table = on ? empty_table : page_table;
    state.written = on ? &written : nullptr;
}

void LoopWait::SetAnchor(u32 limit) {
    steps = 0;
    steps_limit = limit;
    if (watching) {
        written.Clear();
    }
    anchor = Take();
    lowest_sp = anchor.sp;
}

void LoopWait::Stop() {
    if (looking) {
        looking = false;
        Watch(false);
    }
}


s64 LoopWait::Miss() {
    Stop();
    if (repeating) {
        if (const s64 now = HostTimeNs(); now - repeating_since > min_paced_wait_ns) {
            state.poll.ends.Ended(anchor.sp, now);
        }
        return 0;
    }
    if (from_known) {
        known_skip = known_backoff;
    } else {
        backoff = std::min(std::max(backoff * 2, 1u), max_backoff);
        next_look_ns = HostTimeNs() + backoff * check_period_ns;
    }
    return 0;
}

s64 LoopWait::Step() {
    if (!looking) {
        if (!WorthLooking()) {
            return 0;
        }
        looking = true;
        repeating = false;
        seeking = false;
        unwatched_turns = 0;
        Watch(true);
        written.ForgetLocks();
        SetAnchor(first_loop_steps);
        return 0;
    }
    if (written.Overflow()) {
        return Miss();
    }
    path[steps++] = state.pc;
    lowest_sp = std::min(lowest_sp, StackPointer(state));
    if (state.pc == anchor.pc && StackPointer(state) == anchor.sp) {
        const Snapshot now = Take();
        const bool timed = now.counter_reads != anchor.counter_reads;
        if ((timed ? now.preserved == anchor.preserved : now.registers == anchor.registers) && written.Restored(state, lowest_sp, now.sp)) {
            const u32 turn = steps;
            if (!AtRest()) {
                seeking = true;
            } else {
                if (!repeating) {
                    repeating = true;
                    repeating_since = HostTimeNs();
                    for (u32 i = 0; i < turn; i++) {
                        known[(path[i] >> 2) % known.size()] = path[i];
                    }
                    known_sp = now.sp;
                    backoff = 0;
                }
                unwatched_turns = watching ? 0 : unwatched_turns + 1;
                Watch(unwatched_turns == max_unwatched_turns);
                SetAnchor(turn);
                const s64 time = HostTimeNs();
                const bool paced = timed && InPacedWait(&state);
                const s64 most = !timed ? max_sleep_ns : paced ? max_paced_sleep_ns : std::min((time - repeating_since) / wait_fraction, max_sleep_ns);
                return state.poll.ends.Allowed(time, most, paced ? 2 : 1);
            }
        }
    }
    if (seeking && AtRest()) {
        seeking = false;
        SetAnchor(steps_limit);
        return 0;
    }
    if (steps >= steps_limit) {
        if (repeating || steps_limit >= max_loop_steps) {
            return Miss();
        }
        SetAnchor(steps_limit * 2);
    }
    return 0;
}

}
