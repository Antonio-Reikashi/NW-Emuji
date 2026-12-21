/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2015 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/base/threading.h"

#include <atomic>
#include <condition_variable>
#include <mutex>

namespace xe {
namespace threading {

uint32_t logical_processor_count() {
  static uint32_t value = 0;
  if (!value) {
    value = std::thread::hardware_concurrency();
  }
  return value;
}

thread_local uint32_t current_thread_id_ = UINT_MAX;

uint32_t current_thread_id() {
  return current_thread_id_ == UINT_MAX ? current_thread_system_id()
                                        : current_thread_id_;
}

void set_current_thread_id(uint32_t id) { current_thread_id_ = id; }

static std::atomic<uint32_t> guest_progress_epoch_{0};
static std::atomic<uint32_t> guest_progress_waiters_{0};
static std::mutex guest_progress_mutex_;
static std::condition_variable guest_progress_cv_;

void NotifyGuestMemoryProgress() {
  guest_progress_epoch_.fetch_add(1);
  if (guest_progress_waiters_.load()) {
    { std::lock_guard<std::mutex> lock(guest_progress_mutex_); }
    guest_progress_cv_.notify_all();
  }
}

uint32_t GuestMemoryProgressEpoch() { return guest_progress_epoch_.load(); }

bool WaitGuestMemoryProgress(uint32_t epoch,
                             std::chrono::microseconds timeout) {
  std::unique_lock<std::mutex> lock(guest_progress_mutex_);
  guest_progress_waiters_.fetch_add(1);
  const bool moved = guest_progress_cv_.wait_for(
      lock, timeout, [epoch] { return guest_progress_epoch_.load() != epoch; });
  guest_progress_waiters_.fetch_sub(1);
  return moved;
}

}  // namespace threading
}  // namespace xe
