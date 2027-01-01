// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialInputMapping.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace nwvita::official {
static bool valid_rotation(NWOfficialRotation rotation) {
    return rotation >= NW_OFFICIAL_ROTATION_0 && rotation <= NW_OFFICIAL_ROTATION_270;
}
static void rotate_point(float &x, float &y, NWOfficialRotation rotation) {
    const float old_x = x, old_y = y;
    switch (rotation) {
    case NW_OFFICIAL_ROTATION_90: x = 1.f - old_y; y = old_x; break;
    case NW_OFFICIAL_ROTATION_180: x = 1.f - old_x; y = 1.f - old_y; break;
    case NW_OFFICIAL_ROTATION_270: x = old_y; y = 1.f - old_x; break;
    default: break;
    }
}
static std::array<float, 3> rotate_vector(const float *v, NWOfficialRotation rotation) {
    switch (rotation) {
    case NW_OFFICIAL_ROTATION_90: return {-v[1], v[0], v[2]};
    case NW_OFFICIAL_ROTATION_180: return {-v[0], -v[1], v[2]};
    case NW_OFFICIAL_ROTATION_270: return {v[1], -v[0], v[2]};
    default: return {v[0], v[1], v[2]};
    }
}
bool viewport_point(float px, float py, float left, float top, float width, float height, float &x, float &y) {
    for (float value : {px, py, left, top, width, height}) if (!std::isfinite(value)) return false;
    if (width <= 0 || height <= 0 || px < left || py < top || px >= left + width || py >= top + height) return false;
    x = (px - left) / width;
    y = (py - top) / height;
    return true;
}
bool map_touch(const NWOfficialTouchInput &input, MappedTouch &output) {
    if (input.struct_size != sizeof(input) || !valid_rotation(input.rotation) || input.front_count > 8 || input.rear_count > 8) return false;
    MappedTouch mapped;
    for (size_t panel = 0; panel < 2; ++panel) {
        const uint32_t count = panel ? input.rear_count : input.front_count;
        const auto *points = panel ? input.rear : input.front;
        bool used_ids[128]{};
        auto &data = mapped.panels[panel];
        data.reportNum = count;
        for (uint32_t index = 0; index < count; ++index) {
            const auto &point = points[index];
            if (point.id > 127 || used_ids[point.id]) return false;
            used_ids[point.id] = true;
            for (float value : {point.x, point.y, point.pressure})
                if (!std::isfinite(value) || value < 0.f || value > 1.f) return false;
            float x = point.x, y = point.y;
            rotate_point(x, y, input.rotation);
            auto &report = data.report[index];
            report.id = static_cast<uint8_t>(point.id);
            report.force = static_cast<uint8_t>(std::lround(point.pressure * 128));
            report.x = static_cast<int16_t>(std::min(1919, static_cast<int>(x * 1920)));
            report.y = static_cast<int16_t>(panel
                ? 108 + static_cast<int>(y * 781)
                : std::min(1087, static_cast<int>(y * 1088)));
        }
    }
    output = mapped;
    return true;
}
bool map_motion(const NWOfficialMotionInput &input, MappedMotion &output) {
    if (input.struct_size != sizeof(input) || !valid_rotation(input.rotation) || input.available > 1) return false;
    MappedMotion mapped;
    mapped.available = input.available != 0;
    mapped.timestamp_us = input.timestamp_us;
    if (mapped.available) {
        if (!input.timestamp_us) return false;
        for (float value : input.acceleration_g) if (!std::isfinite(value)) return false;
        for (float value : input.angular_velocity_radians) if (!std::isfinite(value)) return false;
        mapped.acceleration_g = rotate_vector(input.acceleration_g, input.rotation);
        mapped.rotation_turns = rotate_vector(input.angular_velocity_radians, input.rotation);
        for (size_t axis = 0; axis < 3; ++axis) {
            mapped.acceleration_g[axis] = std::clamp(mapped.acceleration_g[axis], -7.f, 7.f);
            mapped.rotation_turns[axis] = std::clamp(mapped.rotation_turns[axis] / (2.f * std::numbers::pi_v<float>), -5.f, 5.f);
        }
    }
    output = mapped;
    return true;
}
}
