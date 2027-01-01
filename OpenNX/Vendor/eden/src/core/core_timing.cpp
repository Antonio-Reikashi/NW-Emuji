// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <limits>
#include <mutex>
#include <string>
#include <tuple>
#include <boost/container/small_vector.hpp>
#include "common/cpu_features.h"
#include "common/cpu_features.h"

#ifdef _WIN32
#include "common/windows/timer_resolution.h"
#endif

#include "common/settings.h"
#include "core/core_timing.h"
#include "core/hardware_properties.h"

namespace Core::Timing {

constexpr s64 MAX_SLICE_LENGTH = 10000;

constexpr u32 CPU_CLOCK_BASE_MHZ = 1020;
constexpr u32 CPU_CLOCK_BOOST_MHZ = 1734;
constexpr u32 CPU_CLOCK_OVERCLOCK_MHZ = 2040;

constexpr u32 CpuClockTargetMhz(Settings::CpuClock clock) {
    switch (clock) {
    case Settings::CpuClock::Boost:
        return CPU_CLOCK_BOOST_MHZ;
    case Settings::CpuClock::Overclock:
        return CPU_CLOCK_OVERCLOCK_MHZ;
    default:
        return CPU_CLOCK_BASE_MHZ;
    }
}

std::shared_ptr<EventType> CreateEvent(std::string name, TimedCallback&& callback) {
    return std::make_shared<EventType>(std::move(callback), std::move(name));
}

struct CoreTiming::Event {
    s64 time;
    u64 fifo_order;
    std::weak_ptr<EventType> type;
    s64 reschedule_time;
    heap_t::handle_type handle{};

    // Sort by time, unless the times are the same, in which case sort by
    // the order added to the queue
    friend bool operator>(const Event& left, const Event& right) {
        return std::tie(left.time, left.fifo_order) > std::tie(right.time, right.fifo_order);
    }

