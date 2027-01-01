// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>

#include "common/common_types.h"
#include "video_core/texture_cache/types.h"

namespace VideoCommon {

struct DepthTicks {
    u64 depth = 0;
    u64 stencil = 0;

    void Mark(u64 tick, DepthAspects written) noexcept {
        if (True(written & DepthAspects::Depth)) {
            depth = tick;
        }
        if (True(written & DepthAspects::Stencil)) {
            stencil = tick;
        }
    }

    [[nodiscard]] bool IsBehind(const DepthTicks& other, DepthAspects read) const noexcept {
        return (True(read & DepthAspects::Depth) && depth < other.depth) ||
               (True(read & DepthAspects::Stencil) && stencil < other.stencil);
    }

    void CatchUp(const DepthTicks& other) noexcept {
        depth = (std::max)(depth, other.depth);
        stencil = (std::max)(stencil, other.stencil);
    }
};

}
