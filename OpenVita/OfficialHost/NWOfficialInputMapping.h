// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWOfficialVita.h"
#include <touch/touch.h>
#include <array>
#include <mutex>

namespace nwvita::official {
struct MappedTouch { SceTouchData panels[2]{}; };
struct MappedMotion {
    std::array<float, 3> acceleration_g{};
    std::array<float, 3> rotation_turns{};
    uint64_t timestamp_us = 0;
    bool available = false;
};
bool map_touch(const NWOfficialTouchInput &, MappedTouch &);
bool map_motion(const NWOfficialMotionInput &, MappedMotion &);
bool viewport_point(float point_x, float point_y, float left, float top,
    float width, float height, float &normalized_x, float &normalized_y);
struct InputMailbox {
    std::mutex mutex;
    MappedTouch touch;
    MappedMotion motion;
    bool blocked = true;
    bool motion_fresh = false;
};
}
