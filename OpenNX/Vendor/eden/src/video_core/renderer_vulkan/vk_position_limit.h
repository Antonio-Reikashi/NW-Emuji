// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace Vulkan {

using PositionLimit = std::array<float, 4>;
constexpr PositionLimit NO_POSITION_LIMIT{0.0f, 0.0f, std::numeric_limits<float>::max(),
                                          std::numeric_limits<float>::max()};

struct PixelSpan {
    float low;
    float high;

    static PixelSpan FromExtent(float start, float extent) {
        return {(std::min)(start, start + extent), (std::max)(start, start + extent)};
    }

    [[nodiscard]] PixelSpan Intersect(const PixelSpan& other) const {
        return {(std::max)(low, other.low), (std::min)(high, other.high)};
    }

    [[nodiscard]] float First() const {
        return std::ceil(low - 0.5f);
    }
    [[nodiscard]] float Last() const {
        return std::ceil(high - 0.5f) - 1.0f;
    }
};

inline void LimitPosition(PositionLimit& limit, std::size_t axis, const PixelSpan& guest,
                          const PixelSpan& scaled, float down_factor) {
    constexpr float tolerance = 1.0f / 128.0f;
    const float first = guest.First() + 0.5f;
    const float last = guest.Last() + 0.5f;
    if (last < first) {
        return;
    }
    const bool low_moved = scaled.low * down_factor < guest.low - tolerance;
    const float below = first - (scaled.First() + 0.5f) * down_factor;
    if (below > 0.5f || (low_moved && below > 0.0f)) {
        limit[axis] = first;
    }
    const bool high_moved = scaled.high * down_factor > guest.high + tolerance;
    const float above = (scaled.Last() + 0.5f) * down_factor - last;
    if (above >= 0.5f || (high_moved && above > 0.0f)) {
        limit[axis + 2] = last;
    }
}

}
