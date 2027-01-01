// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <chrono>
#include <vector>

#include "common/common_types.h"

namespace VideoCommon {

namespace PresentOptions {

enum FrameGenMode : int {
    FrameGenOff = 0,
    FrameGenTo60 = 1,
    FrameGenTo30 = 2,
    FrameGenSaver = 3,
};

void SetDirect(bool direct);
[[nodiscard]] bool Direct();

void SetFrameGenMode(int mode);
[[nodiscard]] int FrameGenMode();

void SetInBetweenReady(bool ready);
[[nodiscard]] bool InBetweenReady();

}

class FrameSkip {
public:
    void FrameQueued(DAddr framebuffer, u32 offset, u64 frame_number, u64 producer, bool allowed);

    [[nodiscard]] bool WasSkipped(u32 offset, u64 frame_number) const;

    [[nodiscard]] bool Watching() const {
        return watching;
    }

    [[nodiscard]] bool Drop(DAddr target);

    [[nodiscard]] u64 SkippedFrames() const {
        return skipped_frames;
    }
    [[nodiscard]] u64 DroppedDraws() const {
        return dropped_draws;
    }

    void NoteSampleReport() {
        sample_report_marker = markers;
    }

    [[nodiscard]] bool SamplesRead() const {
        return sample_report_marker != 0 && markers - sample_report_marker < 8;
    }

    u64 watched_draws{};
    u64 readback_draws{};

private:
    using Clock = std::chrono::steady_clock;

    struct Queued {
        u64 frame_number{};
        u32 offset{};
        bool valid{};
        bool skipped{};
    };

    void Remember(DAddr target);
    [[nodiscard]] bool Known(DAddr target) const;

    std::array<Queued, 16> queued{};
    std::size_t next_queued{};
    std::vector<DAddr> drawn_targets;
    std::vector<DAddr> known_targets;
    std::array<DAddr, 8> swap_buffers{};
    std::size_t next_swap_buffer{};
    DAddr last_target{};
    bool last_known{};
    bool watching{};
    bool frame_skipped{};
    bool skipping{};
    u32 draws_since_clock{};
    u64 main_producer{};
    Clock::time_point last_marker{};
    Clock::time_point main_seen{};
    Clock::time_point other_until{};
    u64 skipped_frames{};
    u64 markers{};
    u64 sample_report_marker{};
    u64 dropped_draws{};
};

}
