// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include <boost/heap/fibonacci_heap.hpp>

#include "common/common_types.h"
#include "common/thread.h"
#include "common/cpu_features.h"

namespace Core::Timing {

/// A callback that may be scheduled for a particular core timing event.
using TimedCallback = std::function<std::optional<std::chrono::nanoseconds>(
    s64 time, std::chrono::nanoseconds ns_late)>;

/// Contains the characteristics of a particular event.
struct EventType {
    explicit EventType(TimedCallback&& callback_, std::string&& name_)
        : callback{std::move(callback_)}, name{std::move(name_)}, sequence_number{0} {}

    /// The event's callback function.
    TimedCallback callback;
    /// A pointer to the name of the event.
    const std::string name;
    /// A monotonic sequence number, incremented when this event is
    /// changed externally.
    size_t sequence_number;
};

enum class UnscheduleEventType {
    Wait,
    NoWait,
};

/**
 * This is a system to schedule events into the emulated machine's future. Time is measured
 * in main CPU clock cycles.
 *
 * To schedule an event, you first have to register its type. This is where you pass in the
 * callback. You then schedule events using the type ID you get back.
 *
 * The s64 ns_late that the callbacks get is how many ns late it was.
 * So to schedule a new event on a regular basis:
 * inside callback:
 *   ScheduleEvent(period_in_ns - ns_late, callback, "whatever")
 */
class CoreTiming {
public:
    CoreTiming();
    ~CoreTiming();

    CoreTiming(const CoreTiming&) = delete;
    CoreTiming(CoreTiming&&) = delete;

    CoreTiming& operator=(const CoreTiming&) = delete;
    CoreTiming& operator=(CoreTiming&&) = delete;

    /// CoreTiming begins at the boundary of timing slice -1. An initial call to Advance() is
    /// required to end slice - 1 and start slice 0 before the first cycle of code is executed.
    void Initialize(std::function<void()>&& on_thread_init_);

    /// Clear all pending events. This should ONLY be done on exit.
    void ClearPendingEvents();

    /// Sets if emulation is multicore or single core, must be set before Initialize
    void SetGuestTimeFollowsCpu(bool enable) {
        guest_time_follows_cpu = enable;
    }

    static constexpr u64 instruction_count_mask = (u64{1} << 48) - 1;
    void BeginGuestRun(std::size_t core, const u64* counter);
    void EndGuestRun(std::size_t core);

    u64 RetiredInstructions(std::size_t core) const {
        return core < max_tracked_cores ? retired[core].total.load(std::memory_order_relaxed) : 0;
    }

    struct Naps {
        u64 ns;
        u64 over_1ms;
        u64 longest_ns;
        u64 awake_before_ns;
    };
    void RecordNap(std::size_t core, u64 ns, u64 awake_before_ns) {
        if (core < max_tracked_cores) {
            auto& n = naps[core];
            n.ns.fetch_add(ns, std::memory_order_relaxed);
            n.awake_before_ns.store(awake_before_ns, std::memory_order_relaxed);
            if (ns > 1'000'000) {
                n.over_1ms.fetch_add(1, std::memory_order_relaxed);
            }
            if (ns > n.longest_ns.load(std::memory_order_relaxed)) {
                n.longest_ns.store(ns, std::memory_order_relaxed);
            }
        }
    }
    Naps TakeNaps(std::size_t core) {
        if (core >= max_tracked_cores) {
            return {};
        }
        auto& n = naps[core];
        return {n.ns.load(std::memory_order_relaxed), n.over_1ms.load(std::memory_order_relaxed),
                n.longest_ns.exchange(0, std::memory_order_relaxed),
                n.awake_before_ns.load(std::memory_order_relaxed)};
    }

    void SetMulticore(bool is_multicore_) {
        is_multicore = is_multicore_;
    }

    /// Pauses/Unpauses the execution of the timer thread.
    void Pause(bool is_paused);

    /// Pauses/Unpauses the execution of the timer thread and waits until paused.
    void SyncPause(bool is_paused);

    void HoldGuestTime();

    std::chrono::nanoseconds ReleaseGuestTime();

    /// Checks if core timing is running.
    bool IsRunning() const;

    /// Checks if the timer thread has started.
    bool HasStarted() const {
        return has_started;
    }

    /// Checks if there are any pending time events.
    bool HasPendingEvents() const;

