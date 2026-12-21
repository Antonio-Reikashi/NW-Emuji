// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>
#include <span>

#include "common/common_types.h"
#include "dynarmic/backend/interp/interp.h"

namespace Dynarmic::Backend::Interp {

constexpr std::size_t max_copy_loop_words = 10;

struct CopyLoop {
    Handler fn;
    u8 source;
    u8 target;
    u8 count;
    u8 value;
    std::size_t length;
};

std::optional<CopyLoop> MatchCopyLoop(std::span<const u32> words);

constexpr std::size_t max_float_loop_words = 33;

struct FloatLoop {
    Handler fn;
    s32 a;
    s32 b;
    s32 c;
    s32 d;
    std::size_t length;
};

std::optional<FloatLoop> MatchFloatLoop(std::span<const u32> words);

}
