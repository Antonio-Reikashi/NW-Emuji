/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2019 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/base/clock.h"

#include <atomic>
#include <cmath>
#include <mutex>

#include "xenia/base/assert.h"
#include "xenia/base/math.h"
#include "xenia/base/mutex.h"

#if defined(_WIN32)

#include "xenia/base/platform_win.h"

#endif

DEFINE_bool(clock_no_scaling, false,
            "Disable scaling code. Time management and locking is bypassed. "
            "Guest system time is directly pulled from host.",
            "CPU");
DEFINE_bool(clock_source_raw, false,
            "On x64, Use the RDTSC instruction as the time source. Requires "
            "invariant TSC. "
            "On a64, Use the CNTVCT_EL0 register as the time source",
            "CPU");

namespace xe {

// Time scalar applied to all time operations.
std::atomic<double> guest_time_scalar_ = 1.0;
std::atomic<int64_t> guest_time_gain_ns_ = 0;
uint64_t guest_time_scalar_set_tick_ = 0;
// Tick frequency of guest.
uint64_t guest_tick_frequency_ = Clock::host_tick_frequency_platform();
// Base FILETIME of the guest system from app start.
uint64_t guest_system_time_base_ = Clock::QueryHostSystemTime();

std::pair<uint64_t, uint64_t> guest_system_time_ratio_ =
    []() -> std::pair<uint64_t, uint64_t> {
  std::pair<uint64_t, uint64_t> frac(uint64_t(10000000), guest_tick_frequency_);
  reduce_fraction(frac);
  return frac;
}();

using tick_mutex_type = std::mutex;

static tick_mutex_type tick_mutex_;

static std::atomic<uint32_t> anchor_sequence_{0};
static std::atomic<uint64_t> anchor_host_{Clock::QueryHostTickCount()};
static std::atomic<uint64_t> anchor_guest_{0};
static std::atomic<uint64_t> tick_ratio_first_{1};
static std::atomic<uint64_t> tick_ratio_second_{1};
alignas(8) static uint64_t published_guest_tick_count_ = 0;

static uint64_t GuestTicksAt(uint64_t host_tick, uint64_t anchor_host,
                             uint64_t anchor_guest, uint64_t first,
                             uint64_t second) {
  const uint64_t delta = host_tick > anchor_host ? host_tick - anchor_host : 0;
  return anchor_guest + delta / second * first + delta % second * first / second;
}

static uint64_t GuestTicksLocked(uint64_t host_tick) {
  return GuestTicksAt(host_tick, anchor_host_.load(std::memory_order_relaxed),
                      anchor_guest_.load(std::memory_order_relaxed),
                      tick_ratio_first_.load(std::memory_order_relaxed),
                      tick_ratio_second_.load(std::memory_order_relaxed));
}

static void MoveAnchorLocked(uint64_t host_tick, uint64_t guest_tick,
                             std::pair<uint64_t, uint64_t> ratio) {
  const uint32_t sequence = anchor_sequence_.load(std::memory_order_relaxed);
  anchor_sequence_.store(sequence + 1, std::memory_order_relaxed);
  std::atomic_thread_fence(std::memory_order_release);
  anchor_host_.store(host_tick, std::memory_order_relaxed);
  anchor_guest_.store(guest_tick, std::memory_order_relaxed);
  tick_ratio_first_.store(ratio.first, std::memory_order_relaxed);
  tick_ratio_second_.store(ratio.second, std::memory_order_relaxed);
  anchor_sequence_.store(sequence + 2, std::memory_order_release);
}

static int64_t GuestTimeGainNsAt(uint64_t host_tick) {
  const double since = double(host_tick - guest_time_scalar_set_tick_) * 1e9 /
                       double(Clock::QueryHostTickFrequency());
  return guest_time_gain_ns_.load() +
         int64_t(since * (guest_time_scalar_.load() - 1.0));
}

static int64_t GuestTimeGainNs() {
  if (guest_time_scalar_.load(std::memory_order_acquire) == 1.0) {
    return guest_time_gain_ns_.load(std::memory_order_acquire);
  }
  std::lock_guard<tick_mutex_type> lock(tick_mutex_);
  return GuestTimeGainNsAt(Clock::QueryHostTickCount());
}

static void RecomputeGuestSystemTimeRatio() {
  std::pair<uint64_t, uint64_t> frac(uint64_t(10000000), guest_tick_frequency_);
  reduce_fraction(frac);
  std::lock_guard<tick_mutex_type> lock(tick_mutex_);
  guest_system_time_ratio_ = frac;
}

void RecomputeGuestTickScalar() {
  // Create a rational number with numerator (first) and denominator (second)
  auto frac =
      std::make_pair(guest_tick_frequency_, Clock::QueryHostTickFrequency());
  // Doing it this way ensures we don't mess up our frequency scaling and
  // precisely controls the precision the guest_time_scalar_ can have.
  if (guest_time_scalar_ > 1.0) {
    frac.first *= static_cast<uint64_t>(guest_time_scalar_.load() * 10.0);
    frac.second *= 10;
  } else {
    frac.first *= 10;
    frac.second *= static_cast<uint64_t>(10.0 / guest_time_scalar_.load());
  }
  // Keep this a rational calculation and reduce the fraction
  reduce_fraction(frac);

  std::lock_guard<tick_mutex_type> lock(tick_mutex_);
  const uint64_t host_tick = Clock::QueryHostTickCount();
  MoveAnchorLocked(host_tick, GuestTicksLocked(host_tick), frac);
}

uint64_t UpdateGuestClock() {
  if (cvars::clock_no_scaling) {
    // Nothing to update, calculate on the fly
    return Clock::QueryHostTickCount() *
           tick_ratio_first_.load(std::memory_order_relaxed) /
           tick_ratio_second_.load(std::memory_order_relaxed);
  }
  while (true) {
    const uint32_t sequence = anchor_sequence_.load(std::memory_order_acquire);
    if (sequence & 1) {
      continue;
    }
    const uint64_t anchor_host = anchor_host_.load(std::memory_order_relaxed);
    const uint64_t anchor_guest = anchor_guest_.load(std::memory_order_relaxed);
    const uint64_t first = tick_ratio_first_.load(std::memory_order_relaxed);
    const uint64_t second = tick_ratio_second_.load(std::memory_order_relaxed);
    const uint64_t host_tick = Clock::QueryHostTickCount();
    std::atomic_thread_fence(std::memory_order_acquire);
    if (anchor_sequence_.load(std::memory_order_relaxed) == sequence) {
      const uint64_t ticks =
          GuestTicksAt(host_tick, anchor_host, anchor_guest, first, second);
#if !defined(XE_NO_JIT)
      std::atomic_ref<uint64_t>(published_guest_tick_count_)
          .store(ticks, std::memory_order_relaxed);
#endif
      return ticks;
    }
  }
}

// Offset of the current guest system file time relative to the guest base time.
inline uint64_t QueryGuestSystemTimeOffset() {
  if (cvars::clock_no_scaling) {
    return Clock::QueryHostSystemTime() - guest_system_time_base_;
  }

  auto guest_tick_count = UpdateGuestClock();

  return guest_tick_count * guest_system_time_ratio_.first /
         guest_system_time_ratio_.second;
}
uint64_t Clock::QueryHostTickFrequency() {
#if XE_CLOCK_RAW_AVAILABLE
  if (cvars::clock_source_raw) {
    return host_tick_frequency_raw();
  }
#endif
  return host_tick_frequency_platform();
}
uint64_t Clock::QueryHostTickCount() {
#if XE_CLOCK_RAW_AVAILABLE
  if (cvars::clock_source_raw) {
    return host_tick_count_raw();
  }
#endif
  return host_tick_count_platform();
}

double Clock::guest_time_scalar() { return guest_time_scalar_; }

void Clock::set_guest_time_scalar(double scalar) {
  if (cvars::clock_no_scaling) {
    return;
  }

  if (scalar == guest_time_scalar_.load()) {
    RecomputeGuestTickScalar();
    return;
  }
  {
    std::lock_guard<tick_mutex_type> lock(tick_mutex_);
    const uint64_t host_tick = QueryHostTickCount();
    guest_time_gain_ns_.store(GuestTimeGainNsAt(host_tick),
                              std::memory_order_release);
    guest_time_scalar_set_tick_ = host_tick;
    guest_time_scalar_.store(scalar, std::memory_order_release);
  }
  RecomputeGuestTickScalar();
}

uint64_t Clock::QueryWaitUptimeMillis() {
  return QueryHostUptimeMillis() + uint64_t(GuestTimeGainNs() / 1000000);
}

int64_t Clock::WaitNanosUntil(uint64_t deadline_ms) {
  const uint64_t now = QueryWaitUptimeMillis();
  if (deadline_ms <= now) {
    return 0;
  }
  const double scalar = guest_time_scalar_.load();
  const int64_t ns = int64_t(std::min<uint64_t>(deadline_ms - now, 1u << 30)) *
                     1000000;
  return scalar == 1.0 ? ns : std::max<int64_t>(int64_t(ns / scalar), 1);
}

std::pair<uint64_t, uint64_t> Clock::guest_tick_ratio() {
  std::lock_guard<tick_mutex_type> lock(tick_mutex_);
  return {tick_ratio_first_.load(std::memory_order_relaxed),
          tick_ratio_second_.load(std::memory_order_relaxed)};
}

uint64_t Clock::guest_tick_frequency() { return guest_tick_frequency_; }

void Clock::set_guest_tick_frequency(uint64_t frequency) {
  guest_tick_frequency_ = frequency;
  RecomputeGuestSystemTimeRatio();
  RecomputeGuestTickScalar();
}

uint64_t Clock::QueryGuestTickCount() {
  auto guest_tick_count = UpdateGuestClock();
  return guest_tick_count;
}

uint64_t* Clock::GetGuestTickCountPointer() {
  return &published_guest_tick_count_;
}
uint64_t Clock::QueryGuestSystemTime() {
  if (cvars::clock_no_scaling) {
    return Clock::QueryHostSystemTime();
  }

  auto guest_system_time_offset = QueryGuestSystemTimeOffset();
  return guest_system_time_base_ + guest_system_time_offset;
}

static std::atomic<int64_t> guest_interrupt_offset_ = 0;

uint64_t Clock::QueryGuestInterruptTime() {
  return Clock::QueryHostInterruptTime() + uint64_t(GuestTimeGainNs() / 100) +
         uint64_t(guest_interrupt_offset_.load(std::memory_order_relaxed));
}

Clock::GuestClockState Clock::SaveGuestClock() {
  GuestClockState state;
  state.tick_count = QueryGuestTickCount();
  state.system_time = QueryGuestSystemTime();
  state.interrupt_time = QueryGuestInterruptTime();
  return state;
}

void Clock::RestoreGuestClock(const GuestClockState& state) {
  if (!cvars::clock_no_scaling) {
    {
      std::lock_guard<tick_mutex_type> lock(tick_mutex_);
      MoveAnchorLocked(QueryHostTickCount(), state.tick_count,
                       {tick_ratio_first_.load(std::memory_order_relaxed),
                        tick_ratio_second_.load(std::memory_order_relaxed)});
    }
    SetGuestSystemTime(state.system_time);
  }
  const uint64_t now = QueryGuestInterruptTime();
  guest_interrupt_offset_.fetch_add(int64_t(state.interrupt_time - now),
                                    std::memory_order_relaxed);
}

uint32_t Clock::QueryGuestUptimeMillis() {
  return static_cast<uint32_t>(
      std::min<uint64_t>(QueryGuestSystemTimeOffset() / 10000,
                         std::numeric_limits<uint32_t>::max()));
}

void Clock::SetGuestSystemTime(uint64_t system_time) {
  if (cvars::clock_no_scaling) {
    // Time is fixed to host time.
    return;
  }

  // Query the filetime offset to calculate a new base time.
  auto guest_system_time_offset = QueryGuestSystemTimeOffset();
  guest_system_time_base_ = system_time - guest_system_time_offset;
}

uint32_t Clock::ScaleGuestDurationMillis(uint32_t guest_ms) {
  if (cvars::clock_no_scaling) {
    return guest_ms;
  }

  constexpr uint64_t max = std::numeric_limits<uint32_t>::max();

  if (guest_ms >= max) {
    return max;
  } else if (!guest_ms) {
    return 0;
  }
  const double scalar = guest_time_scalar_.load();
  const uint64_t scaled_ms =
      scalar == 1.0 ? guest_ms
                    : static_cast<uint64_t>(std::ceil(guest_ms / scalar));
  return static_cast<uint32_t>(std::min(scaled_ms, max));
}

int64_t Clock::ScaleGuestDurationFileTime(int64_t guest_file_time) {
  if (cvars::clock_no_scaling) {
    return static_cast<uint64_t>(guest_file_time);
  }

  if (!guest_file_time) {
    return 0;
  } else if (guest_file_time > 0) {
    // Absolute time.
    uint64_t guest_time = Clock::QueryGuestSystemTime();
    int64_t relative_time = guest_file_time - static_cast<int64_t>(guest_time);
    int64_t scaled_time =
        static_cast<int64_t>(relative_time / guest_time_scalar_.load());
    return static_cast<int64_t>(guest_time) + scaled_time;
  } else {
    // Relative time.
    return static_cast<int64_t>(guest_file_time / guest_time_scalar_.load());
  }
}

void Clock::ScaleGuestDurationTimeval(int32_t* tv_sec, int32_t* tv_usec) {
  if (cvars::clock_no_scaling) {
    return;
  }

  const double scalar = guest_time_scalar_.load();
  const uint64_t scaled_total =
      scalar == 1.0
          ? uint64_t(*tv_sec) * 1000000 + uint64_t(*tv_usec)
          : uint64_t((double(*tv_sec) * 1e6 + double(*tv_usec)) / scalar);
  const uint64_t scaled_sec = scaled_total / 1000000;
  const uint64_t scaled_usec = scaled_total % 1000000;
  *tv_sec = int32_t(scaled_sec);
  *tv_usec = int32_t(scaled_usec);
}

}  // namespace xe
