// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>

namespace Dynarmic::Backend {

inline std::uint64_t HostTicks() {
    std::uint64_t ticks;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(ticks));
    return ticks;
}

class ClockReads {
public:
    bool Waiting() {
        const std::uint64_t now = HostTicks();
        if (now - last > 2 * us) {
            begin = now;
        }
        last = now;
        if (now - begin < 64 * us || now < next_try) {
            return false;
        }
        begin = now;
        return true;
    }

    void Tried(std::uint64_t started) {
        const std::uint64_t now = HostTicks();
        pause = now - started > 100 * us ? 0 : std::clamp(pause * 2, 1000 * us, 16000 * us);
        next_try = now + pause;
    }

private:
    static std::uint64_t TicksPerMicrosecond() {
        std::uint64_t frequency;
        __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
        return frequency / 1000000;
    }

    const std::uint64_t us = TicksPerMicrosecond();
    std::uint64_t last = 0;
    std::uint64_t begin = 0;
    std::uint64_t next_try = 0;
    std::uint64_t pause = 0;
};

struct GuestRuns {
    bool running = false;
    bool clock_wait = false;
    void* runner = nullptr;
    void (*look)(void*) = nullptr;
    void* callbacks = nullptr;
    ClockReads clock;
};

template<typename Callbacks>
std::uint64_t ReadGuestClock(GuestRuns* runs) {
    if (runs->clock.Waiting()) {
        runs->clock_wait = true;
        runs->look(runs->runner);
    }
    return static_cast<Callbacks*>(runs->callbacks)->GetCNTPCT();
}

}
