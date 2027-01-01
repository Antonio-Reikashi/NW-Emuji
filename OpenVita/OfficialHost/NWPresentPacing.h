// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <mutex>

namespace nwvita::official {
constexpr int64_t pacing_step_ns = 16'666'667;
constexpr int64_t pacing_fine_ns = 8'333'333;

inline int64_t pacing_wrap(int64_t value, int64_t period) {
    int64_t r = value % period;
    if (r > period / 2) r -= period;
    else if (r <= -period / 2) r += period;
    return r;
}

struct PacingCounters {
    std::atomic<uint64_t> shown{0}, even{0}, uneven{0}, late{0};
    std::array<std::atomic<uint64_t>, 8> holds{};
    void reset() {
        shown = even = uneven = late = 0;
        for (auto &h : holds) h = 0;
    }
};

class FlipSchedule {
public:
    static constexpr int64_t tick = 8'333'333;
    static constexpr int64_t margin = 3'000'000;
    static constexpr int64_t queue_max = 30'000'000;
    static constexpr int ticks_min = 2, ticks_start = 3, ticks_max = 4, window = 90;

    int64_t when(uint64_t flip, int64_t vblank_time, int64_t now) {
        const uint64_t step = flip - last_flip;
        last_flip = flip;
        steady = step == last_step ? std::min(steady + 1, 8) : steady > 4 ? steady - 4 : 0;
        if (steady < 4) last_step = step;
        if (!vblank_time || !engaged()) return 0;
        const int64_t due = vblank_time + ticks * tick - margin;
        return due > now + 500'000 && due - now <= queue_max ? due : 0;
    }

    bool engaged() const { return steady >= 4 && last_step >= 2 && last_step <= 6; }

    bool result(bool scheduled, int64_t due, int64_t actual) {
        if (last_step < 2) return false;
        bool late = false;
        ++seen;
        if (scheduled) {
            const int64_t delay = actual - due;
            if (delay > usual + tick / 2) { ++missed; late = true; }
            shortest = std::min(shortest, delay);
        } else ++unscheduled;
        if (seen < window) return late;
        if (shortest != INT64_MAX) usual = shortest;
        shortest = INT64_MAX;
        const bool tight = (missed + unscheduled) * 20 > seen;
        if (tight) { ticks = std::min(ticks + 1, ticks_max); clean = 0; }
        else if (missed + unscheduled == 0 && ++clean >= 20) { ticks = std::max(ticks - 1, ticks_min); clean = 0; }
        seen = missed = unscheduled = 0;
        return late;
    }

private:
    int ticks = ticks_start, seen = 0, missed = 0, unscheduled = 0, clean = 0;
    int steady = 0;
    uint64_t last_flip = 0, last_step = 0;
    int64_t usual = 2 * tick, shortest = INT64_MAX;
};

class PresentPacer {
public:
    uint32_t plan(uint64_t flip, int64_t vblank_time, int64_t now, bool eligible, int64_t &when) {
        when = 0;
        uint32_t id = ++serial;
        if (!id) id = ++serial;
        Entry &e = ring[id % ring.size()];
        e = Entry{};
        e.id = id; e.flip = flip; e.game = eligible;
        if (eligible) {
            when = schedule.when(flip, vblank_time, now);
            e.due = when;
        }
        return id;
    }

    void feedback(uint32_t id, int64_t actual, PacingCounters &out) {
        Entry &e = ring[id % ring.size()];
        if (e.id != id || e.seen || actual <= 0) return;
        e.seen = true;
        out.shown.fetch_add(1, std::memory_order_relaxed);
        if (!e.game) { previous_time = 0; return; }
        if (previous_time && actual > previous_time && e.flip > previous_flip && e.flip - previous_flip <= 6) {
            const int64_t hold = actual - previous_time;
            const int64_t units = std::clamp<int64_t>((hold + pacing_fine_ns / 2) / pacing_fine_ns, 1, 8);
            out.holds[size_t(units - 1)].fetch_add(1, std::memory_order_relaxed);
            const int64_t expected = int64_t(e.flip - previous_flip) * pacing_step_ns;
            (std::llabs(hold - expected) <= pacing_fine_ns / 2 ? out.even : out.uneven).fetch_add(1, std::memory_order_relaxed);
        }
        previous_flip = e.flip; previous_time = actual;
        if (schedule.result(e.due > 0, e.due, actual)) out.late.fetch_add(1, std::memory_order_relaxed);
    }

    bool engaged() const { return schedule.engaged(); }

    void reset() {
        schedule = {};
        previous_flip = 0;
        previous_time = 0;
    }

private:
    struct Entry {
        uint32_t id = 0;
        uint64_t flip = 0;
        int64_t due = 0;
        bool game = false, seen = false;
    };
    std::array<Entry, 32> ring{};
    FlipSchedule schedule;
    uint32_t serial = 0;
    uint64_t previous_flip = 0;
    int64_t previous_time = 0;
};

class VblankClock {
public:
    static constexpr int64_t native_period = 16'683'333;

    int64_t wait(int64_t now, int64_t anchor, bool may_lock, uint64_t vblank) {
        if (anchor && anchor != seen_anchor) { observe(anchor); seen_anchor = anchor; }
        const bool lock = may_lock && (locked ? good > 0 : good >= 8);
        if (!running || lock != locked) {
            base = running && due_last && due_last <= now && now - due_last < native_period ? due_last : now;
            count = 0; running = true; locked = lock;
        }
        ++count;
        const int64_t period = locked ? pacing_step_ns : native_period;
        int64_t due = locked ? base + int64_t(count * 1'000'000'000ull / 60) : base + int64_t(count) * native_period;
        if (locked && anchor && now - anchor < 2'000'000'000) {
            const int64_t correction = std::clamp<int64_t>(pacing_wrap(due - anchor, pacing_fine_ns), -100'000, 100'000);
            base -= correction; due -= correction;
        }
        if (now - due > 2 * native_period) { base = now; count = 0; due = now; }
        due_last = due;
        publish(vblank + 1, due, period);
        return std::max<int64_t>(due - now, 0);
    }

    int64_t time_of(uint64_t vblank) const {
        const std::lock_guard guard(mutex);
        if (!known_time || vblank > known_vblank || known_vblank - vblank > 8) return 0;
        return known_time - int64_t(known_vblank - vblank) * known_period;
    }

    bool is_locked() const { return locked; }
    void force_lock() { good = 8; }
    void reset() {
        running = locked = false;
        good = bad = 0;
        previous = seen_anchor = due_last = 0;
        const std::lock_guard guard(mutex);
        known_time = 0;
    }

private:
    void observe(int64_t anchor) {
        if (previous && anchor > previous) {
            if (std::llabs(pacing_wrap(anchor - previous, pacing_fine_ns)) < 1'000'000) { good = std::min(good + 1, 16); bad = 0; }
            else if (++bad >= 4) good = 0;
        }
        previous = anchor;
    }
    void publish(uint64_t vblank, int64_t time, int64_t period) {
        const std::lock_guard guard(mutex);
        known_vblank = vblank; known_time = time; known_period = period;
    }
    mutable std::mutex mutex;
    uint64_t known_vblank = 0;
    int64_t known_time = 0, known_period = native_period;
    bool running = false, locked = false;
    int good = 0, bad = 0;
    int64_t base = 0, previous = 0, seen_anchor = 0, due_last = 0;
    uint64_t count = 0;
};
}
