// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <utility>

namespace nwvita::official::audio_progress {
enum class WaitResult { consumed, timed_out, interrupted, failed };

template<class Backend> class CoalescedProgress {
    Backend backend;
    std::atomic<bool> pending{false};
    std::atomic<bool> failed;
public:
    static_assert(std::atomic<bool>::is_always_lock_free,
        "Audio callback progress flags must never use a locking fallback");
    template<class... Args>
    explicit CoalescedProgress(Args&&... args) noexcept
        : backend(std::forward<Args>(args)...), failed(!backend.valid()) {}
    CoalescedProgress(const CoalescedProgress&)=delete;
    CoalescedProgress& operator=(const CoalescedProgress&)=delete;

    void notify() noexcept {
        if (failed.load(std::memory_order_acquire)) return;
        if (!pending.exchange(true,std::memory_order_acq_rel) && !backend.signal())
            failed.store(true,std::memory_order_release);
    }
    WaitResult wait() noexcept {
        if (failed.load(std::memory_order_acquire)) return WaitResult::failed;
        const WaitResult result=backend.wait();
        if (result==WaitResult::consumed) {
            pending.exchange(false,std::memory_order_acq_rel);
        } else if (result==WaitResult::failed) {
            failed.store(true,std::memory_order_release);
        }
        return failed.load(std::memory_order_acquire) ? WaitResult::failed : result;
    }
    bool unavailable() const noexcept { return failed.load(std::memory_order_acquire); }
};
}

#if defined(__APPLE__) && !defined(NWVITA_AUDIO_PROGRESS_NO_DARWIN)
#include <mach/mach.h>
#include <mach/semaphore.h>
#include <mach/sync_policy.h>

namespace nwvita::official::audio_progress {
class DarwinSemaphore {
    semaphore_t semaphore=SEMAPHORE_NULL;
public:
    DarwinSemaphore() noexcept {
        if (semaphore_create(mach_task_self(),&semaphore,SYNC_POLICY_FIFO,0)!=KERN_SUCCESS)
            semaphore=SEMAPHORE_NULL;
    }
    ~DarwinSemaphore() {
        if (semaphore!=SEMAPHORE_NULL) semaphore_destroy(mach_task_self(),semaphore);
    }
    DarwinSemaphore(const DarwinSemaphore&)=delete;
    DarwinSemaphore& operator=(const DarwinSemaphore&)=delete;
    bool valid() const noexcept { return semaphore!=SEMAPHORE_NULL; }
    bool signal() noexcept { return semaphore_signal(semaphore)==KERN_SUCCESS; }
    WaitResult wait() noexcept {
        const mach_timespec_t watchdog{0,20u*1000u*1000u};
        switch (semaphore_timedwait(semaphore,watchdog)) {
        case KERN_SUCCESS:return WaitResult::consumed;
        case KERN_OPERATION_TIMED_OUT:return WaitResult::timed_out;
        case KERN_ABORTED:return WaitResult::interrupted;
        default:return WaitResult::failed;
        }
    }
};
}
namespace nwvita::official {
using NativeAudioProgress=audio_progress::CoalescedProgress<audio_progress::DarwinSemaphore>;
}
#endif
