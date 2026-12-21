// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>

namespace nwsyscodec {

struct AscInfo {
    uint32_t object_type = 0;
    uint32_t sample_rate = 0;
    uint32_t sample_rate_index = 0;
    uint32_t channel_config = 0;
    bool sbr = false;
    uint32_t output_rate = 0;
};
bool parse_asc(std::span<const uint8_t> asc, AscInfo &info);

size_t aac_frame_end(size_t size, const std::function<bool(size_t)> &decodes);

}
