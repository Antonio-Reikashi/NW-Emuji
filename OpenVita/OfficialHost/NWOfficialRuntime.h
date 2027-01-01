// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWOfficialVita.h"
#include "NWOfficialEnergy.h"
#include "NWPresentPacing.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <functional>
#include <optional>

namespace nwvita::official {
class EventStamp {
    std::atomic<uint32_t> sequence{0};
    std::atomic<uint64_t> total{0}, last{0};
public:
    void note(uint64_t now) noexcept;
    void read(uint64_t &count, uint64_t &time) const noexcept;
    void clear() noexcept;
};
class RenderGate {
    std::mutex mutex;
    std::condition_variable wake;
    bool active = false, paused = false, drawable = false, stopping = false;
    bool capture_requested = false;
public:
    void reset();
    void set_active(bool);
    void set_paused(bool);
    void set_drawable(bool);
    void request_capture();
    void stop();
    bool wait(const std::function<bool()> &abort);
    void notify();
};
struct RuntimeState {
    RenderGate gate;
    PresentGeneration presentation;
    std::atomic<uint64_t> ui_frames{0}, ui_presents{0};
    ThreadCPUClock main_clock, render_clock;
    std::atomic<uint64_t> guest_frames{0}, presents{0}, batches{0}, vblanks{0};
    std::atomic<uint64_t> cpu_instructions{0}, cpu_blocks{0}, cpu_elapsed_ns{0};
    std::atomic<bool> renderer_alive{false}, renderer_started{false}, cpu_available{false};
    EventStamp guest_stamp, present_stamp;
    std::atomic<uint64_t> frame_flip{0};
    std::atomic<int64_t> display_anchor{0};
    std::atomic<bool> vblank_locked{false}, pace_engaged{false};
    PacingCounters pacing;
    PresentPacer pacer;
    uint64_t presenting_flip = 0;
    bool presenting_guest = false;
    VblankClock vblank_clock;
    void reset();
    void set_active(bool);
    void set_paused(bool);
    NWOfficialRuntimeMetrics snapshot();
    std::optional<uint64_t> record_first_video_frame();
    std::optional<uint64_t> process_cpu_since_launch() const;
private:
    using Clock = std::chrono::steady_clock;
    std::mutex sampling;
    Clock::time_point previous = Clock::now(), active_since = previous;
    uint64_t active_ns = 0, previous_active_ns = 0, previous_guest = 0, previous_present = 0, previous_cpu_ns = 0;
    uint64_t previous_guest_time = 0, previous_present_time = 0;
    struct {
        uint64_t interval_ns = 0;
        double guest_fps = 0, present_fps = 0, cpu_cores = 0;
    } rates;
    void begin_rate_window(Clock::time_point);
    bool running = false, paused = false;
    std::atomic<uint64_t> checkpoint_epoch_ns{0};
    std::atomic<bool> video_checkpoint_recorded{false};
    std::atomic<uint64_t> checkpoint_cpu_start_ns{UINT64_MAX};
};
}
