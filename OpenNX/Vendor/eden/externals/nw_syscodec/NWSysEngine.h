// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "NWH264Syntax.h"
#include "NWSysCodec.h"

#include <memory>
#include <span>
#include <vector>

namespace nwsyscodec::detail {

enum class Take {
    Ready,
    NotYet,
    Gone,
};

class VideoEngine {
public:
    virtual ~VideoEngine() = default;
    virtual bool configure(std::span<const std::span<const uint8_t>> sps,
        std::span<const std::span<const uint8_t>> pps, const h264::Sps &active) = 0;
    virtual bool submit(std::span<const uint8_t> length_prefixed, std::span<const uint8_t> annexb,
        uint64_t tag, bool key) = 0;
    virtual Take take(uint64_t tag, Picture &out) = 0;
    virtual void discard(uint64_t tag) = 0;
    virtual void finish() = 0;
    virtual void reset() = 0;
};

std::unique_ptr<VideoEngine> make_video_engine(PlaneLayout layout);

void fill_picture(Picture &out, const h264::Sps &sps, PlaneLayout layout, const uint8_t *y, size_t y_stride,
    const uint8_t *uv, size_t uv_stride, uint32_t src_width, uint32_t src_height, bool uv_planar = false,
    const uint8_t *v = nullptr, size_t v_stride = 0);

}
