// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

namespace nwvita::official {
class PCM16Ring {
    std::vector<int16_t> samples;
    alignas(64) std::atomic<uint64_t> read_at{0};
    alignas(64) std::atomic<uint64_t> write_at{0};
public:
    explicit PCM16Ring(size_t capacity) : samples(std::max<size_t>(capacity, 1)) {}
    size_t available() const {
        const auto read = read_at.load(std::memory_order_acquire);
        const auto write = write_at.load(std::memory_order_acquire);
        return static_cast<size_t>(write - read);
    }
    size_t write(const int16_t *source, size_t count) {
        const auto write = write_at.load(std::memory_order_relaxed);
        const auto read = read_at.load(std::memory_order_acquire);
        count = std::min(count, samples.size() - static_cast<size_t>(write - read));
        const size_t begin = write % samples.size();
        const size_t first = std::min(count, samples.size() - begin);
        if (count) {
            std::memcpy(samples.data() + begin, source, first * sizeof(int16_t));
            std::memcpy(samples.data(), source + first, (count - first) * sizeof(int16_t));
            write_at.store(write + count, std::memory_order_release);
        }
        return count;
    }
    void drop_unread() {
        read_at.store(write_at.load(std::memory_order_acquire), std::memory_order_release);
    }
    size_t read(int16_t *destination, size_t count) {
        const auto read = read_at.load(std::memory_order_relaxed);
        const auto write = write_at.load(std::memory_order_acquire);
        count = std::min(count, static_cast<size_t>(write - read));
        const size_t begin = read % samples.size();
        const size_t first = std::min(count, samples.size() - begin);
        if (count) {
            std::memcpy(destination, samples.data() + begin, first * sizeof(int16_t));
            std::memcpy(destination + first, samples.data(), (count - first) * sizeof(int16_t));
            read_at.store(read + count, std::memory_order_release);
        }
        return count;
    }
};
}
