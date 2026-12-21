// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cmath>

#include <boost/container/small_vector.hpp>

#include "common/common_types.h"

namespace VideoCommon {

struct DrawnArea {
    s32 left = 0;
    s32 top = 0;
    s32 right = 0;
    s32 bottom = 0;
    bool whole = false;

    [[nodiscard]] bool Empty() const noexcept {
        return left >= right || top >= bottom;
    }

    void Add(const DrawnArea& area, s32 width, s32 height) noexcept {
        const DrawnArea part{(std::max)(area.left, 0), (std::max)(area.top, 0),
                             (std::min)(area.right, width), (std::min)(area.bottom, height)};
        if (whole || part.Empty()) {
            return;
        }
        if (Empty()) {
            *this = part;
            return;
        }
        left = (std::min)(left, part.left);
        top = (std::min)(top, part.top);
        right = (std::max)(right, part.right);
        bottom = (std::max)(bottom, part.bottom);
    }
};

struct EdgePixel {
    s32 dst;
    s32 src;
};
using EdgePixels = boost::container::small_vector<EdgePixel, 8>;

[[nodiscard]] inline EdgePixels FindEdgePixels(s32 low, s32 high, s32 src_size, s32 dst_size) {
    EdgePixels edges;
    const f64 ratio = static_cast<f64>(src_size) / dst_size;
    constexpr f64 tolerance = 1.0 / 1024.0;
    if (low > 0) {
        for (s32 dst = static_cast<s32>(std::floor(low / ratio + tolerance));
             dst < dst_size && (dst + 0.5) * ratio < low + 0.5 - tolerance; ++dst) {
            edges.push_back({dst, low});
        }
    }
    if (high < src_size) {
        const s32 first = edges.empty() ? 0 : edges.back().dst + 1;
        for (s32 dst = (std::min)(static_cast<s32>(std::ceil(high / ratio - tolerance)), dst_size) - 1;
             dst >= first && (dst + 0.5) * ratio > high - 0.5 + tolerance; --dst) {
            edges.push_back({dst, high - 1});
        }
    }
    return edges;
}

}
