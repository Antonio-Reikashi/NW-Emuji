// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialRuntimeHooks.h"
#include "NWOfficialRuntime.h"
#include "NWOfficialGraphics.h"
#include "../OfficialGPU/NativeInterpolation.h"
#include <emuenv/state.h>
#include <kernel/state.h>
#include <renderer/state.h>
#include <renderer/frame_host.h>
#include <renderer/gxm_types.h>
#include <util/guest_speed.h>
#include <config/state.h>
#include <display/state.h>
#include <TargetConditionals.h>
#include <time.h>
#include <cstdio>
#include <cstdlib>
#include <condition_variable>
#include <mutex>
#include <thread>
#ifndef NWVITA_DIAGNOSTIC_CHECKPOINTS
#define NWVITA_DIAGNOSTIC_CHECKPOINTS 0
#endif
#ifndef NWVITA_PACING_TRACE
#define NWVITA_PACING_TRACE 0
#endif
#ifndef NWVITA_OPT_NATIVE_QUEUE_WAKE
#define NWVITA_OPT_NATIVE_QUEUE_WAKE 0
#endif
#if NWVITA_OPT_NATIVE_QUEUE_WAKE != 0 && NWVITA_OPT_NATIVE_QUEUE_WAKE != 1
#error NWVITA_OPT_NATIVE_QUEUE_WAKE must be 0 or 1
#endif
namespace nwvita::official {
namespace {
std::atomic<const EmuEnvState *> registered_env{nullptr};
std::atomic<const MemState *> registered_mem{nullptr};
std::atomic<const renderer::FrameHost *> registered_frame{nullptr};
std::atomic<RuntimeState *> runtime{nullptr};
RuntimeState *for_frame(const renderer::State &state) noexcept {
    return registered_frame.load(std::memory_order_acquire) == state.frame ? runtime.load(std::memory_order_acquire) : nullptr;
}
std::mutex sync_wait_mutex;
std::condition_variable sync_wait_changed;
std::atomic<const SceGxmSyncObject *> sync_waited{nullptr};
void wake_sync_wait() noexcept {
    { const std::lock_guard<std::mutex> lock(sync_wait_mutex); }
    sync_wait_changed.notify_one();
}
int64_t host_now_ns() noexcept { return static_cast<int64_t>(clock_gettime_nsec_np(CLOCK_UPTIME_RAW)); }
uint64_t steady_now_ns() noexcept {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
#if NWVITA_PACING_TRACE
FILE *pacing_trace() noexcept {
    static FILE *file = [] { const char *path = std::getenv("NWVITA_PACING_TRACE_PATH"); FILE *f = path ? std::fopen(path, "w") : nullptr; if (f) std::setvbuf(f, nullptr, _IOLBF, 0); return f; }();
    return file;
}
bool env_flag(const char *name) noexcept { return std::getenv(name) != nullptr; }
#endif
bool vblank_paced(const EmuEnvState &env) noexcept {
#if NWVITA_PACING_TRACE
    static const bool off = env_flag("NWVITA_PACING_OFF");
    if (off) return false;
#endif
    return env.cfg.current_config.v_sync;
}
}
void bind_runtime(EmuEnvState &env, RuntimeState &state, renderer::FrameHost *frame) {
    runtime.store(&state, std::memory_order_release);
    registered_mem.store(&env.mem, std::memory_order_release);
    registered_frame.store(frame, std::memory_order_release);
    registered_env.store(&env, std::memory_order_release);
}
void unbind_runtime(EmuEnvState &env) {
    if (registered_env.load(std::memory_order_acquire) != &env) return;
    registered_env = nullptr; registered_mem = nullptr; registered_frame = nullptr; runtime = nullptr;
}
bool native_begin_present(renderer::State &renderer) noexcept {
    if (auto *state=for_frame(renderer)) {
        thread_local auto last=std::chrono::steady_clock::time_point{};
        const auto now=std::chrono::steady_clock::now();
        if(nwvita::graphics::thermal_limit.load(std::memory_order_relaxed)
            && now-last<std::chrono::duration<double>(1./30.)) return false;
        constexpr auto fast_period=std::chrono::microseconds(17500);
        thread_local auto fast_due=std::chrono::steady_clock::time_point{};
        const bool fast=guest_speed.load(std::memory_order_relaxed)!=1;
        if(fast && now<fast_due) return false;
        if (state->presentation.begin(state->guest_frames.load(std::memory_order_acquire),state->ui_frames.load(std::memory_order_acquire))) {
            last=now;
            state->presenting_flip=state->frame_flip.load(std::memory_order_relaxed);
            state->presenting_guest=!fast && !state->presentation.auxiliaryOnly;
            if(fast) fast_due=now-fast_due<fast_period?fast_due+fast_period:now+fast_period;
            return true;
        }
        return false;
    }
    return true;
}
uint32_t native_present_plan(renderer::State &renderer, uint64_t &desired_ns) noexcept {
    desired_ns = 0;
    auto *state = for_frame(renderer);
    const auto *env = registered_env.load(std::memory_order_acquire);
    if (!state || !env) return 0;
    const bool normal = guest_speed.load(std::memory_order_relaxed) == 1;
    const bool generating = nwvita::graphics::frame_interpolation.load(std::memory_order_relaxed) != 0;
    bool engaged = false;
    const uint64_t in_between = state->presenting_guest && normal && vblank_paced(*env) && generating ? nwvita::plan_in_between(engaged) : 0;
    const bool eligible = state->presenting_guest && normal && vblank_paced(*env) && !engaged;
    state->presenting_guest = false;
    int64_t when = 0;
    const int64_t now = host_now_ns();
    const uint32_t id = state->pacer.plan(state->presenting_flip, state->vblank_clock.time_of(state->presenting_flip), now, eligible, when);
    state->pace_engaged.store(eligible && state->pacer.engaged(), std::memory_order_relaxed);
    desired_ns = in_between ? in_between : when > 0 ? static_cast<uint64_t>(when) : 0;
#if NWVITA_PACING_TRACE
    if (FILE *trace = pacing_trace()) std::fprintf(trace, "P %u %llu %lld %llu %d\n", id, static_cast<unsigned long long>(state->presenting_flip),
        static_cast<long long>(now), static_cast<unsigned long long>(desired_ns), eligible ? 1 : 0);
#endif
    return id;
}
void native_present_feedback(renderer::State &renderer, uint32_t id, uint64_t actual_ns) noexcept {
    auto *state = for_frame(renderer);
    if (!state || !id || !actual_ns || actual_ns > INT64_MAX) return;
    state->pacer.feedback(id, static_cast<int64_t>(actual_ns), state->pacing);
#if NWVITA_PACING_TRACE
    if (FILE *trace = pacing_trace()) std::fprintf(trace, "A %u %llu %lld\n", id, static_cast<unsigned long long>(actual_ns), static_cast<long long>(host_now_ns()));
#endif
#if !TARGET_OS_SIMULATOR
    state->display_anchor.store(static_cast<int64_t>(actual_ns), std::memory_order_relaxed);
#endif
}
int64_t native_vblank_wait_ns(const EmuEnvState &env) noexcept {
    if (registered_env.load(std::memory_order_acquire) != &env) return -1;
    auto *state = runtime.load(std::memory_order_acquire);
    if (!state) return -1;
    if (!vblank_paced(env)) {
        state->vblank_clock.reset();
        state->vblank_locked.store(false, std::memory_order_relaxed);
        return -1;
    }
#if NWVITA_PACING_TRACE
    static const bool freerun = env_flag("NWVITA_PACING_FREERUN");
    if (freerun) state->vblank_clock.force_lock();
#endif
    const int64_t wait = state->vblank_clock.wait(host_now_ns(), state->display_anchor.load(std::memory_order_relaxed),
        state->pace_engaged.load(std::memory_order_relaxed) || nwvita::graphics::frame_interpolation.load(std::memory_order_relaxed) != 0, env.display.vblank_count.load(std::memory_order_relaxed));
    state->vblank_locked.store(state->vblank_clock.is_locked(), std::memory_order_relaxed);
    return wait;
}
void record_ui_frame(const EmuEnvState &env) noexcept {
    if (registered_env.load(std::memory_order_acquire)==&env)
        if (auto *state=runtime.load(std::memory_order_acquire)) state->ui_frames.fetch_add(1,std::memory_order_release);
}
void record_game_thread(const MemState &mem, int32_t id) noexcept {
    if (registered_mem.load(std::memory_order_acquire)!=&mem) return;
    const auto *env=registered_env.load(std::memory_order_acquire);
    if (env && env->main_thread_id==id)
        if (auto *state=runtime.load(std::memory_order_acquire)) state->main_clock.bind_current();
}
void record_guest_frame(const EmuEnvState &env) noexcept {
    if (registered_env.load(std::memory_order_acquire) == &env) {
        if (auto *state = runtime.load(std::memory_order_acquire)) {
            state->frame_flip.store(env.display.vblank_count.load(std::memory_order_relaxed), std::memory_order_relaxed);
            state->guest_stamp.note(steady_now_ns());
            state->guest_frames.fetch_add(1, std::memory_order_release);
#if NWVITA_OPT_NATIVE_QUEUE_WAKE
            if (env.renderer && env.renderer->should_display.load(std::memory_order_relaxed))
                native_queue_wake(*env.renderer);
#endif
        }
    }
}
int64_t guest_clock_ns() noexcept {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(GuestClock::now().time_since_epoch()).count();
}
void set_guest_speed(EmuEnvState &env, uint32_t times) { env.kernel.set_speed(times); }
void record_vblank(const EmuEnvState &env) noexcept {
    if (registered_env.load(std::memory_order_acquire) == &env)
        if (auto *state = runtime.load(std::memory_order_acquire)) state->vblanks.fetch_add(1, std::memory_order_relaxed);
}
void record_video_decoded(const EmuEnvState &env) noexcept {
#if NWVITA_DIAGNOSTIC_CHECKPOINTS
    if (registered_env.load(std::memory_order_acquire) != &env) return;
    if (auto *state = runtime.load(std::memory_order_acquire))
        if (const auto elapsed = state->record_first_video_frame()) {
            char cpu_text[32] = "null";
            if (const auto cpu = state->process_cpu_since_launch())
                std::snprintf(cpu_text, sizeof(cpu_text), "%llu", static_cast<unsigned long long>(*cpu));
            std::fprintf(stderr, "OfficialRuntime.Checkpoint {\"name\":\"firstVideoFrameDecoded\",\"elapsedNS\":%llu,\"processCPUNS\":%s,\"meaning\":\"launch-reset-to-first-decoded-video-output-not-FPS\"}\n", static_cast<unsigned long long>(*elapsed), cpu_text);
        }
#else
    (void)env;
#endif
}
void record_gpu_batch(const renderer::State &renderer) noexcept {
    if (auto *state = for_frame(renderer)) state->batches.fetch_add(1, std::memory_order_relaxed);
}
void record_cpu_work(const MemState *mem, uint64_t instructions, uint64_t blocks, uint64_t elapsed) noexcept {
    if (registered_mem.load(std::memory_order_acquire) != mem) return;
    if (auto *state = runtime.load(std::memory_order_acquire)) {
        state->cpu_instructions.fetch_add(instructions, std::memory_order_relaxed);
        state->cpu_blocks.fetch_add(blocks, std::memory_order_relaxed);
        state->cpu_elapsed_ns.fetch_add(elapsed, std::memory_order_relaxed);
    }
}
void native_cpu_metrics_available(const MemState *mem) noexcept {
    if (registered_mem.load(std::memory_order_acquire) == mem)
        if (auto *state = runtime.load(std::memory_order_acquire)) state->cpu_available = true;
}
bool native_renderer_wait(renderer::State &renderer) {
    if (auto *state = for_frame(renderer)) return state->gate.wait([&] { return renderer.render_abort.load(std::memory_order_relaxed); });
    return !renderer.render_abort.load(std::memory_order_relaxed);
}
void native_renderer_wake(renderer::State &renderer) noexcept {
    if (auto *state = for_frame(renderer)) {
        state->gate.notify();
#if NWVITA_OPT_NATIVE_QUEUE_WAKE
        native_queue_wake(renderer);
#endif
    }
}
void native_queue_wake(renderer::State &renderer) noexcept {
#if NWVITA_OPT_NATIVE_QUEUE_WAKE
    if (for_frame(renderer)) {
        renderer.command_buffer_queue.wake_interruptible();
        if (sync_waited.load()) wake_sync_wait();
    } else renderer.command_buffer_queue.wake();
#else
    renderer.command_buffer_queue.wake();
#endif
}
std::unique_ptr<renderer::CommandList> native_next_command_list(renderer::State &renderer, int fallback_microseconds) {
#if NWVITA_OPT_NATIVE_QUEUE_WAKE
    if (!for_frame(renderer)) return renderer.command_buffer_queue.top(fallback_microseconds);
#if defined(NWVITA_LIGHT_HOST_WAIT) && NWVITA_LIGHT_HOST_WAIT
    static const int idle_watchdog_us = std::getenv("NWVITA_LIGHT_HOST_WAIT_OFF") ? 3000 : 16667;
#else
    constexpr int idle_watchdog_us = 3000;
#endif
    return renderer.command_buffer_queue.top_interruptible(idle_watchdog_us, [&] {
        return renderer.should_display.load(std::memory_order_relaxed)
            || renderer.async_flip_requested.load(std::memory_order_relaxed)
            || renderer.render_abort.load(std::memory_order_relaxed);
    });
#else
    return renderer.command_buffer_queue.top(native_queue_wait_microseconds(renderer, fallback_microseconds));
#endif
}
bool native_sync_wait(renderer::State &renderer, const SceGxmSyncObject &sync, uint32_t timestamp) noexcept {
#if NWVITA_OPT_NATIVE_QUEUE_WAKE
    static const bool off = std::getenv("NWVITA_SYNC_WAIT_OFF") != nullptr;
    if (off || !for_frame(renderer)) return false;
    std::unique_lock<std::mutex> lock(sync_wait_mutex);
    sync_waited.store(&sync);
    sync_wait_changed.wait_for(lock, std::chrono::microseconds(16667), [&] {
        return sync.timestamp_current.load() >= timestamp || __atomic_load_n(&sync.being_deleted, __ATOMIC_ACQUIRE)
            || renderer.should_display.load() || renderer.async_flip_requested.load()
            || renderer.render_abort.load() || renderer.paused.load();
    });
    sync_waited.store(nullptr);
    return true;
#else
    return false;
#endif
}
void native_sync_done(const SceGxmSyncObject &sync) noexcept {
    if (sync_waited.load() == &sync) wake_sync_wait();
}
int native_queue_wait_microseconds(const renderer::State &renderer, int fallback) noexcept {
    return for_frame(renderer) ? 3000 : fallback;
}
NativeRenderScope::NativeRenderScope(renderer::State &renderer) : state(renderer) {
    if (auto *runtime = for_frame(state)) { runtime->renderer_started = true; runtime->renderer_alive = true; runtime->render_clock.bind_current(); }
}
NativeRenderScope::~NativeRenderScope() {
    if (auto *runtime = for_frame(state)) runtime->renderer_alive = false;
}
}
