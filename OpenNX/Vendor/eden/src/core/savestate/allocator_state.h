// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "common/common_types.h"
#include "core/savestate/state_io.h"

namespace Core::SaveState {

template <typename State>
bool ReadRanges(StateReader& r, State& state) {
    state.linear_end = r.template Get<decltype(state.linear_end)>();
    const u64 count = r.template Get<u64>();
    if (count == 0 || count > (1u << 22)) {
        return false;
    }
    for (u64 i = 0; r.Ok() && i < count; ++i) {
        const auto start = r.template Get<decltype(state.linear_end)>();
        const bool used = r.template Get<u8>() != 0;
        state.blocks.emplace_back(start, used);
    }
    return r.Ok();
}

template <typename Allocator>
bool ReadAllocator(StateReader& r, Allocator& allocator) {
    typename Allocator::State state;
    if (!ReadRanges(r, state)) {
        return false;
    }
    allocator.SetState(state);
    return true;
}

}
