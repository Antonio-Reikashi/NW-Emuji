// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>

namespace NX::Thermal {

inline std::atomic<int> level{};

inline void SetLevel(int state) noexcept {
    level.store(std::clamp(state, 0, 3), std::memory_order_relaxed);
}

inline int Level() noexcept {
    return level.load(std::memory_order_relaxed);
}

inline bool AllowForecast() noexcept {
    return Level() == 0;
}

inline std::size_t SnapshotInterval(std::size_t seconds) noexcept {
    const auto value = Level();
    if (value == 0) return seconds;
    return std::max<std::size_t>(seconds, value == 1 ? 60 : 120);
}

}
