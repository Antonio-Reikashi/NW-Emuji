// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>

#include "common/common_types.h"

namespace VideoCommon {

struct GpuWrite {
    DAddr start;
    DAddr end;
    u64 sequence;
};

inline u64 NextGpuWriteSequence() {
    static std::atomic<u64> sequence{0};
    return sequence.fetch_add(1, std::memory_order_relaxed) + 1;
}

}
