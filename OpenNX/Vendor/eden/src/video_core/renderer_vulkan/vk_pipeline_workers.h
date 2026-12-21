// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <atomic>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <utility>
#include "common/common_types.h"
#include "common/thread.h"
#include "common/thread_worker.h"

namespace Vulkan {

struct MissedDraws {
    std::atomic<u32> frame{};
    std::atomic<u32> draws{};

    void Count(u32 now) noexcept {
        const bool same = frame.load(std::memory_order_relaxed) == now;
        draws.store(same ? draws.load(std::memory_order_relaxed) + 1 : 1, std::memory_order_relaxed);
        frame.store(now, std::memory_order_relaxed);
    }
    void Continue(const MissedDraws& earlier) noexcept {
        draws.store(earlier.draws.load(std::memory_order_relaxed), std::memory_order_relaxed);
        frame.store(earlier.frame.load(std::memory_order_relaxed), std::memory_order_relaxed);
    }
    [[nodiscard]] u64 Weight() const noexcept {
        return u64{frame.load(std::memory_order_relaxed)} << 32 | draws.load(std::memory_order_relaxed);
    }
};

class PipelineWorkers {
    using Work = Common::UniqueFunction<void>;
    struct Job {
        const void* key;
        Work work;
        const MissedDraws* missed;
        bool held{};
    };

public:
    explicit PipelineWorkers(size_t count, bool prioritize, bool reserve = false,
                             std::function<bool()> fast_ = {})
        : enabled{prioritize}, fast{std::move(fast_)},
          compute{reserve && prioritize && count >= 3
                      ? std::make_unique<Common::ThreadWorker>(1, "VkComputeBuild")
                      : nullptr},
          workers{count - (compute ? 1 : 0), "VkPipelineBuilder", {},
                  Common::ThreadPlacement::Background} {}

    void SubmitCompute(const void* key, Work work) {
        if (!compute) {
            Submit(key, std::move(work), true);
            return;
        }
        if (!compute->Busy()) {
            compute->QueueWork([this, work = std::move(work)]() mutable {
                Place(true);
                work();
            });
            return;
        }
        auto take = [this, pending = std::make_shared<Work>(std::move(work))] {
            Work task;
            {
                std::scoped_lock lock{mutex};
                task = std::move(*pending);
            }
            if (task) {
                Place(true);
                task();
            }
        };
        compute->QueueWork([take] { take(); });
        Submit(key, std::move(take), true);
    }

    void Submit(const void* key, Work work, bool required) {
        if (!enabled) {
            workers.QueueWork(std::move(work));
            return;
        }
        {
            std::scoped_lock lock{mutex};
            (required ? blocking : normal).push_back({key, std::move(work), nullptr});
        }
        Wake();
    }

    void Hold(const void* key, Work work, const MissedDraws* missed) {
        if (!enabled) {
            workers.QueueWork(std::move(work));
            return;
        }
        std::scoped_lock lock{mutex};
        normal.push_back({key, std::move(work), missed, true});
    }

    void Start(const void* key) {
        Release(key, false);
    }

    void Prioritize(const void* key) {
        Release(key, true);
    }

    bool HasComputeWorker() const { return bool(compute); }
    bool Busy() const { return workers.Busy() || (compute && compute->Busy()); }
    void Cancel() {
        if (compute) {
            compute->Cancel();
        }
        workers.Cancel();
        std::scoped_lock lock{mutex};
        normal.clear();
        blocking.clear();
    }

private:
    void Release(const void* key, bool required) {
        if (!enabled) {
            return;
        }
        bool wake = false;
        {
            std::scoped_lock lock{mutex};
            const auto it = std::find_if(normal.begin(), normal.end(),
                                         [key](const Job& job) { return job.key == key; });
            if (it == normal.end()) {
                return;
            }
            wake = std::exchange(it->held, false);
            if (required) {
                blocking.splice(blocking.end(), normal, it);
            }
        }
        if (wake) {
            Wake();
        }
    }

    void Wake() {
        workers.QueueWork([this] {
            Work next;
            bool urgent;
            {
                std::scoped_lock lock{mutex};
                const auto most = MostMissed();
                const bool waiting = most != normal.end() && !most->held;
                if (blocking.empty() && !waiting) {
                    return;
                }
                urgent = !waiting || (!blocking.empty() && consecutive < 8);
                auto& queue = urgent ? blocking : normal;
                consecutive = urgent && waiting ? consecutive + 1 : 0;
                const auto it = urgent ? queue.begin() : most;
                next = std::move(it->work);
                queue.erase(it);
            }
            Place(urgent);
            next();
        });
    }

    std::list<Job>::iterator MostMissed() {
        const auto weight = [](const Job& job) {
            return std::pair{!job.held, job.missed ? job.missed->Weight() : u64{0}};
        };
        return std::ranges::max_element(normal, {}, weight);
    }

    void Place(bool awaited) const {
        enum class Class { Background, Missed, Awaited };
        thread_local Class current = Class::Background;
        const Class wanted = awaited            ? Class::Awaited
                             : !fast || fast()  ? Class::Missed
                                                : Class::Background;
        if (!enabled || wanted == current) {
            return;
        }
        current = wanted;
        switch (wanted) {
        case Class::Awaited:
            Common::SetCurrentThreadPriority(Common::ThreadPriority::High);
            break;
        case Class::Missed:
            Common::SetCurrentThreadPriority(Common::ThreadPriority::Normal);
            break;
        case Class::Background:
            Common::SetCurrentThreadPriority(Common::ThreadPriority::Low);
            break;
        }
    }

    const bool enabled;
    const std::function<bool()> fast;
    std::mutex mutex;
    std::list<Job> normal;
    std::list<Job> blocking;
    unsigned consecutive{};
    std::unique_ptr<Common::ThreadWorker> compute;
    Common::ThreadWorker workers;
};

}
