// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
namespace renderer {struct State;}
namespace nwvita::graphics {
struct Progress {
    std::atomic<uint64_t> skips{0}, shaders{0}, pipelines{0}, done{0}, total{0}, nanoseconds{0};
    std::atomic<bool> active{false}, enabled{true}, suspended{false}, disk_disabled{false}, skip{false};
    void reset() {skips=0;shaders=0;pipelines=0;done=0;total=0;nanoseconds=0;active=false;suspended=false;disk_disabled=false;skip=false;}
};
inline Progress progress;
inline std::atomic<bool> thermal_limit{false}, thermal_protection{true}, session_paused{false};
inline std::atomic<int> thermal_override{-1};
inline std::atomic<int> frame_interpolation{0};
inline std::atomic<float> effective_resolution{1.f};
inline std::atomic<float> session_resolution{0.f};
inline std::atomic<bool> shader_dumps{false};
struct FrameTimes {
    std::atomic<uint64_t> frames{0}, scenes{0}, render_passes{0}, pass_splits{0};
    std::atomic<uint64_t> command_buffers{0}, command_buffer_us{0};
    std::atomic<uint64_t> frame_slot_wait_us{0}, frame_slot_wait_max_us{0};
    std::atomic<uint64_t> gpu_sync_waits{0}, gpu_sync_wait_us{0};
    std::atomic<uint64_t> guest_gpu_wait_us{0};
    std::atomic<uint64_t> drawable_wait_us{0};
};
inline FrameTimes frame_times;
struct ScopedWait {
    std::atomic<uint64_t> &total;
    std::atomic<uint64_t> *maximum;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    explicit ScopedWait(std::atomic<uint64_t> &total, std::atomic<uint64_t> *maximum = nullptr) : total(total), maximum(maximum) {}
    ~ScopedWait() {
        const auto us = static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
        total.fetch_add(us, std::memory_order_relaxed);
        if (maximum) {
            uint64_t seen = maximum->load(std::memory_order_relaxed);
            while (us > seen && !maximum->compare_exchange_weak(seen, us, std::memory_order_relaxed)) {}
        }
    }
    ScopedWait(const ScopedWait &) = delete;
    ScopedWait &operator=(const ScopedWait &) = delete;
};
float get_effective_resolution() noexcept;
int thermal_state() noexcept;
void set_thermal_limit(bool limited, bool protection) noexcept;
void set_thermal_override(int) noexcept;
int get_thermal_override() noexcept;
inline std::mutex disk_mutex;
bool can_compile() noexcept;
unsigned preparation_workers() noexcept;
void save_cache(renderer::State &);
void disable_disk_cache(renderer::State &);
void utility_thread() noexcept;
}
