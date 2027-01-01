// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <memory>
struct EmuEnvState;
struct MemState;
struct SceGxmSyncObject;
namespace renderer { struct State; struct CommandList; class FrameHost; }
namespace nwvita::official {
struct RuntimeState;
void bind_runtime(EmuEnvState &, RuntimeState &, renderer::FrameHost *);
void unbind_runtime(EmuEnvState &);
bool native_begin_present(renderer::State &) noexcept;
uint32_t native_present_plan(renderer::State &, uint64_t &desired_ns) noexcept;
void native_present_feedback(renderer::State &, uint32_t id, uint64_t actual_ns) noexcept;
int64_t native_vblank_wait_ns(const EmuEnvState &) noexcept;
void record_ui_frame(const EmuEnvState &) noexcept;
void record_game_thread(const MemState &, int32_t id) noexcept;
void record_guest_frame(const EmuEnvState &) noexcept;
void record_video_decoded(const EmuEnvState &) noexcept;
int64_t guest_clock_ns() noexcept;
void set_guest_speed(EmuEnvState &, uint32_t times);
void record_vblank(const EmuEnvState &) noexcept;
void record_gpu_batch(const renderer::State &) noexcept;
void record_cpu_work(const MemState *, uint64_t instructions, uint64_t blocks, uint64_t backend_elapsed_ns) noexcept;
void native_cpu_metrics_available(const MemState *) noexcept;
bool native_renderer_wait(renderer::State &);
void native_renderer_wake(renderer::State &) noexcept;
void native_queue_wake(renderer::State &) noexcept;
bool native_sync_wait(renderer::State &, const SceGxmSyncObject &, uint32_t timestamp) noexcept;
void native_sync_done(const SceGxmSyncObject &) noexcept;
std::unique_ptr<renderer::CommandList> native_next_command_list(renderer::State &, int fallback_microseconds);
int native_queue_wait_microseconds(const renderer::State &, int fallback) noexcept;
class NativeRenderScope {
    renderer::State &state;
public:
    explicit NativeRenderScope(renderer::State &);
    ~NativeRenderScope();
};
}
