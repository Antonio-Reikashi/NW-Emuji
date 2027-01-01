// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialRuntime.h"
#include <ctime>
#ifndef NWVITA_DIAGNOSTIC_CHECKPOINTS
#define NWVITA_DIAGNOSTIC_CHECKPOINTS 0
#endif
namespace nwvita::official {
#if NWVITA_DIAGNOSTIC_CHECKPOINTS
static std::optional<uint64_t> process_cpu_now() {
    timespec value{};
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &value) || value.tv_sec < 0 || value.tv_nsec < 0 || value.tv_nsec >= 1000000000) return std::nullopt;
    const auto seconds = static_cast<uint64_t>(value.tv_sec);
    const auto nanos = static_cast<uint64_t>(value.tv_nsec);
    if (seconds > UINT64_MAX / 1000000000) return std::nullopt;
    const auto whole = seconds * 1000000000;
    if (UINT64_MAX - whole < nanos) return std::nullopt;
    return whole + nanos;
}
#endif
void EventStamp::note(uint64_t now) noexcept {
    const uint32_t value = sequence.load(std::memory_order_relaxed);
    sequence.store(value + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    total.store(total.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    last.store(now, std::memory_order_relaxed);
    sequence.store(value + 2, std::memory_order_release);
}
void EventStamp::read(uint64_t &count, uint64_t &time) const noexcept {
    for (;;) {
        const uint32_t before = sequence.load(std::memory_order_acquire);
        count = total.load(std::memory_order_relaxed);
        time = last.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (!(before & 1) && sequence.load(std::memory_order_relaxed) == before) return;
    }
}
void EventStamp::clear() noexcept {
    sequence.fetch_add(1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    total.store(0, std::memory_order_relaxed);
    last.store(0, std::memory_order_relaxed);
    sequence.fetch_add(1, std::memory_order_release);
}
static uint64_t stamp_now() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
static double stamp_rate(uint64_t frames, uint64_t first, uint64_t last, uint64_t now, uint64_t fallback) {
    if (!frames) return 0;
    if (!first || last <= first) return fallback ? frames * 1e9 / fallback : 0;
    uint64_t span = last - first;
    if (now > last && now - last > 100'000'000) span = now - first;
    return frames * 1e9 / span;
}
void RenderGate::reset() {
    const std::lock_guard lock(mutex);
    active = paused = stopping = capture_requested = false;
}
void RenderGate::set_active(bool value) { { const std::lock_guard lock(mutex); active = value; } wake.notify_all(); }
void RenderGate::set_paused(bool value) { { const std::lock_guard lock(mutex); paused = value; } wake.notify_all(); }
void RenderGate::set_drawable(bool value) { { const std::lock_guard lock(mutex); drawable = value; } wake.notify_all(); }
void RenderGate::request_capture() { { const std::lock_guard lock(mutex); capture_requested = true; } wake.notify_all(); }
void RenderGate::stop() { { const std::lock_guard lock(mutex); stopping = true; } wake.notify_all(); }
void RenderGate::notify() {
    { const std::lock_guard lock(mutex); }
    wake.notify_all();
}
bool RenderGate::wait(const std::function<bool()> &abort) {
    std::unique_lock lock(mutex);
    wake.wait(lock, [&] { return stopping || abort() || (drawable && (capture_requested || (active && !paused))); });
    if (stopping || abort()) return false;
    capture_requested = false;
    return true;
}
void RuntimeState::reset() {
    const std::lock_guard lock(sampling);
    guest_frames = presents = batches = vblanks = 0;
    ui_frames=ui_presents=0;
    presentation.reset(); main_clock.clear(); render_clock.clear();
    guest_stamp.clear(); present_stamp.clear();
    frame_flip = 0; display_anchor = 0; vblank_locked = false; pace_engaged = false;
    pacing.reset(); pacer.reset(); vblank_clock.reset();
    presenting_flip = 0; presenting_guest = false;
    cpu_instructions = cpu_blocks = cpu_elapsed_ns = 0;
    renderer_alive = false;
    renderer_started = false;
    previous = active_since = Clock::now();
    const auto epoch = std::chrono::duration_cast<std::chrono::nanoseconds>(previous.time_since_epoch()).count();
    checkpoint_epoch_ns.store(epoch > 0 ? static_cast<uint64_t>(epoch) : 0, std::memory_order_release);
    video_checkpoint_recorded.store(false, std::memory_order_release);
#if NWVITA_DIAGNOSTIC_CHECKPOINTS
    checkpoint_cpu_start_ns.store(process_cpu_now().value_or(UINT64_MAX), std::memory_order_release);
#endif
    active_ns = previous_active_ns = previous_guest = previous_present = previous_cpu_ns = 0;
    previous_guest_time = previous_present_time = 0;
    rates = {};
    running = paused = false;
    gate.reset();
}
std::optional<uint64_t> RuntimeState::record_first_video_frame() {
    const auto epoch = checkpoint_epoch_ns.load(std::memory_order_acquire);
    if (!epoch || video_checkpoint_recorded.load(std::memory_order_relaxed)) return std::nullopt;
    bool expected = false;
    if (!video_checkpoint_recorded.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) return std::nullopt;
    const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
    if (now < 0 || static_cast<uint64_t>(now) < epoch) return std::nullopt;
    return static_cast<uint64_t>(now) - epoch;
}
std::optional<uint64_t> RuntimeState::process_cpu_since_launch() const {
#if NWVITA_DIAGNOSTIC_CHECKPOINTS
    const auto start = checkpoint_cpu_start_ns.load(std::memory_order_acquire);
    if (start == UINT64_MAX) return std::nullopt;
    const auto current = process_cpu_now();
    if (current && *current >= start) return *current - start;
#endif
    return std::nullopt;
}
void RuntimeState::begin_rate_window(Clock::time_point now) {
    previous = now;
    previous_active_ns = active_ns;
    uint64_t ignored = 0;
    guest_stamp.read(previous_guest, ignored);
    present_stamp.read(previous_present, ignored);
    previous_guest_time = previous_present_time = 0;
    previous_cpu_ns = cpu_elapsed_ns.load(std::memory_order_relaxed);
    rates = {};
}
void RuntimeState::set_active(bool value) {
    {
        const std::lock_guard lock(sampling);
        const auto now = Clock::now();
        if (running && !paused) active_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(now - active_since).count();
        if (running != value) begin_rate_window(now);
        running = value; active_since = now;
    }
    gate.set_active(value);
}
void RuntimeState::set_paused(bool value) {
    {
        const std::lock_guard lock(sampling);
        const auto now = Clock::now();
        if (running && !paused) active_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(now - active_since).count();
        if (paused != value) begin_rate_window(now);
        paused = value; active_since = now;
    }
    gate.set_paused(value);
}
NWOfficialRuntimeMetrics RuntimeState::snapshot() {
    const std::lock_guard lock(sampling);
    const auto now = Clock::now();
    const uint64_t active = active_ns + ((running && !paused)
        ? std::chrono::duration_cast<std::chrono::nanoseconds>(now - active_since).count() : 0);
    NWOfficialRuntimeMetrics result{};
    result.struct_size = sizeof(result); result.abi_version = NW_OFFICIAL_ABI_VERSION;
    result.guest_frame_submissions = guest_frames.load(std::memory_order_relaxed);
    result.host_presents = presents.load(std::memory_order_relaxed);
    result.completed_gpu_batches = batches.load(std::memory_order_relaxed);
    result.guest_vblank_ticks = vblanks.load(std::memory_order_relaxed);
    result.cpu_completed_instructions = cpu_instructions.load(std::memory_order_relaxed);
    result.cpu_completed_blocks = cpu_blocks.load(std::memory_order_relaxed);
    result.cpu_backend_elapsed_ns = cpu_elapsed_ns.load(std::memory_order_relaxed);
    result.active_elapsed_ns = active;
    const auto interval = now - previous;
    if (running && !paused && interval >= std::chrono::seconds(1)) {
        const auto active_delta = active - previous_active_ns;
        rates.interval_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(interval).count();
        uint64_t guest_count = 0, guest_time = 0, present_count = 0, present_time = 0;
        guest_stamp.read(guest_count, guest_time);
        present_stamp.read(present_count, present_time);
        const uint64_t stamp = stamp_now();
        rates.guest_fps = stamp_rate(guest_count - previous_guest, previous_guest_time, guest_time, stamp, active_delta);
        rates.cpu_cores = (result.cpu_backend_elapsed_ns - previous_cpu_ns) / static_cast<double>(active_delta);
        rates.present_fps = stamp_rate(present_count - previous_present, previous_present_time, present_time, stamp, rates.interval_ns);
        previous = now;
        previous_active_ns = active;
        previous_guest = guest_count; previous_guest_time = guest_time;
        previous_present = present_count; previous_present_time = present_time;
        previous_cpu_ns = result.cpu_backend_elapsed_ns;
    }
    result.sample_interval_ns = rates.interval_ns;
    result.guest_submission_fps = rates.guest_fps;
    result.host_present_fps = rates.present_fps;
    result.cpu_backend_cores = rates.cpu_cores;
    result.renderer_thread_alive = renderer_alive.load(std::memory_order_relaxed);
    result.cpu_counters_available = cpu_available.load(std::memory_order_relaxed);
    result.system_speed_available = 0;
    result.paused = paused;
    return result;
}
}
