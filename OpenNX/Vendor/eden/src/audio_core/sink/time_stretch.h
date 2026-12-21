// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <functional>
#include <span>
#include <vector>

#include "common/common_types.h"

namespace AudioCore::Sink {

class TimeStretch {
public:
    using Source = std::function<std::size_t(std::span<s16> out, std::size_t frames)>;

    TimeStretch(u32 channels, u32 sample_rate);

    std::size_t Render(std::span<s16> output, double rate, const Source& source);

    std::size_t Produced() const {
        return produced;
    }

    std::size_t Buffered() const {
        return input.size() / channels;
    }

    std::size_t DrainFrames() const {
        const std::size_t held = input.size() / channels;
        return pending.size() / channels + (tail.empty() ? held : (held > hop ? held - hop : 0));
    }

    std::size_t Drain(std::span<s16> output);

    void Reset();

private:
    bool Fill(std::size_t frames, const Source& source);
    std::size_t BestOffset(std::size_t nominal) const;

    u32 channels;
    std::size_t window;
    std::size_t hop;
    std::size_t search;
    std::vector<float> hann;

    std::vector<float> input;
    std::vector<float> tail;
    std::vector<float> pending;
    double position = 0.0;
    std::size_t produced = 0;
};

}
