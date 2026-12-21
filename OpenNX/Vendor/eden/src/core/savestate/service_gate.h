// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>

#include "common/common_types.h"

namespace Core::SaveState {

class ServiceGate {
public:
    static ServiceGate& Instance();

    void Enter();
    void Leave();

    bool StepOut();
    void StepIn();

    bool Hold(std::chrono::milliseconds timeout);
    void Release();

    bool IsHeld() const;

private:
    mutable std::mutex m_mutex;
    std::condition_variable m_cv;
    std::atomic<u32> m_active{};
    std::atomic<bool> m_held{};
};

class ScopedServiceHold {
public:
    explicit ScopedServiceHold(std::chrono::milliseconds timeout)
        : m_held{ServiceGate::Instance().Hold(timeout)} {}
    ~ScopedServiceHold() {
        if (m_held) {
            ServiceGate::Instance().Release();
        }
    }
    bool Held() const {
        return m_held;
    }

private:
    bool m_held;
};

}
