// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>

namespace Vulkan {

struct WorkerTiming {
    using Clock = std::chrono::steady_clock;
    using Duration = Clock::duration;
    using Time = Clock::time_point;
    static constexpr auto Slow = std::chrono::milliseconds(250);

    static double Ms(Duration value) {
        return std::chrono::duration<double, std::milli>(value).count();
    }

    struct Span {
        Duration total{};
        Duration peak{};

        void Add(Duration elapsed) {
            total += elapsed;
            peak = std::max(peak, elapsed);
        }
    };

    void Submitted(Time start_wait, Time acquired, Time completed, bool mixed) {
        const auto waiting = acquired - start_wait;
        const auto sending = completed - acquired;
        lock.Add(waiting);
        if (mixed) {
            ++mixed_count;
            handoff.Add(sending);
        } else {
            ++queue_count;
            submit.Add(sending);
        }
        in_submit = waiting + sending;
    }

    bool Finish(Time queued, Time begin, Time end, Time ready) {
        if (chunks++ == 0) {
            since = begin;
        }
        lag = std::max(lag, begin - queued);
        record.Add(end - begin - in_submit);
        in_submit = Duration::zero();
        prepare.Add(ready - end);
        return ready - since >= std::chrono::seconds(5) || ready - begin > Slow;
    }

    std::uint64_t chunks{}, queue_count{}, mixed_count{};
    Time since{};
    Duration lag{}, in_submit{};
    Span record, lock, submit, handoff, prepare;
};

}
