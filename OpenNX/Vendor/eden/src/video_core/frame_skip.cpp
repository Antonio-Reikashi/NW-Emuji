// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <atomic>

#include "common/logging.h"
#include "video_core/frame_skip.h"

namespace VideoCommon {

namespace PresentOptions {
namespace {
std::atomic<int> frame_gen_mode{FrameGenOff};
std::atomic<bool> in_between_ready{false};
std::atomic<bool> direct_presentation{};
}

void SetDirect(bool direct) {
    direct_presentation.store(direct, std::memory_order_relaxed);
}

bool Direct() {
    return direct_presentation.load(std::memory_order_relaxed);
}

void SetFrameGenMode(int mode) {
    frame_gen_mode.store(std::clamp(mode, int{FrameGenOff}, int{FrameGenSaver}),
                         std::memory_order_relaxed);
}

int FrameGenMode() {
    return frame_gen_mode.load(std::memory_order_relaxed);
}

void SetInBetweenReady(bool ready) {
    in_between_ready.store(ready, std::memory_order_relaxed);
}

bool InBetweenReady() {
    return in_between_ready.load(std::memory_order_relaxed);
}

}

namespace {
using namespace std::chrono_literals;
constexpr auto marker_timeout = 150ms;
constexpr auto other_producer_hold = 2s;
constexpr std::size_t max_targets = 256;
}

void FrameSkip::FrameQueued(DAddr framebuffer, u32 offset, u64 frame_number, u64 producer,
                            bool allowed) {
    const auto now = Clock::now();
    ++markers;
    if (allowed && markers % 300 == 0) {
        LOG_DEBUG(Render_Vulkan,
                  "frame skip: {} frames queued, main queue {:x}, this {:x}, known targets {}, "
                 "drawn targets {}, undrawn {}, dropped draws {}, draws {}, kept for read-back {}",
                 markers, main_producer, producer, known_targets.size(), drawn_targets.size(),
                 skipped_frames, dropped_draws, watched_draws, readback_draws);
    }
    if (main_producer == 0 || (producer != main_producer && now - main_seen > 1s)) {
        main_producer = producer;
    }
    const bool main = producer == main_producer;
    queued[next_queued] = Queued{
        .frame_number = frame_number,
        .offset = offset,
        .valid = true,
        .skipped = main && frame_skipped,
    };
    next_queued = (next_queued + 1) % queued.size();
    last_marker = now;

    if (!main) {
        other_until = now + other_producer_hold;
        skipping = false;
        return;
    }
    main_seen = now;
    if (frame_skipped) {
        ++skipped_frames;
    }
    if (framebuffer != 0 &&
        std::find(swap_buffers.begin(), swap_buffers.end(), framebuffer) == swap_buffers.end()) {
        swap_buffers[next_swap_buffer] = framebuffer;
        next_swap_buffer = (next_swap_buffer + 1) % swap_buffers.size();
    }
    if (!frame_skipped) {
        known_targets.swap(drawn_targets);
    }
    drawn_targets.clear();
    last_target = 0;
    last_known = false;
    draws_since_clock = 0;

    watching = allowed;
    frame_skipped = allowed && !frame_skipped && now >= other_until && !known_targets.empty();
    skipping = frame_skipped;
    if (!allowed) {
        known_targets.clear();
    }
}

bool FrameSkip::WasSkipped(u32 offset, u64 frame_number) const {
    for (const Queued& entry : queued) {
        if (entry.valid && entry.frame_number == frame_number && entry.offset == offset) {
            return entry.skipped;
        }
    }
    return false;
}

bool FrameSkip::Drop(DAddr target) {
    if (!skipping) {
        Remember(target);
        return false;
    }
    if (++draws_since_clock >= 64) {
        draws_since_clock = 0;
        if (Clock::now() - last_marker > marker_timeout) {
            skipping = false;
            return false;
        }
    }
    if (target == 0) {
        return false;
    }
    if (target != last_target) {
        last_target = target;
        last_known = Known(target);
    }
    if (last_known) {
        ++dropped_draws;
    }
    return last_known;
}

void FrameSkip::Remember(DAddr target) {
    if (target == 0 || target == last_target || drawn_targets.size() >= max_targets) {
        return;
    }
    last_target = target;
    if (std::find(drawn_targets.begin(), drawn_targets.end(), target) == drawn_targets.end()) {
        drawn_targets.push_back(target);
    }
}

bool FrameSkip::Known(DAddr target) const {
    return std::find(known_targets.begin(), known_targets.end(), target) != known_targets.end() ||
           std::find(swap_buffers.begin(), swap_buffers.end(), target) != swap_buffers.end();
}

}