    friend bool operator<(const Event& left, const Event& right) {
        return std::tie(left.time, left.fifo_order) < std::tie(right.time, right.fifo_order);
    }
};

CoreTiming::CoreTiming() = default;
CoreTiming::~CoreTiming() {
    Reset();
}

void CoreTiming::Initialize(std::function<void()>&& on_thread_init_) {
    Reset();
    on_thread_init = std::move(on_thread_init_);
    event_fifo_id = 0;
    cpu_ticks = 0;
    if (is_multicore) {
        timer_thread = std::jthread([this](std::stop_token stop_token) {
            Common::SetCurrentThreadName("HostTiming");
            Common::SetCurrentThreadPriority(Common::ThreadPriority::VeryHigh);
            Common::SetCurrentThreadToPerformanceCores();
            on_thread_init();
            has_started = true;

            // base frequency in MHz: 1ns (10^-9) = 1GHz (10^9)
            while (!stop_token.stop_requested()) {
                while (!paused && !stop_token.stop_requested()) {
                    paused_set = false;
                    if (auto const next_time = Advance(); next_time) {
                        // There are more events left in the queue, wait until the next event.
                        auto const wait_time = *next_time - GetGlobalTimeNs().count();
                        if (wait_time > 0) {
                            event.WaitFor(std::chrono::nanoseconds(wait_time));
                        }
                    } else {
                        // Queue is empty, wait until another event is scheduled and signals us to
                        // continue.
                        wait_set = true;
                        event.Wait();
                    }
                    wait_set = false;
                }
                paused_set = true;
                pause_event.Wait();
            }
        });
    }
}

void CoreTiming::ClearPendingEvents() {
    std::scoped_lock lock{advance_lock, basic_lock};
    event_queue.clear();
    event.Set();
}

void CoreTiming::Pause(bool is_paused) {
    paused = is_paused;
    pause_event.Set();

    if (!is_paused) {
        pause_end_time = GetGlobalTimeNs().count();
    }
}

void CoreTiming::SyncPause(bool is_paused) {
    if (is_paused == paused && paused_set == paused) {
        return;
    }

    Pause(is_paused);
    if (timer_thread.joinable()) {
        if (!is_paused) {
            pause_event.Set();
        }
        event.Set();
        while (paused_set != is_paused)
            ;
    }

    if (!is_paused) {
        pause_end_time = GetGlobalTimeNs().count();
    }
}

void CoreTiming::HoldGuestTime() {
    const s64 offset = guest_offset_ns.exchange(holding, std::memory_order_acq_rel);
    if (offset == holding) {
        return;
    }
    offset_before_hold_ns = offset;
    held_time_ns.store(Common::g_wall_clock.GetTimeNS().count() + offset,
                       std::memory_order_release);
}

std::chrono::nanoseconds CoreTiming::ReleaseGuestTime() {
    const s64 held = held_time_ns.exchange(not_held, std::memory_order_acquire);
    if (held == not_held) {
        return std::chrono::nanoseconds{0};
    }
    const s64 offset = held - Common::g_wall_clock.GetTimeNS().count();
    guest_offset_ns.store(offset, std::memory_order_release);
    return std::chrono::nanoseconds{offset_before_hold_ns - offset};
}

bool CoreTiming::IsRunning() const {
    return !paused_set;
}

bool CoreTiming::HasPendingEvents() const {
    std::scoped_lock lock{basic_lock};
    return !(wait_set && event_queue.empty());
}

void CoreTiming::ScheduleEvent(std::chrono::nanoseconds ns_into_future,
                               const std::shared_ptr<EventType>& event_type, bool absolute_time) {
    bool wake;
    {
        std::scoped_lock scope{basic_lock};
        const auto next_time{absolute_time ? ns_into_future : GetGlobalTimeNs() + ns_into_future};

        auto h{event_queue.emplace(Event{next_time.count(), event_fifo_id++, event_type, 0})};
        (*h).handle = h;
        wake = next_time.count() < sleeping_until;
    }

    if (wake) {
        event.Set();
    }
}

void CoreTiming::ScheduleLoopingEvent(std::chrono::nanoseconds start_time,
                                      std::chrono::nanoseconds resched_time,
                                      const std::shared_ptr<EventType>& event_type,
                                      bool absolute_time) {
    bool wake;
    {
        std::scoped_lock scope{basic_lock};
        const auto next_time{absolute_time ? start_time : GetGlobalTimeNs() + start_time};

        auto h{event_queue.emplace(
            Event{next_time.count(), event_fifo_id++, event_type, resched_time.count()})};
        (*h).handle = h;
        wake = next_time.count() < sleeping_until;
    }

    if (wake) {
        event.Set();
    }
}

void CoreTiming::UnscheduleEvent(const std::shared_ptr<EventType>& event_type,
                                 UnscheduleEventType type) {
    {
        std::scoped_lock lk{basic_lock};

        boost::container::small_vector<heap_t::handle_type, 8> to_remove;
        for (auto itr = event_queue.begin(); itr != event_queue.end(); itr++) {
            const Event& e = *itr;
            if (!e.type.owner_before(event_type) && !event_type.owner_before(e.type)) {
                to_remove.push_back(itr->handle);
            }
        }

        for (auto& h : to_remove) {
            event_queue.erase(h);
        }

        event_type->sequence_number++;
    }

    // Force any in-progress events to finish
    if (type == UnscheduleEventType::Wait) {
        std::scoped_lock lk{advance_lock};
    }
}

static u64 GetNextTickCount(u64 next_ticks) {
    if (Settings::values.use_custom_cpu_ticks.GetValue()) {
        return Settings::values.cpu_ticks.GetValue();
    }
    return next_ticks;
}

void CoreTiming::AddTicks(u64 ticks_to_add) {
    const u64 ticks = GetNextTickCount(ticks_to_add);
    cpu_ticks += ticks;
    downcount -= static_cast<s64>(ticks);
}

void CoreTiming::Idle() {
    AddTicks(1000U);
}

void CoreTiming::ResetTicks() {
    downcount = MAX_SLICE_LENGTH;
}

s64 CoreTiming::RunningTimeNs() const {
    while (true) {
        const s64 offset = guest_offset_ns.load(std::memory_order_acquire);
        if (offset == holding) {
            if (const s64 held = held_time_ns.load(std::memory_order_acquire); held != not_held) {
                return held;
            }
            continue;
        }
        const s64 wall = Common::g_wall_clock.GetTimeNS().count();
        if (guest_offset_ns.load(std::memory_order_acquire) == offset) {
            return wall + offset;
        }
    }
}

s64 CoreTiming::GuestTimeNs() const {
    const s64 wall = RunningTimeNs();
    s64 guest = wall - held_back_ns.load(std::memory_order_acquire);
    if (guest_time_follows_cpu) {
        constexpr s64 stalled_after_ns = 1'000'000;
        constexpr s64 allowed_lag_ns = 25'000'000;
        s64 limit = std::numeric_limits<s64>::max();
        for (const CoreRun& run : core_runs) {
            const u64* const counter = run.counter.load(std::memory_order_acquire);
            if (counter == nullptr) {
                continue;
            }
            const u64 count = __atomic_load_n(counter, __ATOMIC_RELAXED) & instruction_count_mask;
            auto& mutable_run = const_cast<CoreRun&>(run);
            if (count != run.seen_count.load(std::memory_order_relaxed)) {
                mutable_run.seen_count.store(count, std::memory_order_relaxed);
                mutable_run.seen_wall_ns.store(wall, std::memory_order_relaxed);
            } else if (wall - run.seen_wall_ns.load(std::memory_order_relaxed) > stalled_after_ns) {
                continue;
            }
            const u64 executed = (count - run.start_count.load(std::memory_order_relaxed)) & instruction_count_mask;
            limit = std::min(limit, run.start_ns.load(std::memory_order_relaxed) +
                                        static_cast<s64>(Common::WallClock::CPUTickToNS(executed)) + allowed_lag_ns);
        }
        if (guest > limit) {
            s64 held = held_back_ns.load(std::memory_order_relaxed);
            while (wall - held > limit && !held_back_ns.compare_exchange_weak(held, wall - limit)) {
            }
            guest = wall - held_back_ns.load(std::memory_order_acquire);
        }
    }
    s64 last = last_guest_ns.load(std::memory_order_relaxed);
    while (guest > last && !last_guest_ns.compare_exchange_weak(last, guest)) {
    }
    return std::max(guest, last);
}

void CoreTiming::BeginGuestRun(std::size_t core, const u64* counter) {
    if (counter != nullptr && core < max_tracked_cores) {
        retired[core].counter = counter;
        retired[core].start = __atomic_load_n(counter, __ATOMIC_RELAXED);
    }
    if (!guest_time_follows_cpu || !is_multicore || counter == nullptr || core >= max_tracked_cores) {
        return;
    }
    CoreRun& run = core_runs[core];
    const u64 count = __atomic_load_n(counter, __ATOMIC_RELAXED) & instruction_count_mask;
    run.start_ns.store(GuestTimeNs(), std::memory_order_relaxed);
    run.start_count.store(count, std::memory_order_relaxed);
    run.seen_count.store(count, std::memory_order_relaxed);
    run.seen_wall_ns.store(RunningTimeNs(), std::memory_order_relaxed);
    run.counter.store(counter, std::memory_order_release);
}

void CoreTiming::EndGuestRun(std::size_t core) {
    if (core < max_tracked_cores) {
        if (CoreRetired& r = retired[core]; r.counter != nullptr) {
            r.total.fetch_add((__atomic_load_n(r.counter, __ATOMIC_RELAXED) - r.start) & instruction_count_mask,
                              std::memory_order_relaxed);
            r.counter = nullptr;
        }
        if (guest_time_follows_cpu && is_multicore) {
            core_runs[core].counter.store(nullptr, std::memory_order_release);
        }
    }
}

void CoreTiming::ShiftGuestTime(s64 delta_ns) {
    {
        std::scoped_lock lock{advance_lock, basic_lock};
        if (guest_offset_ns.load(std::memory_order_acquire) == holding) {
            held_time_ns.fetch_add(delta_ns, std::memory_order_acq_rel);
            offset_before_hold_ns += delta_ns;
        } else {
            guest_offset_ns.fetch_add(delta_ns, std::memory_order_acq_rel);
        }
        last_guest_ns.fetch_add(delta_ns, std::memory_order_acq_rel);
        for (auto& run : core_runs) {
            run.start_ns.fetch_add(delta_ns, std::memory_order_relaxed);
        }
        std::vector<heap_t::handle_type> handles;
        for (auto it = event_queue.begin(); it != event_queue.end(); ++it) {
            handles.push_back(it->handle);
        }
        for (auto& h : handles) {
            Event e = *h;
            e.time += delta_ns;
            event_queue.update(h, e);
        }
        global_timer += delta_ns;
        pause_end_time += delta_ns;
        sleeping_until = std::numeric_limits<s64>::min();
    }
    event.Set();
}

u64 CoreTiming::GetClockTicks() const {
    u64 fres = !is_multicore ? Common::WallClock::CPUTickToCNTPCT(cpu_ticks)
             : Common::WallClock::NSToCNTPCT(u64(guest_time_follows_cpu ? GuestTimeNs() : RunningTimeNs()));
    if (const u32 target = CpuClockTargetMhz(Settings::values.cpu_clock.GetValue());
        target != CPU_CLOCK_BASE_MHZ) {
        fres = fres * target / CPU_CLOCK_BASE_MHZ;
    }
    if (::Settings::values.sync_core_speed.GetValue()) {
        auto const ticks = f64(fres);
        auto const speed_limit = f64(Settings::SpeedLimit()) * 0.01;
        return u64(ticks / speed_limit);
    }
    return fres;
}

u64 CoreTiming::GetGPUTicks() const {
    return is_multicore
        ? Common::WallClock::NSToGPUTick(u64(guest_time_follows_cpu ? GuestTimeNs() : RunningTimeNs()))
        : Common::WallClock::CPUTickToGPUTick(cpu_ticks);
}

std::optional<s64> CoreTiming::Advance() {
    std::scoped_lock lock{advance_lock, basic_lock};
    sleeping_until = std::numeric_limits<s64>::min();
    global_timer = GetGlobalTimeNs().count();

    while (!event_queue.empty() && event_queue.top().time <= global_timer) {
        const Event& evt = event_queue.top();

        if (const auto event_type{evt.type.lock()}) {
            const auto evt_time = evt.time;
            const auto evt_sequence_num = event_type->sequence_number;

            if (evt.reschedule_time == 0) {
                event_queue.pop();

                basic_lock.unlock();

                event_type->callback(
                    evt_time, std::chrono::nanoseconds{GetGlobalTimeNs().count() - evt_time});

                basic_lock.lock();
            } else {
                basic_lock.unlock();

                const auto new_schedule_time{event_type->callback(
                    evt_time, std::chrono::nanoseconds{GetGlobalTimeNs().count() - evt_time})};

                basic_lock.lock();

                if (evt_sequence_num != event_type->sequence_number) {
                    // Heap handle is invalidated after external modification.
                    continue;
                }

                const auto next_schedule_time{new_schedule_time.has_value()
                                                  ? new_schedule_time.value().count()
                                                  : evt.reschedule_time};

                // If this event was scheduled into a pause, its time now is going to be way
                // behind. Re-set this event to continue from the end of the pause.
                auto next_time{evt.time + next_schedule_time};
                if (evt.time < pause_end_time) {
                    next_time = pause_end_time + next_schedule_time;
                }

                event_queue.update(evt.handle, Event{next_time, event_fifo_id++, evt.type,
                                                     next_schedule_time, evt.handle});
            }
        }

        global_timer = GetGlobalTimeNs().count();
    }

    if (!event_queue.empty()) {
        sleeping_until = event_queue.top().time;
        return sleeping_until;
    } else {
        sleeping_until = std::numeric_limits<s64>::max();
        return std::nullopt;
    }
}

void CoreTiming::Reset() {
    paused = true;
    if (timer_thread.joinable()) {
        timer_thread.request_stop();
    }
    pause_event.Set();
    event.Set();
    if (timer_thread.joinable()) {
        timer_thread.join();
    }
    has_started = false;
}

/// @brief Returns current time in nanoseconds.
std::chrono::nanoseconds CoreTiming::GetGlobalTimeNs() const noexcept {
    return is_multicore
        ? std::chrono::nanoseconds{guest_time_follows_cpu ? GuestTimeNs() : RunningTimeNs()}
        : std::chrono::nanoseconds{Common::WallClock::CPUTickToNS(cpu_ticks)};
}

/// @brief Returns current time in microseconds.
std::chrono::microseconds CoreTiming::GetGlobalTimeUs() const noexcept {
    return is_multicore
        ? std::chrono::microseconds{(guest_time_follows_cpu ? GuestTimeNs() : RunningTimeNs()) / 1000}
        : std::chrono::microseconds{Common::WallClock::CPUTickToUS(cpu_ticks)};
}

#ifdef _WIN32
void CoreTiming::SetTimerResolutionNs(std::chrono::nanoseconds ns) {
    timer_resolution_ns = ns.count();
}
#endif

} // namespace Core::Timing
