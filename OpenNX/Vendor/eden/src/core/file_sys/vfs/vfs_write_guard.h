// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>

namespace FileSys {

class ScopedWriteBlock {
public:
    ScopedWriteBlock() {
        count.fetch_add(1, std::memory_order_acq_rel);
    }
    ~ScopedWriteBlock() {
        count.fetch_sub(1, std::memory_order_acq_rel);
    }
    ScopedWriteBlock(const ScopedWriteBlock&) = delete;
    ScopedWriteBlock& operator=(const ScopedWriteBlock&) = delete;

    static bool Active() {
        return count.load(std::memory_order_acquire) != 0;
    }
    static bool Refuse() {
        if (!Active()) {
            return false;
        }
        refused.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    static unsigned Refused() {
        return refused.load(std::memory_order_relaxed);
    }

private:
    static inline std::atomic<int> count{0};
    static inline std::atomic<unsigned> refused{0};
};

}