    /// Schedules an event in core timing
    void ScheduleEvent(std::chrono::nanoseconds ns_into_future,
                       const std::shared_ptr<EventType>& event_type, bool absolute_time = false);

    /// Schedules an event which will automatically re-schedule itself with the given time, until
    /// unscheduled
    void ScheduleLoopingEvent(std::chrono::nanoseconds start_time,
                              std::chrono::nanoseconds resched_time,
                              const std::shared_ptr<EventType>& event_type,
                              bool absolute_time = false);

    void UnscheduleEvent(const std::shared_ptr<EventType>& event_type,
                         UnscheduleEventType type = UnscheduleEventType::Wait);

    void AddTicks(u64 ticks_to_add);

    void ResetTicks();

    void Idle();

    s64 GetDowncount() const noexcept {
        return downcount;
    }

    /// Returns the current CNTPCT tick value.
    u64 GetClockTicks() const;

    void ShiftGuestTime(s64 delta_ns);

    /// Returns the current GPU tick value.
    u64 GetGPUTicks() const;

    [[nodiscard]] std::chrono::microseconds GetGlobalTimeUs() const noexcept;
    [[nodiscard]] std::chrono::nanoseconds GetGlobalTimeNs() const noexcept;

    /// Checks for events manually and returns time in nanoseconds for next event, threadsafe.
    std::optional<s64> Advance();

#ifdef _WIN32
    void SetTimerResolutionNs(std::chrono::nanoseconds ns);
#endif

    struct Event;

    void Reset();

    using heap_t = boost::heap::fibonacci_heap<CoreTiming::Event, boost::heap::compare<std::greater<>>>;
    heap_t event_queue;
    s64 global_timer = 0;
    s64 sleeping_until = std::numeric_limits<s64>::min();
#ifdef _WIN32
    s64 timer_resolution_ns;
#endif
    u64 event_fifo_id = 0;
    s64 pause_end_time{};
    /// Cycle timing
    u64 cpu_ticks{};
    s64 downcount{};
    Common::Event event{};
    Common::Event pause_event{};
    std::function<void()> on_thread_init{};
    std::jthread timer_thread;
    mutable std::mutex basic_lock;
    std::mutex advance_lock;
    std::atomic<bool> paused{};
    std::atomic<bool> paused_set{};
    std::atomic<bool> wait_set{};
    std::atomic<bool> has_started{};
    bool is_multicore{};

    s64 RunningTimeNs() const;

    s64 GuestTimeNs() const;

    static constexpr s64 holding = std::numeric_limits<s64>::min();
    static constexpr s64 not_held = std::numeric_limits<s64>::min();
    std::atomic<s64> guest_offset_ns{0};
    std::atomic<s64> held_time_ns{not_held};
    s64 offset_before_hold_ns{};

    struct CoreRun {
        std::atomic<const u64*> counter{nullptr};
        std::atomic<s64> start_ns{};
        std::atomic<u64> start_count{};
        std::atomic<u64> seen_count{};
        std::atomic<s64> seen_wall_ns{};
    };
    static constexpr std::size_t max_tracked_cores = 4;
    std::array<CoreRun, max_tracked_cores> core_runs{};

#if defined(__APPLE__) && defined(__aarch64__)
    struct alignas(128) CoreRetired {
#else
    struct CoreRetired {
#endif
        const u64* counter{};
        u64 start{};
        std::atomic<u64> total{};
    };
    std::array<CoreRetired, max_tracked_cores> retired{};
#if defined(__APPLE__) && defined(__aarch64__)
    struct alignas(128) CoreNaps {
#else
    struct CoreNaps {
#endif
        std::atomic<u64> ns{};
        std::atomic<u64> over_1ms{};
        std::atomic<u64> longest_ns{};
        std::atomic<u64> awake_before_ns{};
    };
    std::array<CoreNaps, max_tracked_cores> naps{};
    mutable std::atomic<s64> held_back_ns{0};
    mutable std::atomic<s64> last_guest_ns{0};
    bool guest_time_follows_cpu{};
};

/// Creates a core timing event with the given name and callback.
///
/// @param name     The name of the core timing event to create.
/// @param callback The callback to execute for the event.
///
/// @returns An EventType instance representing the created event.
///
std::shared_ptr<EventType> CreateEvent(std::string name, TimedCallback&& callback);

} // namespace Core::Timing
