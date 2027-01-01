// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>
#include <map>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common/common_types.h"
#include "common/logging.h"

namespace Vulkan {

class PassMetrics {
public:
    using Site = std::source_location;

    void Begin() {
        ++passes;
    }

    void Submit() {
        ++submits;
    }

    void End(const Site& site) {
        const std::string_view path{site.file_name()};
        ++ends[{path.substr(path.find_last_of('/') + 1), site.line()}];
    }

    void Frame() {
        if (++frames < FRAMES) {
            return;
        }
        std::vector<std::pair<u32, Key>> sorted;
        for (const auto& [key, count] : ends) {
            sorted.emplace_back(count, key);
        }
        std::ranges::sort(sorted, std::greater{});
        std::string text;
        for (const auto& [count, key] : sorted) {
            if (count * 2 < FRAMES) {
                break;
            }
            text += std::format(" {}:{}={:.1f}", key.first, key.second, Average(count));
        }
        LOG_INFO(Render_Vulkan,
                 "NWGPU passes={:.1f} submits={:.1f} depth_reads_kept={:.1f} ended_by={}",
                 Average(passes), Average(submits), Average(depth_reads_kept), text);
        *this = {};
    }

    u32 depth_reads_kept = 0;

private:
    using Key = std::pair<std::string_view, u32>;
    static constexpr u32 FRAMES = 300;

    static double Average(u32 count) {
        return double(count) / FRAMES;
    }

    std::map<Key, u32> ends;
    u32 passes = 0;
    u32 submits = 0;
    u32 frames = 0;
};

}
