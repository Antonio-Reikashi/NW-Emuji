// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <chrono>
#include <utility>
#include <pthread.h>
#include "common/logging.h"

namespace Vulkan {

class WaitStats {
public:
    using Clock = std::chrono::steady_clock;

    void Record(const char* operation, Clock::time_point start) {
        const auto now = Clock::now();
        if (since == Clock::time_point{} || start - last > std::chrono::seconds(2)) {
            since = start;
            samples = 0;
            total_ms = maximum_ms = 0;
        }
        last = now;
        const double ms = std::chrono::duration<double, std::milli>(now - start).count();
        ++samples;
        total_ms += ms;
        maximum_ms = std::max(maximum_ms, ms);
        if (now - since < std::chrono::seconds(5)) {
            return;
        }
        char name[64]{};
        pthread_getname_np(pthread_self(), name, sizeof(name));
        LOG_INFO(Render_Vulkan,
                 "NWGPU wait {} on {} span={:.2f}s calls={} total={:.3f}ms max={:.3f}ms",
                 operation, name, std::chrono::duration<double>(now - since).count(), samples,
                 total_ms, maximum_ms);
        since = now;
        samples = 0;
        total_ms = maximum_ms = 0;
    }

private:
    Clock::time_point since{}, last{};
    unsigned long long samples{};
    double total_ms{}, maximum_ms{};
};

}
