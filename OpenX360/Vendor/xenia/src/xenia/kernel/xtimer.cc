/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2022 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/kernel/xtimer.h"

#include <algorithm>
#include <mutex>
#include <vector>

#include "xenia/base/logging.h"
#include "xenia/base/mutex.h"
#include "xenia/base/threading_timer_queue.h"
#include "xenia/kernel/xboxkrnl/xboxkrnl_threading.h"
#include "xenia/kernel/xthread.h"

namespace xe {
namespace kernel {

namespace {
// Leaked so they outlive static destruction.
std::mutex& LiveTimersLock() {
  static auto* lock = new std::mutex;
  return *lock;
}
std::vector<XTimer*>& LiveTimers() {
  static auto* timers = new std::vector<XTimer*>;
  return *timers;
}
}  // namespace

XTimer::XTimer(KernelState* kernel_state, bool host_object)
    : XObject(kernel_state, kObjectType, host_object) {
  std::lock_guard<std::mutex> lock(LiveTimersLock());
  LiveTimers().push_back(this);
}

XTimer::~XTimer() {
  {
    std::lock_guard<std::mutex> lock(LiveTimersLock());
    auto& timers = LiveTimers();
    timers.erase(std::remove(timers.begin(), timers.end(), this), timers.end());
  }
  if (timer_) {
    timer_->Cancel();
  }
  RemoveApc();
  memory()->SystemHeapFree(apc_ptr_);
}

void XTimer::Initialize(uint32_t timer_type) {
  assert_false(timer_);
  switch (timer_type) {
    case 0:  // NotificationTimer
      timer_ = xe::threading::Timer::CreateManualResetTimer();
      signal_ = xe::threading::Event::CreateManualResetEvent(false);
      break;
    case 1:  // SynchronizationTimer
      timer_ = xe::threading::Timer::CreateSynchronizationTimer();
      signal_ = xe::threading::Event::CreateAutoResetEvent(false);
      break;
    default:
      assert_always();
      break;
  }
  assert_not_null(timer_);
}

void XTimer::InitializeNative(void* native_ptr,
                              const X_DISPATCH_HEADER* header) {
  Initialize(header->type == X_OBJECT_TYPES::TimerSynchronizationObject ? 1
                                                                        : 0);
  SetNativePointer(memory()->HostToGuestVirtual(native_ptr), true);
}

void XTimer::CancelAll() {
  // Global lock first, as ~XTimer is entered holding it.
  auto global_lock = xe::global_critical_region::AcquireDirect();
  std::lock_guard<std::mutex> lock(LiveTimersLock());
  for (XTimer* timer : LiveTimers()) {
    if (timer->timer_) {
      timer->Cancel();
    }
  }
}

std::function<void()> XTimer::BuildCallback(XThread* cb_thread,
                                            uint32_t cb_apc, uint32_t routine,
                                            uint32_t routine_arg, uint32_t dpc,
                                            bool periodic) {
  const uint32_t native = guest_object();
  xe::threading::Event* signal = signal_.get();
  return [this, signal, cb_thread, cb_apc, routine,
                                    routine_arg, dpc, native, periodic]() {
    if (!periodic) {
      pending_ = false;
    }
    signal->Set();
    if (native) {
      auto header = memory()->TranslateVirtual<X_DISPATCH_HEADER*>(native);
      header->signal_state = 1;
      if (!periodic) {
        header->inserted = 0;
      }
    }
    if (dpc) {
      const uint64_t time = xe::Clock::QueryGuestSystemTime();
      kernel_state()->QueueDpc(dpc, uint32_t(time), uint32_t(time >> 32));
    }
    if (cb_thread) {
      uint64_t time = xe::Clock::QueryGuestSystemTime();
      uint32_t time_low = static_cast<uint32_t>(time);
      uint32_t time_high = static_cast<uint32_t>(time >> 32);
      XELOGD(
          "XTimer enqueuing timer callback to {:08X}({:08X}, {:08X}, "
          "{:08X})",
          routine, routine_arg, time_low, time_high);
      cb_thread->InsertOwnedApc(cb_apc, time_low, time_high);
    }
    WakeCooperativeWaiters();
  };

}

X_STATUS XTimer::SetTimer(int64_t due_time, uint32_t period_ms,
                          uint32_t routine, uint32_t routine_arg, bool resume,
                          uint32_t dpc) {
  using xe::chrono::XSystemClock;

  std::lock_guard<std::mutex> lock(timer_lock_);

  // The console expires timers only on its 1 ms clock tick and counts a
  // relative due time from the last tick. An expiry rounds up to a tick and one
  // already due at the last tick fires at once.
  constexpr uint64_t kClockTick = 10000;
  const uint64_t now = XSystemClock::to_file_time(XSystemClock::now());
  const uint64_t last_tick = now - now % kClockTick;
  const uint64_t due = due_time < 0
                           ? last_tick + (0 - static_cast<uint64_t>(due_time))
                           : static_cast<uint64_t>(due_time);
  uint64_t expiry = now;
  if (due > last_tick) {
    expiry = (due + kClockTick - 1) / kClockTick * kClockTick;
  }
  // The previous expiry must not be able to queue the APC while it is reused.
  timer_->Cancel();
  RemoveApc();
  // KeSetTimer clears the signal state.
  signal_->Reset();

  // This callback will only be issued when the timer is fired.
  // Capture values by value to avoid racing with a future SetTimer() call.
  XThread* cb_thread = nullptr;
  uint32_t cb_apc = 0;
  if (routine) {
    if (!apc_ptr_) {
      apc_ptr_ = memory()->SystemHeapAlloc(XAPC::kSize);
      if (!apc_ptr_) {
        return X_STATUS_NO_MEMORY;
      }
    }
    apc_thread_ = retain_object(XThread::GetCurrentThread());
    xboxkrnl::xeKeInitializeApc(memory()->TranslateVirtual<XAPC*>(apc_ptr_),
                                apc_thread_->guest_object(),
                                XAPC::kOwnedKernelRoutine, 0, routine, 1,
                                routine_arg);
    cb_thread = apc_thread_.get();
    cb_apc = apc_ptr_;
  }
  std::function<void()> callback =
      BuildCallback(cb_thread, cb_apc, routine, routine_arg, dpc,
                    period_ms != 0);
  period_ms_ = period_ms;
  routine_ = routine;
  routine_arg_ = routine_arg;
  dpc_ = dpc;
  pending_ = true;
  callback_ = std::move(callback);
  const bool result = held_ ? (expiry_ = expiry, true) : Arm(expiry);

  if (resume) {
    XThread::SetLastError(X_ERROR_NOT_SUPPORTED);
    return X_STATUS_TIMER_RESUME_IGNORED;
  }

  return result ? X_STATUS_SUCCESS : X_STATUS_UNSUCCESSFUL;
}

bool XTimer::Arm(uint64_t expiry) {
  using xe::chrono::WinSystemClock;
  using xe::chrono::XSystemClock;

  expiry_ = expiry;
  WinSystemClock::time_point due_tp =
      date::clock_cast<WinSystemClock>(XSystemClock::from_file_time(expiry));
  auto now_wsc = WinSystemClock::now();
  if (due_tp < now_wsc) {
    due_tp = now_wsc;
  }
  if (!period_ms_) {
    return timer_->SetOnceAt(due_tp, callback_);
  }
  return timer_->SetRepeatingAt(
      due_tp,
      std::chrono::microseconds(std::max<int64_t>(
          int64_t(period_ms_ * 1000.0 / Clock::guest_time_scalar()), 1)),
      callback_);
}

bool XTimer::TimeScalarChanged() {
  std::unique_lock<std::mutex> lock(timer_lock_, std::try_to_lock);
  if (!lock.owns_lock()) {
    return false;
  }
  if (!expiry_ || held_) {
    return true;
  }
  constexpr uint64_t kMargin = 10000;
  const uint64_t now = xe::chrono::XSystemClock::to_file_time(
      xe::chrono::XSystemClock::now());
  uint64_t next = expiry_;
  if (period_ms_ && next <= now + kMargin) {
    const uint64_t period = uint64_t(period_ms_) * 10000;
    next += ((now + kMargin - next) / period + 1) * period;
  }
  if (next <= now + kMargin) {
    return true;
  }
  timer_->Cancel();
  Arm(next);
  return true;
}

void XTimer::RearmLiveTimers(void*) {
  std::lock_guard<std::mutex> lock(LiveTimersLock());
  bool all = true;
  for (XTimer* timer : LiveTimers()) {
    if (timer->timer_) {
      all &= timer->TimeScalarChanged();
    }
  }
  if (!all) {
    xe::threading::QueueTimerOnce(
        &XTimer::RearmLiveTimers, nullptr,
        std::chrono::steady_clock::now() + std::chrono::milliseconds(1));
  }
}

void XTimer::TimeScalarChangedAll() {
  xe::threading::QueueTimerOnce(&XTimer::RearmLiveTimers, nullptr,
                                std::chrono::steady_clock::now());
}

X_STATUS XTimer::Cancel() {
  std::lock_guard<std::mutex> lock(timer_lock_);
  bool result = timer_->Cancel();
  expiry_ = 0;
  pending_ = false;
  RemoveApc();
  return result ? X_STATUS_SUCCESS : X_STATUS_UNSUCCESSFUL;
}

bool XTimer::IsSignaled() { return signal_->Query().state != 0; }

void XTimer::RemoveApc() {
  if (apc_thread_) {
    apc_thread_->RemoveOwnedApc(apc_ptr_);
    apc_thread_.reset();
  }
}

bool XTimer::SaveTypeState(StateWriter& writer) {
  std::lock_guard<std::mutex> lock(timer_lock_);
  writer.Bool(timer_ != nullptr);
  const auto signal = signal_ ? signal_->Query() : xe::threading::EventInfo{};
  writer.U32(signal.type);
  writer.Bool(signal.state != 0);
  writer.Bool(pending_);
  writer.U64(expiry_);
  writer.U32(period_ms_);
  writer.U32(routine_);
  writer.U32(routine_arg_);
  writer.U32(dpc_);
  writer.U32(apc_ptr_);
  writer.U32(apc_thread_ ? apc_thread_->handle() : 0);
  return true;
}

void XTimer::HoldAll(bool hold) {
  auto global_lock = xe::global_critical_region::AcquireDirect();
  std::lock_guard<std::mutex> lock(LiveTimersLock());
  for (XTimer* timer : LiveTimers()) {
    if (!timer->timer_) {
      continue;
    }
    std::lock_guard<std::mutex> timer_lock(timer->timer_lock_);
    if (timer->held_ == hold) {
      continue;
    }
    timer->held_ = hold;
    if (hold) {
      timer->timer_->Cancel();
    } else if (timer->pending_ && timer->expiry_ && timer->callback_) {
      uint64_t next = timer->expiry_;
      if (timer->period_ms_) {
        const uint64_t now = xe::chrono::XSystemClock::to_file_time(
            xe::chrono::XSystemClock::now());
        const uint64_t period = uint64_t(timer->period_ms_) * 10000;
        if (next <= now) {
          next += ((now - next) / period + 1) * period;
        }
      }
      timer->Arm(next);
    }
  }
}

bool XTimer::RestoreTypeState(StateReader& reader) {
  const bool has_timer = reader.Bool();
  const uint32_t timer_type = reader.U32();
  const bool signaled = reader.Bool();
  const bool pending = reader.Bool();
  const uint64_t expiry = reader.U64();
  const uint32_t period_ms = reader.U32();
  const uint32_t routine = reader.U32();
  const uint32_t routine_arg = reader.U32();
  const uint32_t dpc = reader.U32();
  const uint32_t apc_ptr = reader.U32();
  const uint32_t apc_thread = reader.U32();
  if (!reader.ok()) {
    return false;
  }
  if (!has_timer) {
    return true;
  }
  Initialize(timer_type ? 1 : 0);
  if (signaled) {
    signal_->Set();
  }
  std::lock_guard<std::mutex> lock(timer_lock_);
  expiry_ = expiry;
  period_ms_ = period_ms;
  routine_ = routine;
  routine_arg_ = routine_arg;
  dpc_ = dpc;
  apc_ptr_ = apc_ptr;
  if (apc_thread) {
    apc_thread_ = kernel_state()->object_table()->LookupObject<XThread>(
        apc_thread);
    if (!apc_thread_) {
      return false;
    }
  }
  pending_ = pending;
  callback_ = BuildCallback(apc_thread_.get(), routine ? apc_ptr_ : 0, routine,
                            routine_arg, dpc, period_ms != 0);
  held_ = true;
  return true;
}

void XTimer::DetachGuestMemory() {
  XObject::DetachGuestMemory();
  std::lock_guard<std::mutex> lock(timer_lock_);
  if (timer_) {
    timer_->Cancel();
  }
  pending_ = false;
  apc_thread_.reset();
  apc_ptr_ = 0;
}

}  // namespace kernel
}  // namespace xe
