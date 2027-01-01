// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <thread>

#include "core/savestate/service_gate.h"

namespace Core::SaveState {

ServiceGate& ServiceGate::Instance() {
    static ServiceGate gate;
    return gate;
}

namespace {
thread_local u32 t_inside = 0;
}

void ServiceGate::Enter() {
    while (true) {
        m_active.fetch_add(1);
        if (!m_held.load()) {
            ++t_inside;
            return;
        }
        m_active.fetch_sub(1);
        std::unique_lock lk{m_mutex};
        m_cv.wait(lk, [this] { return !m_held.load(); });
    }
}

bool ServiceGate::StepOut() {
    if (t_inside == 0) {
        return false;
    }
    Leave();
    return true;
}

void ServiceGate::StepIn() {
    Enter();
}

void ServiceGate::Leave() {
    if (t_inside != 0) {
        --t_inside;
    }
    m_active.fetch_sub(1);
}

bool ServiceGate::Hold(std::chrono::milliseconds timeout) {
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;
    constexpr auto short_look = 100us;
    constexpr auto long_look = 120ms;
    const auto start = Clock::now();
    const auto deadline = start + timeout;
    for (int look = 0;; ++look) {
        {
            std::scoped_lock lk{m_mutex};
            if (m_held.exchange(true)) {
                return false;
            }
        }
        const auto until = std::min(deadline, Clock::now() + (look < 20 ? Clock::duration{short_look}
                                                                         : Clock::duration{long_look}));
        while (m_active.load() != 0 && Clock::now() < until) {
            std::this_thread::sleep_for(20us);
        }
        if (m_active.load() == 0) {
            return true;
        }
        Release();
        if (Clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(look < 20 ? 50us : 2ms);
    }
}

void ServiceGate::Release() {
    {
        std::scoped_lock lk{m_mutex};
        m_held = false;
    }
    m_cv.notify_all();
}

bool ServiceGate::IsHeld() const {
    return m_held.load();
}

}
