// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"
#include "common/container/unordered_map.h"

namespace Dynarmic::Backend::Interp {

struct State;

class BlockSampler {
public:
    explicit BlockSampler(State& s);
    ~BlockSampler();

    BlockSampler(const BlockSampler&) = delete;
    BlockSampler& operator=(const BlockSampler&) = delete;

    void Record(u64 fpcr_for_report);

private:
    void Report();

    struct Entry {
        double ms = 0;
        u64 link = 0;
    };

    State& state;
    ::Common::unordered_map<u64, Entry> blocks;
    double awake_ms = 0;
    s64 start_ns = 0;
    s64 last_ns = 0;
    s64 last_slept_ns = 0;
};

}
