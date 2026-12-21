// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace AudioCore {

class FrameGate {
public:
    static FrameGate& Instance() {
        static FrameGate gate;
        return gate;
    }

    void EnterFrame() {
        std::unique_lock lk{mutex};
        cv.wait(lk, [this] { return !held; });
        in_frame = true;
    }
    void LeaveFrame() {
        {
            std::scoped_lock lk{mutex};
            in_frame = false;
        }
        cv.notify_all();
    }

    bool Hold(std::chrono::milliseconds timeout) {
        std::unique_lock lk{mutex};
        held = true;
        if (cv.wait_for(lk, timeout, [this] { return !in_frame; })) {
            return true;
        }
        held = false;
        lk.unlock();
        cv.notify_all();
        return false;
    }
    void Release() {
        {
            std::scoped_lock lk{mutex};
            held = false;
        }
        cv.notify_all();
    }

private:
    std::mutex mutex;
    std::condition_variable cv;
    bool held{};
    bool in_frame{};
};

}
