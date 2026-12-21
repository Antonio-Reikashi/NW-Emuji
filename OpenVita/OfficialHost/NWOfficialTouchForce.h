// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace nwvita::official {
inline constexpr uint8_t touch_force_min = 1;
inline constexpr uint8_t touch_force_max = 128;

inline float touch_pressure(double force, double maximum_force) {
    if (!std::isfinite(force) || !std::isfinite(maximum_force) || !(maximum_force > 0))
        return 0.5f;
    return static_cast<float>(std::clamp(force / maximum_force, 0.0, 1.0));
}

inline uint8_t guest_touch_force(uint8_t mapped, bool output_enabled) {
    if (!output_enabled)
        return 0;
    return std::clamp(mapped, touch_force_min, touch_force_max);
}
}
