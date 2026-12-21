// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <thread>
#include <utility>
#include "audio_core/frame_gate.h"
#include "audio_core/opus/decoder.h"
#include "audio_core/state_snapshot.h"
#include "common/alignment.h"
#include "common/cityhash.h"
#include "common/logging.h"
#include "common/scope_exit.h"
#include "common/settings.h"
#include "common/fiber.h"
#include "core/core.h"
#include "core/core_timing.h"
#include "core/cpu_manager.h"
#include "core/file_sys/vfs/vfs_write_guard.h"
#include "core/hardware_properties.h"
#include "core/hle/kernel/k_address_arbiter.h"
#include "core/hle/kernel/k_client_port.h"
#include "core/hle/kernel/k_client_session.h"
#include "core/hle/kernel/k_condition_variable.h"
#include "core/hle/kernel/k_event.h"
#include "core/hle/kernel/k_handle_table.h"
#include "core/hle/kernel/k_hardware_timer.h"
#include "core/hle/kernel/k_light_lock.h"
#include "core/hle/kernel/k_memory_block.h"
#include "core/hle/kernel/k_object_name.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/kernel/k_readable_event.h"
#include "core/hle/kernel/k_scheduler.h"
#include "core/hle/kernel/k_scoped_resource_reservation.h"
#include "core/hle/kernel/k_server_session.h"
#include "core/hle/kernel/k_session.h"
#include "core/hle/kernel/k_shared_memory.h"
#include "core/hle/kernel/k_synchronization_object.h"
#include "core/hle/kernel/k_thread.h"
#include "core/hle/kernel/k_thread_queue.h"
#include "core/hle/kernel/k_transfer_memory.h"
#include "core/hle/kernel/kernel.h"
#include "core/hle/kernel/svc_results.h"
#include "core/hle/service/am/applet_manager.h"
#include "core/hle/service/nvdrv/core/container.h"
#include "core/hle/service/nvdrv/core/syncpoint_manager.h"
#include "core/hle/service/nvdrv/nvdrv.h"
#include "core/hle/service/nvdrv/nvdrv_interface.h"
#include "core/hle/service/nvnflinger/binder.h"
#include "core/hle/service/nvnflinger/buffer_queue_producer.h"
#include "core/hle/service/nvnflinger/hos_binder_driver_server.h"
#include "core/hle/service/psc/time/service_manager.h"
#include "core/hle/service/server_manager.h"
#include "core/hle/service/sm/sm.h"
#include "core/hle/service/sockets/bsd.h"
#include "video_core/control/channel_state.h"
#include "video_core/dma_pusher.h"
#include "video_core/engines/fermi_2d.h"
#include "video_core/engines/kepler_compute.h"
#include "video_core/engines/kepler_memory.h"
#include "video_core/engines/maxwell_3d.h"
#include "video_core/engines/maxwell_dma.h"
#include "video_core/gpu.h"
#include "video_core/rasterizer_interface.h"
#include "video_core/host1x/host1x.h"
#include "video_core/host1x/syncpoint_manager.h"
#include "core/memory.h"
#include "core/perf_stats.h"
#include "core/savestate/activity.h"
#include "core/savestate/guest_threads.h"
#include "core/savestate/ipc_journal.h"
#include "core/savestate/journal_policy.h"
#include "core/savestate/memory_state.h"
#include "core/savestate/nvdrv_state.h"
#include "core/savestate/restore_hints.h"
#include "core/savestate/savestate.h"
#include "core/savestate/service_gate.h"
#include "core/savestate/save_inventory.h"
#include "core/savestate/state_file.h"
#include "core/savestate/state_io.h"

namespace Core::SaveState {

namespace {

using Clock = std::chrono::steady_clock;

constexpr u32 ContentVersion = 8;

constexpr u32 OldestReadableVersion = 7;
constexpr bool ReadsVersion7(u32 version) {
    return version == 7;
}

constexpr u32 Tag(char a, char b, char c, char d) {
    return u32(u8(a)) | (u32(u8(b)) << 8) | (u32(u8(c)) << 16) | (u32(u8(d)) << 24);
}
constexpr u32 TagMeta = Tag('M', 'E', 'T', 'A');
constexpr u32 TagThreads = Tag('T', 'H', 'R', 'D');
constexpr u32 TagObjects = Tag('K', 'O', 'B', 'J');
constexpr u32 TagHandles = Tag('H', 'N', 'D', 'L');
constexpr u32 TagJournal = Tag('J', 'R', 'N', 'L');
constexpr u32 TagDecoders = Tag('O', 'P', 'U', 'S');
constexpr size_t MaxHistoryLength = 20000;
size_t MaxHistory() {
    return MaxHistoryLength;
}
constexpr u32 TagMemory = Tag('M', 'E', 'M', 'I');
constexpr u32 TagEqual = Tag('E', 'Q', 'U', 'L');
constexpr u32 TagServices = Tag('S', 'R', 'V', 'C');
constexpr u32 TagGpu = Tag('G', 'P', 'U', 'C');
constexpr u32 TagSaves = Tag('S', 'A', 'V', 'E');
constexpr u32 TagDriver = Tag('N', 'V', 'D', 'M');
constexpr u32 TagEvents = Tag('N', 'V', 'E', 'V');
constexpr u32 TagAudio = Tag('A', 'U', 'D', 'I');

struct Meta {
    RestoreHints hints;
    s64 guest_time_ns{};
    u64 next_guest_serial{};
    u64 next_thread_id{};
    u32 docked{};
    u32 language{};
};

struct SavedThread {
    u64 origin{};
    u64 thread_id{};
    u8 phase{};
    u8 kind{};
    u8 svc_id{};
    u8 on_condition_variable{};
    u8 user_suspended{};
    u8 reserved[3]{};
    s32 priority{};
    s32 base_priority{};
    s32 ideal_core{};
    s32 synced_index{};
    u64 affinity_mask{};
    u64 tls_address{};
    u64 address{};
    u64 key{};
    u32 value{};
    u32 wait_result{};
    u64 lock_owner_thread_id{};
    s64 timer_remaining_ns{};
    Kernel::Svc::ThreadContext context{};
};

struct ThreadFile {
    SavedThread t;
    std::vector<u64> wait_objects;
};

struct SavedObject {
    u64 origin{};
    u32 class_token{};
    u8 signaled{};
    u8 reserved[3]{};
    u64 related_origin{};
    u64 address{};
    u64 size{};
    u32 permission{};
    u32 reserved2{};
};

struct SavedHandle {
    u32 handle{};
    u32 reserved{};
    u64 origin{};
};

static_assert(sizeof(Meta) == 192);
static_assert(sizeof(SavedThread) == 896);
static_assert(sizeof(SavedObject) == 48);
static_assert(sizeof(SavedHandle) == 16);

constexpr u64 LayoutFingerprint() {
    u64 h = 0xCBF29CE484222325ULL;
    for (const u64 size : {sizeof(Meta), sizeof(SavedThread), sizeof(SavedObject), sizeof(SavedHandle),
                           sizeof(SavedBlock), sizeof(ProcessLayout), sizeof(InputObject),
                           sizeof(std::size_t)}) {
        h = (h ^ size) * 0x100000001B3ULL;
    }
    return h;
}

std::string Hex(u64 v) {
    return std::format("{:016X}", v);
}

u64 CodeHash(Kernel::KProcess& process, const MemoryMap& image) {
    u64 hash = 0;
    auto& memory = process.GetMemory();
    std::vector<u8> bytes;
    for (const auto& b : image.blocks) {
        if ((b.state & static_cast<u32>(Kernel::KMemoryState::Mask)) !=
            static_cast<u32>(Kernel::Svc::MemoryState::Code)) {
            continue;
        }
        bytes.resize(b.size);
        memory.ReadBlockUnsafe(b.address, bytes.data(), b.size);
        hash ^= Common::CityHash64(reinterpret_cast<const char*>(bytes.data()), bytes.size()) +
                0x9E3779B97F4A7C15ULL + (hash << 6) + (hash >> 2);
    }
    return hash;
}

std::vector<u32> MessageHandles(std::span<const u32> words) {
    std::vector<u32> out;
    if (words.size() < 3 || (words[1] & 0x80000000u) == 0) {
        return out;
    }
    const u32 desc = words[2];
    size_t pos = 3;
    if ((desc & 1) != 0) {
        pos += 2;
    }
    const u32 copies = (desc >> 1) & 0xF;
    const u32 moves = (desc >> 5) & 0xF;
    for (u32 i = 0; i < copies + moves && pos < words.size(); ++i) {
        out.push_back(words[pos++]);
    }
    return out;
}

struct SyncpointValues {
    u32 guest{};
    u32 host{};
    u32 counter_min{};
    u32 counter_max{};
};
static_assert(sizeof(SyncpointValues) == 16);

std::shared_ptr<Service::Nvidia::Module> NvdrvModule(Core::System& system) {
    auto nvdrv = system.ServiceManager().GetService<Service::Nvidia::NVDRV>("nvdrv:s", true);
    return nvdrv ? nvdrv->GetModule() : nullptr;
}

void SaveDecoders(StateWriter& w) {
    const auto decoders = AudioCore::OpusDecoder::OpusDecoder::Live();
    w.Put<u64>(decoders.size());
    for (const auto* decoder : decoders) {
        w.PutBytes(decoder->SaveSnapshot());
    }
}

std::string DecodersFault(std::span<const u8> data,
                          const std::vector<AudioCore::OpusDecoder::OpusDecoder*>* live) {
    StateReader r{data};
    const u64 count = r.Get<u64>();
    if (!r.Ok() || count > 64 || (live != nullptr && count != live->size())) {
        return std::format("{} audio decoders instead of {}", live != nullptr ? live->size() : 0,
                           count);
    }
    for (u64 i = 0; i < count; ++i) {
        const auto bytes = r.GetBytes(16u << 20);
        if (!r.Ok() || bytes.empty()) {
            return "the audio decoders cannot be read";
        }
        if (live != nullptr && !(*live)[i]->RestoreSnapshot(bytes)) {
            return std::format("audio decoder {} was opened differently", i + 1);
        }
    }
    return r.AtEnd() ? std::string{} : "the audio decoders cannot be read";
}

void CaptureServices(Core::System& system, StateWriter& w) {
    auto& host1x_sync = system.Host1x().GetSyncpointManager();
    auto module = NvdrvModule(system);
    std::vector<SyncpointValues> values(Tegra::Host1x::SyncpointManager::SyncpointCount());
    for (u32 id = 0; id < values.size(); ++id) {
        values[id].guest = host1x_sync.GetGuestSyncpointValue(id);
        values[id].host = host1x_sync.GetHostSyncpointValue(id);
        if (module && id < Service::Nvidia::NvCore::SyncpointManager::Count()) {
            const auto [mn, mx] = module->GetContainer().GetSyncpointManager().GetCounters(id);
            values[id].counter_min = mn;
            values[id].counter_max = mx;
        }
    }
    w.PutVector(values);

    const auto binders = Service::Nvnflinger::HosBinderDriverServer::AllBinders();
    w.Put<u64>(binders.size());
    for (const auto& [id, binder] : binders) {
        w.Put<s32>(id);
        w.PutBytes(binder->SaveSnapshot());
    }
}

bool RestoreServices(Core::System& system, std::span<const u8> data, std::string& error) {
    StateReader r{data};
    const auto values = r.GetVector<SyncpointValues>(1024);
    const u64 count = r.Get<u64>();
    if (!r.Ok() || values.size() != Tegra::Host1x::SyncpointManager::SyncpointCount() ||
        count > 1024) {
        error = "service section is damaged";
        return false;
    }
    std::vector<std::pair<s32, std::vector<u8>>> binders;
    for (u64 i = 0; i < count; ++i) {
        const s32 id = r.Get<s32>();
        const auto bytes = r.GetBytes(1u << 20);
        binders.emplace_back(id, std::vector<u8>(bytes.begin(), bytes.end()));
    }
    if (!r.Ok() || !r.AtEnd()) {
        error = "service section is damaged";
        return false;
    }

    auto& host1x_sync = system.Host1x().GetSyncpointManager();
    auto module = NvdrvModule(system);
    for (u32 id = 0; id < values.size(); ++id) {
        host1x_sync.RestoreSyncpoint(id, values[id].guest, values[id].host);
        if (module && id < Service::Nvidia::NvCore::SyncpointManager::Count()) {
            module->GetContainer().GetSyncpointManager().RestoreCounters(
                id, values[id].counter_min, values[id].counter_max);
        }
    }
    const auto live = Service::Nvnflinger::HosBinderDriverServer::AllBinders();
    for (const auto& [id, bytes] : binders) {
        auto it = std::find_if(live.begin(), live.end(), [id](const auto& b) { return b.first == id; });
        if (it == live.end()) {
            if (!bytes.empty()) {
                error = std::format("display binder {} was not rebuilt", id);
                return false;
            }
            continue;
        }
        if (!it->second->RestoreSnapshot(bytes)) {
            error = std::format("display binder {} cannot take its saved state", id);
            return false;
        }
    }
    return true;
}

template <typename T>
std::span<const u8> BytesOf(const T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    return {reinterpret_cast<const u8*>(&value), sizeof(T)};
}

template <typename T>
bool CopyInto(T& value, std::span<const u8> bytes) {
    static_assert(std::is_trivially_copyable_v<T>);
    if (bytes.size() != sizeof(T)) {
        return false;
    }
    std::memcpy(&value, bytes.data(), sizeof(T));
    return true;
}

void CaptureGpu(Core::System& system, StateWriter& w) {
    const auto channels = system.GPU().GetChannels();
    std::vector<std::shared_ptr<Tegra::Control::ChannelState>> live;
    for (const auto& c : channels) {
        if (c->initialized && c->payload) {
            live.push_back(c);
        }
    }
    w.Put<u64>(live.size());
    for (const auto& c : live) {
        auto& p = *c->payload;
        w.Put<s32>(c->bind_id);
        w.PutBytes(p.maxwell_3d.SaveSnapshot());
        w.PutBytes(BytesOf(p.fermi_2d.regs));
        w.PutBytes(BytesOf(p.kepler_compute.regs));
        w.PutBytes(p.maxwell_dma.RegisterBytes());
        w.PutBytes(BytesOf(p.kepler_memory.regs));
        w.PutBytes(p.dma_pusher.GetPuller().SaveSnapshot());
        static_assert(sizeof(p.fermi_2d.regs) == 2400);
        static_assert(sizeof(p.kepler_compute.regs) == 13280);
        static_assert(sizeof(p.kepler_memory.regs) == 508);
    }
}

bool RestoreGpu(Core::System& system, std::span<const u8> data, std::string& error) {
    StateReader r{data};
    const u64 count = r.Get<u64>();
    if (!r.Ok() || count > 64) {
        error = "GPU section is damaged";
        return false;
    }
    const auto channels = system.GPU().GetChannels();
    for (u64 i = 0; i < count; ++i) {
        const s32 id = r.Get<s32>();
        const auto maxwell = r.GetBytes(64u << 20);
        const auto fermi = r.GetBytes(1u << 20);
        const auto compute = r.GetBytes(1u << 20);
        const auto dma = r.GetBytes(1u << 20);
        const auto inline_mem = r.GetBytes(1u << 20);
        const auto puller = r.GetBytes(1u << 20);
        if (!r.Ok()) {
            error = "GPU section is damaged";
            return false;
        }
        auto it = std::find_if(channels.begin(), channels.end(),
                               [id](const auto& c) { return c->bind_id == id; });
        if (it == channels.end() || !(*it)->initialized || !(*it)->payload) {
            error = std::format("GPU channel {} was not rebuilt", id);
            return false;
        }
        auto& p = *(*it)->payload;
        auto dma_regs = p.maxwell_dma.RegisterBytes();
        if (!p.maxwell_3d.RestoreSnapshot(maxwell) || !CopyInto(p.fermi_2d.regs, fermi) ||
            !CopyInto(p.kepler_compute.regs, compute) || dma.size() != dma_regs.size() ||
            !CopyInto(p.kepler_memory.regs, inline_mem) ||
            !p.dma_pusher.GetPuller().RestoreSnapshot(p.dma_pusher, puller)) {
            error = std::format("GPU channel {} cannot take its saved state", id);
            return false;
        }
        std::memcpy(dma_regs.data(), dma.data(), dma.size());
    }
    if (!r.AtEnd()) {
        error = "GPU section is damaged";
        return false;
    }
    return true;
}

bool MeasureRequested() {
    return false;
}

class HeldGame {
public:
    HeldGame(Core::System& system_, const SaveControl& control_)
        : system{system_}, control{control_}, was_paused{system_.IsPaused()} {}
    ~HeldGame() {
        LetGo();
    }
    HeldGame(const HeldGame&) = delete;
    HeldGame& operator=(const HeldGame&) = delete;

    bool Cancelled() const {
        return control.cancel != nullptr && control.cancel->load();
    }
    void LetGo() {
        if (std::exchange(done, true)) {
            return;
        }
        if (control.resume) {
            control.resume();
        } else if (was_paused != system.IsPaused()) {
            if (was_paused) {
                system.Pause();
            } else {
                system.Run();
            }
        }
        if (sound) {
            AudioCore::FrameGate::Instance().Release();
        }
        if (services) {
            ServiceGate::Instance().Release();
        }
    }

    Core::System& system;
    const SaveControl& control;
    const bool was_paused;
    bool services{};
    bool sound{};

private:
    bool done{};
};

bool ReachSafePoint(HeldGame& held, Kernel::KProcess& process,
                    std::vector<GuestThreadRecord>& records, std::string& reason) {
    auto& system = held.system;
    auto& gate = ServiceGate::Instance();
    auto& audio = AudioCore::FrameGate::Instance();
    const auto deadline = Clock::now() + std::chrono::seconds(3);
    const auto give_up_turn = [&] {
        if (held.was_paused) {
            system.Run();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            system.Pause();
        }
    };
    int tries = 0;
    for (; Clock::now() < deadline && !held.Cancelled(); ++tries) {
        if (tries != 0) {
            LOG_DEBUG(Core, "No safe point yet: {}", reason);
        }
        held.services = gate.Hold(std::chrono::milliseconds(300));
        if (!held.services) {
            reason = "services stay busy";
            give_up_turn();
            continue;
        }
        if (held.was_paused) {
            system.Run();
        }
        held.sound = audio.Hold(std::chrono::milliseconds(200));
        if (!held.sound) {
            reason = "the sound stays busy";
            held.services = false;
            gate.Release();
            give_up_turn();
            continue;
        }
        system.Pause();
        if (Service::ServerManager::HasDeferredRequests()) {
            reason = "a service request is waiting for another service";
        } else if (CaptureGuestThreads(system, process, records, reason, true)) {
            const auto t_gpu = Clock::now();
            const auto written = system.GPU().DrainAndWriteBack();
            LOG_INFO(Core, "GPU results written back: {} images ({} left), {} MiB, {} ms",
                     written.images, written.images_left, written.bytes >> 20,
                     std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t_gpu)
                         .count());
            if (CaptureGuestThreads(system, process, records, reason, true)) {
                LOG_INFO(Core, "Safe point after {} other tries, last: {}", tries, reason);
                return true;
            }
        }
        system.Run();
        held.sound = false;
        audio.Release();
        held.services = false;
        gate.Release();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        if (held.was_paused) {
            system.Pause();
        }
    }
    return false;
}

}

bool SaveState(Core::System& system, const std::filesystem::path& path, SaveReport& report,
               StateError& error, const SaveControl& control) {
    auto* process = system.ApplicationProcess();
    auto& journal = IpcJournal::Instance();
    if (process == nullptr) {
        error.message = "no application is running";
        return false;
    }
    if (std::string why; !CanDescribeThreads(system, why)) {
        error = {StateErrorKind::Unsupported, why};
        return false;
    }
    if (!journal.IsEnabled() || journal.IsIncomplete()) {
        error = {StateErrorKind::Unsupported, "this session has no service history"};
        return false;
    }
    if (SecondsSinceVideoDecode() < 2.0) {
        error = {StateErrorKind::VideoPlaying, "a video is playing"};
        return false;
    }
    if (IsLibraryAppletOpen()) {
        error = {StateErrorKind::AppletOpen, "a system screen is open"};
        return false;
    }
    if (Service::Sockets::BSD_USA::AnySocketOpen()) {
        error = {StateErrorKind::NetworkInUse, "the game is using the network"};
        return false;
    }
    if (SecondsSinceSaveDataChange() < 1.0) {
        error = {StateErrorKind::GameSaving, "the game is writing its save data"};
        return false;
    }
    for (const auto& open : OpenFiles()) {
        if (open.writable && IsSaveDataPath(open.path)) {
            LOG_INFO(Core, "Open for writing: {}", open.path);
            error = {StateErrorKind::GameSaving, "the game has its save data open for writing"};
            return false;
        }
    }
    auto& kernel = system.Kernel();

    StateFileWriter file;
    const auto file_error = [&] {
        error = file.Error() == StateFileError::NoSpace
                    ? StateError{StateErrorKind::NoSpace, "not enough space for the state file"}
                    : StateError{StateErrorKind::Storage, "the state file cannot be written"};
        return false;
    };
    if (!file.Open(path)) {
        return file_error();
    }

    const auto cancelled = [&] {
        error = {StateErrorKind::Other, "the game is ending"};
        return false;
    };

    const auto t0 = Clock::now();
    HeldGame held{system, control};
    std::vector<GuestThreadRecord> records;
    std::string reason;
    if (!ReachSafePoint(held, *process, records, reason)) {
        if (held.Cancelled()) {
            return cancelled();
        }
        error = {StateErrorKind::Busy, "no safe moment found (" + reason + ")"};
        return false;
    }
    const auto t_paused = Clock::now();
    Clock::time_point t_map{};
    Clock::time_point t_objects{};
    Clock::time_point t_list{};
    Clock::time_point t_code{};

    Meta meta;
    std::vector<ThreadFile> threads;
    std::vector<SavedObject> objects;
    std::vector<SavedHandle> handles;
    Kernel::KHandleTable::AllocationState allocation;
    MemoryMap image;
    MemoryStats memory_stats;
    std::vector<EqualMemory> equal;
    u64 code_hash = 0;
    std::vector<JournalEntry> history;
    std::vector<SaveFileRecord> saves;
    StateWriter services;
    StateWriter gpu_state;
    StateWriter driver;
    StateWriter driver_events;
    std::vector<u8> audio;
    StateWriter decoders;
    bool ok = true;
    {
        image = CaptureMap(*process);
        t_map = Clock::now();
        meta.hints.code_address = GetInteger(process->GetEntryPoint());
        meta.hints.main_thread_stack_size = process->GetMainStackSize();
        meta.hints.process_local_region = GetInteger(process->GetProcessLocalRegionAddress());
        meta.hints.layout = image.layout;
        meta.guest_time_ns = system.CoreTiming().GetGlobalTimeNs().count();
        const s64 timer_now = kernel.HardwareTimer().GetTick();

        std::map<u64, Kernel::KAutoObject*> reachable;
        auto& table = process->GetHandleTable();
        allocation = table.GetAllocationState();
        table.ForEachObject([&](Kernel::Handle handle, Kernel::KAutoObject* obj) {
            const u64 origin = journal.OriginOf(*obj);
            handles.push_back({handle, 0, origin});
            reachable[origin] = obj;
        });

        for (const auto& r : records) {
            ThreadFile f;
            auto& t = f.t;
            t.origin = journal.OriginOf(*r.thread);
            reachable[t.origin] = r.thread;
            t.thread_id = r.thread_id;
            t.phase = static_cast<u8>(r.phase);
            t.kind = static_cast<u8>(r.kind);
            t.svc_id = r.svc_id;
            t.on_condition_variable = r.on_condition_variable;
            t.user_suspended = r.thread->IsSuspendRequested(Kernel::SuspendType::Thread);
            t.priority = r.priority;
            t.base_priority = r.base_priority;
            s32 ideal{};
            u64 mask{};
            (void)r.thread->GetCoreMask(kernel, &ideal, &mask);
            t.ideal_core = ideal;
            t.affinity_mask = mask;
            t.synced_index = r.synced_index;
            t.tls_address = GetInteger(r.thread->GetTlsAddress());
            t.address = r.address;
            t.key = r.key;
            t.value = r.value;
            t.wait_result = r.wait_result.raw;
            t.lock_owner_thread_id = r.lock_owner != nullptr ? r.lock_owner->GetThreadId() : 0;
            t.timer_remaining_ns = r.timer_time > 0 ? std::max<s64>(0, r.timer_time - timer_now) : -1;
            t.context = r.context;
            for (auto* obj : r.objects) {
                const u64 origin = journal.OriginOf(*obj);
                f.wait_objects.push_back(origin);
                reachable[origin] = obj;
            }
            threads.push_back(std::move(f));
        }

        for (const auto& [origin, obj] : reachable) {
            SavedObject o;
            o.origin = origin;
            o.class_token = static_cast<u32>(obj->GetTypeObj().GetClassToken());
            if (auto* ev = obj->DynamicCast<Kernel::KEvent*>(); ev != nullptr) {
                o.related_origin = journal.OriginOf(ev->GetReadableEvent());
                Kernel::KScopedSchedulerLock sl{kernel};
                o.signaled = ev->GetReadableEvent().IsSignaled(kernel);
            } else if (auto* rev = obj->DynamicCast<Kernel::KReadableEvent*>(); rev != nullptr) {
                o.related_origin = rev->GetParent() != nullptr && Origin::IsGuest(origin)
                                       ? journal.OriginOf(*rev->GetParent())
                                       : 0;
                Kernel::KScopedSchedulerLock sl{kernel};
                o.signaled = rev->IsSignaled(kernel);
            } else if (auto* tm = obj->DynamicCast<Kernel::KTransferMemory*>(); tm != nullptr) {
                o.address = GetInteger(tm->GetSourceAddress());
                o.size = tm->GetSize();
                o.permission = static_cast<u32>(tm->GetOwnerPermission());
            } else if (auto* shm = obj->DynamicCast<Kernel::KSharedMemory*>(); shm != nullptr) {
                o.size = shm->GetSize();
                for (const auto& b : image.blocks) {
                    if ((b.state & static_cast<u32>(Kernel::KMemoryState::Mask)) !=
                        static_cast<u32>(Kernel::Svc::MemoryState::Shared)) {
                        continue;
                    }
                    Kernel::KPhysicalAddress pa{};
                    if (process->GetPageTable().GetPhysicalAddress(&pa, b.address) &&
                        pa == shm->GetPhysicalAddress()) {
                        o.address = b.address;
                        o.permission = b.permission;
                        break;
                    }
                }
            } else if (obj->DynamicCast<Kernel::KThread*>() != nullptr ||
                       obj->DynamicCast<Kernel::KClientSession*>() != nullptr) {
            } else {
                error = {StateErrorKind::Unsupported,
                         std::format("the game holds a {} that cannot be saved yet",
                                     obj->GetTypeName())};
                ok = false;
            }
            objects.push_back(o);
        }

        t_objects = Clock::now();
        CaptureServices(system, services);
        CaptureGpu(system, gpu_state);
        audio = AudioCore::SaveAudioState();
        SaveDecoders(decoders);
        if (auto module = NvdrvModule(system); module != nullptr) {
            SaveDriverMemory(*module, driver);
            SaveDriverEvents(*module, driver_events);
        }

        history = journal.Snapshot();
        if (history.size() > MaxHistory()) {
            error = {StateErrorKind::Unsupported,
                     std::format("the service history is too long ({} requests)", history.size())};
            ok = false;
        }
        meta.next_guest_serial = journal.NextGuestSerial();
        meta.next_thread_id = kernel.PeekNextThreadId();
        meta.docked = Settings::IsDockedMode();
        meta.language = static_cast<u32>(Settings::values.language_index.GetValue());
    }
    const auto t_memory = Clock::now();
    if (ok) {
        saves = ListSaveFiles(system, system.GetApplicationProcessProgramID());
        t_list = Clock::now();
        code_hash = CodeHash(*process, image);
        t_code = Clock::now();
        if (!WriteContents(*process, image, file, equal, memory_stats, control.cancel)) {
            held.Cancelled() ? cancelled() : file_error();
            ok = false;
        }
    }
    const auto t_memory_end = Clock::now();
    const u64 sum = ok && MeasureRequested() ? ChecksumContents(*process, image) : 0;
    StateFileHeader header;
    header.content_version = ContentVersion;
    header.layout = LayoutFingerprint() ^ AudioCore::AudioStateLayout();
    header.identity.title_id = system.GetApplicationProcessProgramID();
    header.identity.build_id = system.GetApplicationProcessBuildID();
    header.identity.code_hash = code_hash;
    held.LetGo();
    const auto t_resumed = Clock::now();
    if (!ok) {
        return false;
    }

    {
        StateWriter w;
        w.Put(meta);
        file.AddSection(TagMeta, w.Data());
    }
    {
        StateWriter w;
        w.Put<u64>(threads.size());
        for (const auto& f : threads) {
            w.Put(f.t);
            w.PutVector(f.wait_objects);
        }
        file.AddSection(TagThreads, w.Data());
    }
    {
        StateWriter w;
        w.PutVector(objects);
        file.AddSection(TagObjects, w.Data());
    }
    {
        StateWriter w;
        w.PutVector(handles);
        w.Put(allocation.next_linear_id);
        w.Put(allocation.max_count);
        w.PutVector(allocation.free_order);
        file.AddSection(TagHandles, w.Data());
    }
    u64 journal_bytes = 0;
    {
        StateWriter w;
        WriteJournal(w, history);
        journal_bytes = w.Data().size();
        file.AddSection(TagJournal, w.Data());
    }
    file.AddSection(TagServices, services.Data());
    file.AddSection(TagGpu, gpu_state.Data());
    file.AddSection(TagDriver, driver.Data());
    file.AddSection(TagEvents, driver_events.Data());
    file.AddSection(TagAudio, audio);
    file.AddSection(TagDecoders, decoders.Data());
    {
        StateWriter w;
        WriteMemoryMap(w, image);
        file.AddSection(TagMemory, w.Data());
    }
    {
        StateWriter w;
        w.PutVector(equal);
        file.AddSection(TagEqual, w.Data());
    }
    {
        StateWriter w;
        WriteSaveList(w, saves);
        file.AddSection(TagSaves, w.Data());
    }

    const auto t_check = Clock::now();
    bool refused = false;
    const bool placed = file.Commit(header, [&](const std::filesystem::path& part) {
        refused = !CanBeLoaded(part, error);
        LOG_INFO(Core, "State checked before it is kept: {} ms",
                 std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t_check).count());
        return !refused;
    });
    if (!placed) {
        return refused ? false : file_error();
    }
    LOG_INFO(Core, "State memory: {} MiB mapped, {} MiB touched, {} MiB stored in {} pieces, {} ms; "
                   "{} MiB found twice; history {} KiB; file {} MiB; contents {:016X}",
             memory_stats.mapped_bytes >> 20, memory_stats.read_bytes >> 20,
             memory_stats.stored_bytes >> 20, memory_stats.pieces,
             std::chrono::duration_cast<std::chrono::milliseconds>(t_memory_end - t_memory).count(),
             memory_stats.equal_bytes >> 20, journal_bytes >> 10, file.BytesWritten() >> 20, sum);
    const auto ms = [](auto from, auto to) {
        return std::chrono::duration_cast<std::chrono::milliseconds>(to - from).count();
    };
    report = {.paused_ms = static_cast<u64>(ms(t0, t_resumed)),
              .total_ms = static_cast<u64>(ms(t0, Clock::now())),
              .bytes = file.BytesWritten()};
    LOG_INFO(Core, "State steps in ms: address space {}, objects {}, services and GPU {}, save "
                   "files {}, code {}, contents {}, check {}",
             ms(t_paused, t_map), ms(t_map, t_objects), ms(t_objects, t_memory),
             ms(t_memory, t_list), ms(t_list, t_code), ms(t_code, t_memory_end),
             ms(t_memory_end, t_resumed));
    LOG_INFO(Core, "State saved: paused {} ms (reaching a safe point {} ms), {} threads, {} objects, "
                   "{} handles, {} requests, total {} ms",
             std::chrono::duration_cast<std::chrono::milliseconds>(t_resumed - t_paused).count(),
             std::chrono::duration_cast<std::chrono::milliseconds>(t_paused - t0).count(),
             threads.size(), objects.size(), handles.size(), history.size(),
             std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count());
    return true;
}

class PendingLoad {
public:
    StateFileReader file;
    Meta meta;
    std::vector<ThreadFile> threads;
    std::vector<SavedObject> objects;
    std::vector<SavedHandle> handles;
    Kernel::KHandleTable::AllocationState allocation;
    std::vector<JournalEntry> history;
    MemoryMap image;
    std::vector<EqualMemory> equal;
    std::vector<SaveFileRecord> saves;
    std::optional<FileSys::ScopedWriteBlock> no_writes;

    u32 Version() const {
        return file.Header().content_version;
    }
};

void PendingLoadDeleter::operator()(PendingLoad* p) const {
    delete p;
}

bool IsCurrentState(const std::filesystem::path& path, StateError& error) {
    StateFileReader reader;
    switch (reader.OpenHeader(path)) {
    case StateFileError::None:
        break;
    case StateFileError::Open:
        error = {StateErrorKind::Storage, "the state file cannot be opened"};
        return false;
    case StateFileError::OtherVersion:
        error = {StateErrorKind::OtherVersion, "made by another version of the app"};
        return false;
    default:
        error = {StateErrorKind::Damaged, "the state file is damaged"};
        return false;
    }
    if (reader.Header().content_version < OldestReadableVersion ||
        reader.Header().content_version > ContentVersion ||
        reader.Header().layout != (LayoutFingerprint() ^ AudioCore::AudioStateLayout())) {
        error = {StateErrorKind::OtherVersion, "made by another version of the app"};
        return false;
    }
    return true;
}

namespace {

template <typename T>
bool IsA(const SavedObject& o) {
    return o.class_token == static_cast<u32>(T::GetStaticTypeObj().GetClassToken());
}

bool IsMapped(const MemoryMap& image, u64 address, u64 size) {
    const u64 end = address + size;
    for (const auto& b : image.blocks) {
        if (address >= end) {
            break;
        }
        if (b.address <= address && address < b.address + b.size) {
            address = b.address + b.size;
        }
    }
    return size != 0 && address >= end;
}

std::string ContentsFault(const PendingLoad& p) {
    if (p.history.size() > MaxHistory()) {
        return std::format("the service history is too long ({} requests)", p.history.size());
    }
    if (!ReadsVersion7(p.Version())) {
        if (auto fault = DecodersFault(p.file.Section(TagDecoders), nullptr); !fault.empty()) {
            return fault;
        }
    }
    {
        StateReader r{p.file.Section(TagServices)};
        const auto values = r.GetVector<SyncpointValues>(1024);
        const u64 count = r.Get<u64>();
        if (!r.Ok() || values.size() != Tegra::Host1x::SyncpointManager::SyncpointCount() ||
            count > 1024) {
            return "the syncpoints do not fit";
        }
        for (u64 i = 0; r.Ok() && i < count; ++i) {
            const s32 id = r.Get<s32>();
            const auto bytes = r.GetBytes(1u << 20);
            if (!bytes.empty() && !Service::android::BufferQueueProducer::FitsSnapshot(bytes)) {
                return std::format("display queue {} does not fit", id);
            }
        }
        if (!r.Ok() || !r.AtEnd()) {
            return "the display queues cannot be read";
        }
    }
    {
        StateReader r{p.file.Section(TagGpu)};
        const u64 count = r.Get<u64>();
        for (u64 i = 0; r.Ok() && i < count; ++i) {
            const s32 id = r.Get<s32>();
            bool fits = Tegra::Engines::Maxwell3D::FitsSnapshot(r.GetBytes(64u << 20));
            for (const size_t size :
                 {sizeof(Tegra::Engines::Fermi2D::Regs), sizeof(Tegra::Engines::KeplerCompute::Regs),
                  Tegra::Engines::MaxwellDMA::RegisterSize(),
                  sizeof(Tegra::Engines::KeplerMemory::Regs)}) {
                fits &= r.GetBytes(1u << 20).size() == size;
            }
            fits &= Tegra::Engines::Puller::FitsSnapshot(r.GetBytes(1u << 20));
            if (!r.Ok() || !fits) {
                return std::format("GPU channel {} does not fit", id);
            }
        }
        if (!r.Ok() || !r.AtEnd()) {
            return "the GPU channels cannot be read";
        }
    }
    std::string fault;
    if (!DriverStateFits(p.file.Section(TagDriver), p.file.Section(TagEvents),
                         [&p](u64 address, u64 size) { return IsMapped(p.image, address, size); },
                         fault)) {
        return fault;
    }

    std::set<u64> known;
    std::set<u64> threads;
    for (const auto& f : p.threads) {
        known.insert(f.t.origin);
        if (!threads.insert(f.t.thread_id).second) {
            return std::format("thread {} is there twice", f.t.thread_id);
        }
        if (f.t.affinity_mask == 0 ||
            f.t.ideal_core >= static_cast<s32>(Core::Hardware::NUM_CPU_CORES)) {
            return std::format("thread {} has no core", f.t.thread_id);
        }
    }
    for (const auto& o : p.objects) {
        const bool event = IsA<Kernel::KEvent>(o) ||
                           IsA<Kernel::KReadableEvent>(o);
        if (Origin::IsGuest(o.origin) &&
            (event || IsA<Kernel::KTransferMemory>(o))) {
            known.insert(o.origin);
            if (event && o.related_origin != 0) {
                known.insert(o.related_origin);
            }
        }
    }
    const auto not_needed = [](const JournalEntry& e, size_t i) {
        const auto handles = MessageHandles(e.message);
        return i >= handles.size() || handles[i] == 0 || Kernel::Svc::IsPseudoHandle(handles[i]) ||
               e.input_objects[i].class_token ==
                   static_cast<u32>(Kernel::KTransferMemory::GetStaticTypeObj().GetClassToken());
    };
    if (fault = HistoryFault(p.history, known, not_needed); !fault.empty()) {
        return fault;
    }

    for (const auto& h : p.handles) {
        if (!known.contains(h.origin)) {
            return std::format("handle {:#x} refers to an object that nothing makes", h.handle);
        }
    }
    for (const auto& f : p.threads) {
        for (const u64 origin : f.wait_objects) {
            if (!known.contains(origin)) {
                return std::format("thread {} waits on an object that nothing makes", f.t.thread_id);
            }
        }
        const auto kind = static_cast<Kernel::KThreadWaitKind>(f.t.kind);
        const bool waits =
            f.t.phase == static_cast<u8>(GuestThreadRecord::Phase::Waiting) &&
            (kind == Kernel::KThreadWaitKind::LockOwner ||
             (kind == Kernel::KThreadWaitKind::ConditionVariable && !f.t.on_condition_variable));
        if (waits && !threads.contains(f.t.lock_owner_thread_id)) {
            return std::format("thread {} waits for a thread that is not there", f.t.thread_id);
        }
    }
    return {};
}

}

namespace {
PendingLoadPtr ReadState(const std::filesystem::path& path, StateError& error, bool memory) {
    const auto damaged = [&](const char* message) {
        error = {StateErrorKind::Damaged, message};
        return nullptr;
    };
    PendingLoadPtr p{new PendingLoad};
    switch (p->file.Open(path, ContentVersion, LayoutFingerprint() ^ AudioCore::AudioStateLayout(),
                         memory, OldestReadableVersion)) {
    case StateFileError::None:
        break;
    case StateFileError::Open:
        error = {StateErrorKind::Storage, "the state file cannot be opened"};
        return nullptr;
    case StateFileError::NotAState:
        return damaged("this is not a state file");
    case StateFileError::OtherVersion:
        error = {StateErrorKind::OtherVersion, "made by another version of the app"};
        return nullptr;
    default:
        return damaged("the state file is damaged");
    }
    for (const u32 tag : {TagMeta, TagThreads, TagObjects, TagHandles, TagJournal, TagMemory, TagEqual,
                          TagServices, TagGpu, TagSaves, TagDriver, TagEvents, TagAudio,
                          TagDecoders}) {
        if (!p->file.HasSection(tag) && !(tag == TagDecoders && ReadsVersion7(p->Version()))) {
            return damaged("the state file is incomplete");
        }
    }

    bool ok = true;
    {
        StateReader r{p->file.Section(TagMeta)};
        p->meta = r.Get<Meta>();
        ok &= r.Ok() && r.AtEnd();
    }
    {
        StateReader r{p->file.Section(TagThreads)};
        const u64 count = r.Get<u64>();
        if (count > 4096) {
            r.Fail();
        }
        for (u64 i = 0; r.Ok() && i < count; ++i) {
            ThreadFile t;
            t.t = r.Get<SavedThread>();
            t.wait_objects = r.GetVector<u64>(64);
            if (t.t.phase > static_cast<u8>(GuestThreadRecord::Phase::WaitEnded) ||
                t.t.kind > static_cast<u8>(Kernel::KThreadWaitKind::IpcRequest)) {
                r.Fail();
            }
            p->threads.push_back(std::move(t));
        }
        ok &= r.Ok() && r.AtEnd();
    }
    {
        StateReader r{p->file.Section(TagObjects)};
        p->objects = r.GetVector<SavedObject>(1u << 16);
        ok &= r.Ok() && r.AtEnd();
    }
    {
        StateReader r{p->file.Section(TagHandles)};
        p->handles = r.GetVector<SavedHandle>(Kernel::KHandleTable::MaxTableSize);
        p->allocation.next_linear_id = r.Get<u16>();
        p->allocation.max_count = r.Get<u16>();
        p->allocation.free_order = r.GetVector<s16>(Kernel::KHandleTable::MaxTableSize);
        ok &= r.Ok() && r.AtEnd();
    }
    if (!ok) {
        error = {StateErrorKind::Damaged, "the state file is damaged"};
        return nullptr;
    }
    {
        StateReader r{p->file.Section(TagJournal)};
        if (!ReadJournal(r, p->history, error.message) || !r.AtEnd()) {
            if (error.message.empty()) {
                error = {StateErrorKind::Damaged, "the state file is damaged"};
            }
            return nullptr;
        }
        PruneHistory(p->history);
    }
    {
        StateReader r{p->file.Section(TagMemory)};
        if (!ReadMemoryMap(r, p->image, error.message) || !r.AtEnd() ||
            !ContentsMatchMap(p->image, p->file) || p->image.layout != p->meta.hints.layout) {
            return damaged("the state file is damaged");
        }
    }
    {
        StateReader r{p->file.Section(TagEqual)};
        p->equal = r.GetVector<EqualMemory>(1u << 20);
        if (!r.Ok() || !r.AtEnd() || !EqualMemoryFits(p->image, p->equal)) {
            return damaged("the state file is damaged");
        }
    }
    {
        StateReader r{p->file.Section(TagSaves)};
        if (!ReadSaveList(r, p->saves)) {
            return damaged("the state file is damaged");
        }
    }
    if (const auto fault = ContentsFault(*p); !fault.empty()) {
        error = {StateErrorKind::Unsupported, "this state could not be loaded: " + fault};
        return nullptr;
    }
    return p;
}
}

bool CanBeLoaded(const std::filesystem::path& path, StateError& error) {
    return ReadState(path, error, false) != nullptr;
}

PendingLoadPtr OpenState(const std::filesystem::path& path, StateError& error) {
    return ReadState(path, error, true);
}

void BeginLoad(Core::System& system, PendingLoad& pending) {
    SetRestoreHints(pending.meta.hints);
}

namespace {

class ObjectMap {
public:
    explicit ObjectMap(Kernel::KernelCore& kernel) : m_kernel{kernel} {}
    ~ObjectMap() {
        for (auto& [origin, obj] : m_objects) {
            obj->Close(m_kernel);
        }
    }
    void Put(u64 origin, Kernel::KAutoObject* obj) {
        obj->Open(m_kernel);
        if (auto it = m_objects.find(origin); it != m_objects.end()) {
            it->second->Close(m_kernel);
            it->second = obj;
        } else {
            m_objects.emplace(origin, obj);
        }
    }
    void Adopt(u64 origin, Kernel::KAutoObject* obj) {
        Put(origin, obj);
        obj->Close(m_kernel);
    }
    Kernel::KAutoObject* Find(u64 origin) const {
        auto it = m_objects.find(origin);
        return it != m_objects.end() ? it->second : nullptr;
    }
    void Erase(u64 origin) {
        if (auto it = m_objects.find(origin); it != m_objects.end()) {
            it->second->Close(m_kernel);
            m_objects.erase(it);
        }
    }

private:
    Kernel::KernelCore& m_kernel;
    std::map<u64, Kernel::KAutoObject*> m_objects;
};

bool Failed(StateError& error, std::string message) {
    LOG_ERROR(Core, "State load failed: {}", message);
    error.message = std::move(message);
    return false;
}

bool IsMemoryState(const SavedBlock& b, Kernel::Svc::MemoryState s) {
    return (b.state & static_cast<u32>(Kernel::KMemoryState::Mask)) == static_cast<u32>(s);
}

bool RebuildAddressSpace(Kernel::KProcess& process, const MemoryMap& image, StateError& error) {
    using MS = Kernel::Svc::MemoryState;
    auto& pt = process.GetPageTable();
    const auto& l = image.layout;

    const auto fresh = CaptureBlocks(process);
    for (const auto& b : image.blocks) {
        if (!IsMemoryState(b, MS::Code) && !IsMemoryState(b, MS::CodeData)) {
            continue;
        }
        const bool found = std::any_of(fresh.begin(), fresh.end(), [&](const SavedBlock& f) {
            return f.address == b.address && f.size == b.size && f.state == b.state;
        });
        if (!found) {
            const bool inside = std::any_of(fresh.begin(), fresh.end(), [&](const SavedBlock& f) {
                return f.state == b.state && f.address <= b.address &&
                       b.address + b.size <= f.address + f.size;
            });
            if (!inside) {
                return Failed(error, std::format("program code differs at {:#x}", b.address));
            }
        }
    }

    if (l.current_heap_end > l.heap_region_start) {
        Kernel::KProcessAddress out{};
        if (pt.SetHeapSize(&out, l.current_heap_end - l.heap_region_start).IsError()) {
            return Failed(error, "the heap cannot be recreated");
        }
    }

    for (size_t i = 0; i < image.blocks.size();) {
        const auto& b = image.blocks[i];
        if (!(IsMemoryState(b, MS::Normal) && b.address >= l.alias_region_start &&
              b.address < l.alias_region_end)) {
            ++i;
            continue;
        }
        u64 start = b.address;
        u64 end = b.address + b.size;
        size_t j = i + 1;
        while (j < image.blocks.size() && image.blocks[j].address == end &&
               IsMemoryState(image.blocks[j], MS::Normal) && end < l.alias_region_end) {
            end += image.blocks[j].size;
            ++j;
        }
        if (pt.MapPhysicalMemory(start, end - start).IsError()) {
            return Failed(error, std::format("memory at {:#x} cannot be mapped", start));
        }
        i = j;
    }

    for (const auto& b : image.blocks) {
        if (!IsMemoryState(b, MS::Stack)) {
            continue;
        }
        Result rc = b.alias_source != 0 ? pt.MapMemory(b.address, b.alias_source, b.size)
                                         : pt.MapPages(b.address, b.size / 0x1000,
                                                       Kernel::KMemoryState::Stack,
                                                       Kernel::KMemoryPermission::UserReadWrite);
        if (rc.IsError()) {
            return Failed(error, std::format("stack at {:#x} cannot be mapped", b.address));
        }
    }

    for (const auto& b : image.blocks) {
        if (!IsMemoryState(b, MS::Normal) && !IsMemoryState(b, MS::CodeData)) {
            continue;
        }
        if ((b.attribute & static_cast<u8>(Kernel::KMemoryAttribute::Locked)) != 0) {
            continue;
        }
        const auto perm = static_cast<Kernel::Svc::MemoryPermission>(b.permission & 0x3);
        if (perm == Kernel::Svc::MemoryPermission::ReadWrite) {
            continue;
        }
        if (pt.SetMemoryPermission(b.address, b.size, perm).IsError()) {
            return Failed(error, std::format("memory at {:#x} keeps other permissions", b.address));
        }
    }

    constexpr auto OwnMarks = Kernel::KMemoryAttribute::Uncached |
                              Kernel::KMemoryAttribute::PermissionLocked;
    for (const auto& b : image.blocks) {
        const auto marks = static_cast<Kernel::KMemoryAttribute>(b.attribute) & OwnMarks;
        if (marks == Kernel::KMemoryAttribute::None) {
            continue;
        }
        if (pt.SetMemoryAttribute(b.address, b.size, marks, marks).IsError()) {
            return Failed(error, std::format("memory at {:#x} cannot be marked", b.address));
        }
    }
    return true;
}

bool ReplayRequest(Core::System& system, Kernel::KProcess& process, const JournalEntry& e,
                   Kernel::KThread* client, const SavedBlock& scratch, ObjectMap& objects,
                   u64& mismatches, StateError& error) {
    auto& kernel = system.Kernel();
    auto& memory = process.GetMemory();
    auto* session = objects.Find(e.target);
    auto* client_session = session != nullptr ? session->DynamicCast<Kernel::KClientSession*>()
                                              : nullptr;
    if (client_session == nullptr) {
        return Failed(error, std::format("service history refers to a missing session ({})", e.name));
    }

    std::vector<u32> message = e.message;
    std::map<u64, u64> moved;
    u64 room = scratch.address;
    bool fits = true;
    PlaceBuffers(message, [&](u64 address, u64 size) {
        if (memory.IsValidVirtualAddressRange(address, size)) {
            return address;
        }
        if (const auto it = moved.find(address); it != moved.end()) {
            return it->second;
        }
        const u64 place = room;
        room += Common::AlignUp(size, 0x1000);
        fits &= room <= scratch.address + scratch.size;
        moved[address] = place;
        return place;
    });
    if (!fits) {
        return Failed(error, std::format("no room for the buffers of {} command {}", e.name,
                                         e.command));
    }
    if (!moved.empty()) {
        LOG_DEBUG(Core, "Request {} {} command {} uses {} freed buffers", e.seq, e.name, e.command,
                  moved.size());
    }
    for (const auto& b : e.inputs) {
        const auto it = moved.find(b.address);
        const u64 address = it != moved.end() ? it->second : b.address;
        if (memory.IsValidVirtualAddressRange(address, b.bytes.size())) {
            memory.WriteBlock(address, b.bytes.data(), b.bytes.size());
        }
    }
    auto& table = process.GetHandleTable();
    std::vector<std::pair<Kernel::Handle, Kernel::KAutoObject*>> entries;
    const auto handles = MessageHandles(e.message);
    for (size_t i = 0; i < handles.size() && i < e.input_objects.size(); ++i) {
        if (Kernel::Svc::IsPseudoHandle(handles[i]) || handles[i] == 0) {
            continue;
        }
        const auto& in = e.input_objects[i];
        auto* obj = objects.Find(in.origin);
        if (obj == nullptr && in.class_token ==
                                  static_cast<u32>(Kernel::KTransferMemory::GetStaticTypeObj()
                                                       .GetClassToken())) {
            Kernel::KScopedResourceReservation reservation(
                kernel, &process, Kernel::LimitableResource::TransferMemoryCountMax);
            auto* tm = reservation.Succeeded() ? Kernel::KTransferMemory::Create(kernel) : nullptr;
            if (tm == nullptr ||
                tm->Initialize(kernel, in.address, in.size,
                               static_cast<Kernel::Svc::MemoryPermission>(in.permission))
                    .IsError()) {
                return Failed(error, "transfer memory of a request cannot be recreated");
            }
            reservation.Commit();
            Kernel::KTransferMemory::Register(kernel, tm);
            objects.Adopt(in.origin, tm);
            obj = tm;
        }
        if (obj == nullptr) {
            return Failed(error, std::format("an object passed to {} no longer exists", e.name));
        }
        entries.emplace_back(handles[i], obj);
    }
    if (table.RestoreEntries(kernel, entries, {1, 0, {}}).IsError()) {
        return Failed(error, "request handles cannot be placed");
    }

    const u64 tls = GetInteger(client->GetTlsAddress());
    memory.WriteBlock(tls, message.data(), message.size() * sizeof(u32));

    auto& journal = IpcJournal::Instance();
    journal.ExpectObjects(e.output_objects);
    const Result rc = client_session->SendSyncRequestFor(kernel, client);
    if (rc.IsError()) {
        return Failed(error, std::format("request to {} was refused", e.name));
    }
    const auto deadline = Clock::now() + std::chrono::seconds(10);
    while (true) {
        {
            Kernel::KScopedSchedulerLock sl{kernel};
            if (client->GetState() != Kernel::ThreadState::Waiting) {
                break;
            }
        }
        if (Clock::now() > deadline) {
            return Failed(error, std::format("{} did not answer request {}", e.name, e.command));
        }
        std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
    client->ReleaseRebuiltWait();

    std::array<u32, 64> response{};
    memory.ReadBlock(tls, response.data(), sizeof(response));
    if (e.response.size() == response.size()) {
        const size_t start = PayloadStart(e.response);
        const size_t data_words = std::min<size_t>(e.response[1] & 0x3FF, 64);
        size_t data = start;
        while (data < e.response.size() && e.response[data] != ReplyMagic) {
            ++data;
        }
        const auto differs = [&](size_t i) {
            return e.response[i] != 0 && response[i] != e.response[i] &&
                   !(i >= data && IsMeasurement(e, i - data));
        };
        bool same = response[0] == e.response[0] && response[1] == e.response[1];
        for (size_t i = start; same && i < std::min<size_t>(start + data_words, 64); ++i) {
            same = !differs(i);
        }
        if (!same) {
            ++mismatches;
            if (MeasureRequested()) {
                std::string words;
                for (size_t i = start; i < std::min<size_t>(start + data_words, 64); ++i) {
                    if (differs(i)) {
                        words += std::format(" [{}] {:#x} was {:#x}", i, response[i], e.response[i]);
                    }
                }
                LOG_INFO(Core, "Replayed request {} {} command {} answered differently:{}", e.seq,
                         e.name, e.command, words);
            }
        }
    }

    u32 result_then = 0;
    u32 result_now = 0;
    if (ReplyResult(e.response, result_then) && ReplyResult(response, result_now) &&
        result_then != result_now) {
        return Failed(error, std::format("{} command {} answered {:#x} instead of {:#x}", e.name,
                                         e.command, result_now, result_then));
    }

    const auto out_handles = MessageHandles(response);
    for (size_t i = 0; i < out_handles.size() && i < e.outputs.size(); ++i) {
        if (e.outputs[i] == 0 || out_handles[i] == 0) {
            continue;
        }
        auto obj = table.GetObjectWithoutPseudoHandle(kernel, out_handles[i]);
        if (obj.IsNull()) {
            continue;
        }
        if (objects.Find(e.outputs[i]) == nullptr) {
            obj->SetSnapshotOrigin(e.outputs[i]);
            objects.Put(e.outputs[i], obj.GetPointerUnsafe());
        }
    }
    table.Clear(kernel);
    return true;
}

bool ReplayJournal(Core::System& system, Kernel::KProcess& process,
                   const std::vector<JournalEntry>& history,
                   const std::map<u64, Kernel::KThread*>& threads_by_id, ObjectMap& objects,
                   const std::set<u64>& still_alive, const std::vector<SavedBlock>& blocks,
                   std::span<const u8> driver_memory, StateError& error) {
    auto& kernel = system.Kernel();
    Kernel::KThread* fallback = threads_by_id.empty() ? nullptr : threads_by_id.begin()->second;
    u64 replayed = 0;
    u64 mismatches = 0;
    bool has_handles = false;
    SavedBlock scratch;
    for (const auto& b : blocks) {
        if (IsMemoryState(b, Kernel::Svc::MemoryState::Normal) && b.attribute == 0 &&
            (b.permission & 0x3) == 0x3 && b.size > scratch.size) {
            scratch = b;
        }
    }
    std::map<u64, size_t> last_use;
    for (size_t i = 0; i < history.size(); ++i) {
        for (const auto& in : history[i].input_objects) {
            if (in.origin != 0 && Origin::IsGuest(in.origin) && !still_alive.contains(in.origin)) {
                last_use[in.origin] = i;
            }
        }
    }
    for (size_t index = 0; index < history.size(); ++index) {
        const auto& e = history[index];
        switch (e.kind) {
        case JournalEntry::Kind::NamedConnect: {
            auto port = Kernel::KObjectName::Find<Kernel::KClientPort>(kernel, e.name.c_str());
            Kernel::KClientSession* session{};
            if (port.IsNull() || port->CreateSession(kernel, &session).IsError()) {
                return Failed(error, std::format("service port {} is missing", e.name));
            }
            session->SetSnapshotOrigin(e.target);
            objects.Adopt(e.target, session);
            break;
        }
        case JournalEntry::Kind::SessionClosed:
            objects.Erase(e.target);
            break;
        case JournalEntry::Kind::Request: {
            if (e.command_type == 2 || e.command_type == 15) {
                break;
            }
            auto it = threads_by_id.find(e.client_thread_id);
            Kernel::KThread* client = it != threads_by_id.end() ? it->second : fallback;
            if (client == nullptr) {
                return Failed(error, "no thread to replay service requests with");
            }
            if (!ReplayRequest(system, process, e, client, scratch, objects, mismatches, error)) {
                return false;
            }
            ++replayed;
            if (!has_handles && e.name.starts_with("nvdrv") && e.command == 3) {
                auto module = NvdrvModule(system);
                if (module == nullptr || !RestoreDriverHandles(*module, driver_memory)) {
                    return Failed(error, "GPU memory handles cannot be restored");
                }
                has_handles = true;
            }
            for (const auto& in : e.input_objects) {
                if (const auto it = last_use.find(in.origin);
                    it != last_use.end() && it->second == index) {
                    objects.Erase(in.origin);
                }
            }
            break;
        }
        }
    }
    if (has_handles) {
        auto module = NvdrvModule(system);
        if (module == nullptr || !RestoreDriverSpaces(*module, driver_memory)) {
            return Failed(error, "GPU address spaces cannot be restored");
        }
    }
    LOG_INFO(Core, "Replayed {} service requests, {} answered differently", replayed, mismatches);
    return true;
}

Kernel::KSynchronizationObject* AsSyncObject(Kernel::KAutoObject* obj) {
    return obj != nullptr ? obj->DynamicCast<Kernel::KSynchronizationObject*>() : nullptr;
}

bool FinishLoadInProcess(Core::System& system, Kernel::KProcess& process, PendingLoad& p,
                         std::string& message) {
    using Phase = GuestThreadRecord::Phase;
    using Kernel::KThreadWaitKind;
    auto& kernel = system.Kernel();
    StateError error;
    ObjectMap objects{kernel};
    const auto fail = [&](std::string text) {
        message = std::move(text);
        LOG_ERROR(Core, "State load failed: {}", message);
        return false;
    };

    if (!RebuildAddressSpace(process, p.image, error)) {
        return fail(error.message);
    }

    if (CodeHash(process, p.image) != p.file.Header().identity.code_hash) {
        return fail("the program is not the one the state was made with");
    }

    std::vector<std::pair<const ThreadFile*, Kernel::KThread*>> threads;
    std::map<u64, Kernel::KThread*> by_id;
    std::vector<const ThreadFile*> order;
    for (const auto& t : p.threads) {
        order.push_back(&t);
    }
    std::sort(order.begin(), order.end(),
              [](const ThreadFile* a, const ThreadFile* b) { return a->t.thread_id < b->t.thread_id; });
    for (const ThreadFile* f : order) {
        const auto& t = f->t;
        Kernel::KScopedResourceReservation reservation(kernel, &process,
                                                       Kernel::LimitableResource::ThreadCountMax);
        if (!reservation.Succeeded()) {
            return fail("too many threads for the process");
        }
        if (t.affinity_mask == 0 || (t.affinity_mask & ~process.GetCoreMask()) != 0 ||
            t.ideal_core >= static_cast<s32>(Core::Hardware::NUM_CPU_CORES)) {
            return fail(std::format("thread {} runs on cores the process does not have", t.thread_id));
        }
        const s32 first_core =
            t.ideal_core >= 0 ? t.ideal_core : static_cast<s32>(std::countr_zero(t.affinity_mask));
        process.SetNextThreadLocalRegion(t.tls_address);
        auto* thread = Kernel::KThread::Create(kernel);
        if (thread == nullptr) {
            return fail("a thread cannot be created");
        }
        const Result rc = Kernel::KThread::InitializeUserThread(
            system, thread, Kernel::KThreadFunction{t.context.pc}, t.context.r[0],
            t.context.sp, t.base_priority, first_core, &process);
        process.SetNextThreadLocalRegion(0);
        if (rc.IsError()) {
            thread->Close(kernel);
            return fail(std::format("thread {} cannot be created", t.thread_id));
        }
        reservation.Commit();
        Kernel::KThread::Register(kernel, thread);
        thread->SetThreadIdForRestore(t.thread_id);
        thread->GetContext() = t.context;
        if (thread->SetCoreMask(kernel, t.ideal_core, t.affinity_mask).IsError()) {
            return fail(std::format("thread {} cannot get its cores", t.thread_id));
        }
        thread->RequestSuspend(kernel, Kernel::SuspendType::System);
        if (t.user_suspended) {
            thread->RequestSuspend(kernel, Kernel::SuspendType::Thread);
        }
        if (static_cast<Phase>(t.phase) != Phase::NotStarted && thread->Run(kernel).IsError()) {
            return fail(std::format("thread {} cannot be started", t.thread_id));
        }
        thread->SetSnapshotOrigin(t.origin);
        objects.Adopt(t.origin, thread);
        threads.emplace_back(f, thread);
        by_id[t.thread_id] = thread;
    }
    kernel.RaiseNextThreadId(p.meta.next_thread_id);

    for (const auto& o : p.objects) {
        if (!Origin::IsGuest(o.origin) || objects.Find(o.origin) != nullptr) {
            continue;
        }
        if (o.class_token == static_cast<u32>(Kernel::KEvent::GetStaticTypeObj().GetClassToken()) ||
            o.class_token ==
                static_cast<u32>(Kernel::KReadableEvent::GetStaticTypeObj().GetClassToken())) {
            const bool is_writable =
                o.class_token == static_cast<u32>(Kernel::KEvent::GetStaticTypeObj().GetClassToken());
            const u64 event_origin = is_writable ? o.origin : o.related_origin;
            const u64 readable_origin = is_writable ? o.related_origin : o.origin;
            if (event_origin != 0 && objects.Find(event_origin) != nullptr) {
                continue;
            }
            Kernel::KScopedResourceReservation reservation(kernel, &process,
                                                           Kernel::LimitableResource::EventCountMax);
            auto* ev = reservation.Succeeded() ? Kernel::KEvent::Create(kernel) : nullptr;
            if (ev == nullptr) {
                return fail("an event cannot be created");
            }
            ev->Initialize(kernel, &process);
            reservation.Commit();
            Kernel::KEvent::Register(kernel, ev);
            if (event_origin != 0) {
                ev->SetSnapshotOrigin(event_origin);
                objects.Put(event_origin, ev);
            } else {
                objects.Put(readable_origin ^ (u64{1} << 60), ev);
            }
            ev->GetReadableEvent().SetSnapshotOrigin(readable_origin);
            objects.Put(readable_origin, &ev->GetReadableEvent());
            ev->GetReadableEvent().Close(kernel);
            ev->Close(kernel);
        } else if (o.class_token ==
                   static_cast<u32>(Kernel::KTransferMemory::GetStaticTypeObj().GetClassToken())) {
            Kernel::KScopedResourceReservation reservation(
                kernel, &process, Kernel::LimitableResource::TransferMemoryCountMax);
            auto* tm = reservation.Succeeded() ? Kernel::KTransferMemory::Create(kernel) : nullptr;
            if (tm == nullptr ||
                tm->Initialize(kernel, o.address, o.size,
                               static_cast<Kernel::Svc::MemoryPermission>(o.permission))
                    .IsError()) {
                return fail(std::format("transfer memory at {:#x} cannot be recreated", o.address));
            }
            reservation.Commit();
            Kernel::KTransferMemory::Register(kernel, tm);
            tm->SetSnapshotOrigin(o.origin);
            objects.Adopt(o.origin, tm);
        }
    }

    auto& journal = IpcJournal::Instance();
    journal.SetEnabled(false);
    std::set<u64> still_alive;
    for (const auto& o : p.objects) {
        still_alive.insert(o.origin);
    }
    if (!ReplayJournal(system, process, p.history, by_id, objects, still_alive,
                       p.image.blocks, p.file.Section(TagDriver), error)) {
        return fail(error.message);
    }

    for (const auto& o : p.objects) {
        if (o.class_token != static_cast<u32>(Kernel::KSharedMemory::GetStaticTypeObj().GetClassToken()) ||
            o.address == 0) {
            continue;
        }
        auto* obj = objects.Find(o.origin);
        auto* shm = obj != nullptr ? obj->DynamicCast<Kernel::KSharedMemory*>() : nullptr;
        if (shm == nullptr || shm->Map(process, o.address, o.size,
                                       static_cast<Kernel::Svc::MemoryPermission>(o.permission & 0x3))
                                  .IsError()) {
            return fail(std::format("shared memory at {:#x} cannot be mapped", o.address));
        }
    }

    if (std::string serr; !RestoreServices(system, p.file.Section(TagServices), serr)) {
        return fail(serr);
    }
    if (auto module = NvdrvModule(system); module != nullptr && !p.file.Section(TagEvents).empty() &&
                                            !RestoreDriverEvents(*module, p.file.Section(TagEvents))) {
        return fail("GPU events cannot be restored");
    }
    system.GPU().WaitForIdle();
    if (std::string gerr; !RestoreGpu(system, p.file.Section(TagGpu), gerr)) {
        return fail(gerr);
    }

    if (const auto diff = CompareBlocks(p.image.blocks, CaptureBlocks(process)); !diff.empty()) {
        return fail("memory layout differs: " + diff);
    }

    MemoryStats stats;
    const auto t_memory = Clock::now();
    if (!ReadContents(process, p.image, p.file, p.equal, stats)) {
        return fail("memory contents are damaged");
    }
    LOG_INFO(Core, "State memory: {} MiB read, {} MiB written, {} ms; contents {:016X}",
             stats.stored_bytes >> 20, stats.read_bytes >> 20,
             std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t_memory).count(),
             MeasureRequested() ? ChecksumContents(process, p.image) : 0);

    {
        auto& gate = AudioCore::FrameGate::Instance();
        if (!gate.Hold(std::chrono::milliseconds(1000))) {
            return fail("the sound stays busy");
        }
        std::string audio_error;
        const bool restored =
            AudioCore::RestoreAudioState(p.file.Section(TagAudio), audio_error);
        gate.Release();
        if (!restored) {
            return fail(audio_error);
        }
    }
    if (!ReadsVersion7(p.Version())) {
        const auto live = AudioCore::OpusDecoder::OpusDecoder::Live();
        if (auto fault = DecodersFault(p.file.Section(TagDecoders), &live); !fault.empty()) {
            return fail(fault);
        }
    }

    std::vector<std::pair<Kernel::Handle, Kernel::KAutoObject*>> entries;
    for (const auto& h : p.handles) {
        auto* obj = objects.Find(h.origin);
        if (obj == nullptr) {
            return fail(std::format("handle {:#x} refers to an object that was not rebuilt "
                                    "(origin {})",
                                    h.handle, Hex(h.origin)));
        }
        entries.emplace_back(h.handle, obj);
    }
    if (process.GetHandleTable().RestoreEntries(kernel, entries, p.allocation).IsError()) {
        return fail("handles cannot be restored");
    }

    for (const auto& o : p.objects) {
        auto* obj = objects.Find(o.origin);
        Kernel::KReadableEvent* rev = nullptr;
        if (obj == nullptr) {
            continue;
        }
        if (auto* ev = obj->DynamicCast<Kernel::KEvent*>(); ev != nullptr) {
            rev = &ev->GetReadableEvent();
        } else {
            rev = obj->DynamicCast<Kernel::KReadableEvent*>();
        }
        if (rev != nullptr) {
            if (o.signaled) {
                (void)rev->Signal(kernel);
            } else {
                (void)rev->Clear(kernel);
            }
        }
    }

    auto& timing = system.CoreTiming();
    const s64 jump = p.meta.guest_time_ns - timing.GetGlobalTimeNs().count();
    timing.ShiftGuestTime(jump);
    if (const auto time =
            system.ServiceManager().GetService<Service::PSC::Time::ServiceManager>("time:m")) {
        time->ContinueSavedClocks(jump);
    }
    (void)system.GetAndResetPerfStats();

    const s64 timer_now = kernel.HardwareTimer().GetTick();
    std::map<u64, Phase> phases;
    std::map<u64, std::vector<Kernel::KSynchronizationObject*>> held;
    {
        Kernel::KScopedSchedulerLock sl{kernel};
        for (auto& [f, thread] : threads) {
            const auto& t = f->t;
            const auto phase = static_cast<Phase>(t.phase);
            phases[t.thread_id] = phase;
            if (phase != Phase::Waiting && phase != Phase::WaitEnded) {
                continue;
            }
            auto& sp = thread->GetStackParameters();
            sp.current_svc_id = t.svc_id;
            sp.is_calling_svc = true;
            if (phase == Phase::WaitEnded) {
                thread->SetWaitResult(Result{t.wait_result});
                thread->SetSyncedIndex(t.synced_index);
                continue;
            }
            const auto kind = static_cast<KThreadWaitKind>(t.kind);
            std::unique_ptr<Kernel::KThreadQueue> queue;
            switch (kind) {
            case KThreadWaitKind::Synchronization: {
                std::vector<Kernel::KSynchronizationObject*> sync;
                for (const u64 origin : f->wait_objects) {
                    auto* so = AsSyncObject(objects.Find(origin));
                    if (so == nullptr) {
                        return fail(std::format("thread {} waits on a missing object", t.thread_id));
                    }
                    sync.push_back(so);
                }
                const auto ready = std::find_if(sync.begin(), sync.end(),
                                                [&](auto* so) { return so->IsSignaled(kernel); });
                if (ready != sync.end()) {
                    thread->SetWaitResult(ResultSuccess);
                    thread->SetSyncedIndex(static_cast<s32>(ready - sync.begin()));
                    phases[t.thread_id] = Phase::WaitEnded;
                    break;
                }
                for (auto* so : sync) {
                    so->Open(kernel);
                }
                queue = Kernel::KSynchronizationObject::RebuildWait(kernel, thread, sync);
                held[t.thread_id] = std::move(sync);
                break;
            }
            case KThreadWaitKind::ConditionVariable:
            case KThreadWaitKind::LockOwner: {
                Kernel::KThread* owner = nullptr;
                if (kind == KThreadWaitKind::LockOwner || !t.on_condition_variable) {
                    auto it = by_id.find(t.lock_owner_thread_id);
                    if (it == by_id.end()) {
                        return fail(std::format("thread {} waits for a missing lock owner",
                                                t.thread_id));
                    }
                    owner = it->second;
                }
                queue = kind == KThreadWaitKind::LockOwner
                            ? Kernel::KConditionVariable::RebuildLockWait(kernel, thread, owner,
                                                                          t.address, t.value)
                            : process.GetConditionVariable().RebuildWait(thread, t.address, t.key,
                                                                         t.value, owner);
                break;
            }
            case KThreadWaitKind::AddressArbiter:
                queue = process.GetAddressArbiter().RebuildWait(thread, t.address);
                break;
            case KThreadWaitKind::Sleep:
                queue = Kernel::KThread::RebuildSleep(kernel);
                break;
            default:
                return fail(std::format("thread {} waits in an unsupported way", t.thread_id));
            }
            if (queue == nullptr) {
                continue;
            }
            if (t.timer_remaining_ns >= 0) {
                kernel.HardwareTimer().RegisterAbsoluteTask(thread,
                                                            timer_now + t.timer_remaining_ns + 1);
                queue->SetHardwareTimer(&kernel.HardwareTimer());
            }
            thread->AdoptRebuiltWait(kernel, std::move(queue));
        }
    }

    for (auto& [f, thread] : threads) {
        const auto phase = phases[f->t.thread_id];
        if (phase == Phase::NotStarted) {
            continue;
        }
        (void)thread->ReplaceHostContext(MakeResumeFiber(
            system, thread, phase, f->t.svc_id, std::move(held[f->t.thread_id])));
    }

    journal.Reset(p.history, p.meta.next_guest_serial);
    journal.SetEnabled(true);

    p.no_writes.reset();
    return true;
}

}

bool FitsRunningGame(Core::System& system, const PendingLoad& p, StateError& error) {
    const auto& identity = p.file.Header().identity;
    if (system.GetApplicationProcessProgramID() != identity.title_id) {
        error = {StateErrorKind::WrongGame, "this state belongs to another game"};
        return false;
    }
    if (system.GetApplicationProcessBuildID() != identity.build_id) {
        error = {StateErrorKind::OtherGameVersion,
                 "this state belongs to another version of the game"};
        return false;
    }
    return true;
}

bool CheckSaveData(Core::System& system, const PendingLoad& p, LoadReport& report,
                   StateError& error) {
    auto result = CompareSaveFiles(
        p.saves, ListSaveFiles(system, p.file.Header().identity.title_id));
    report.changed_saves = std::move(result.changed);
    report.other_language =
        p.meta.language != static_cast<u32>(Settings::values.language_index.GetValue());
    report.other_dock_mode = (p.meta.docked != 0) != Settings::IsDockedMode();
    report.created_at = p.file.Header().created_at;
    if (!result.unusable.empty()) {
        error = {StateErrorKind::SaveDataMissing,
                 "save data the game was using is gone or shorter: " + result.unusable};
        return false;
    }
    return true;
}

bool FinishLoad(Core::System& system, PendingLoad& p, LoadReport& report, StateError& error) {
    auto& kernel = system.Kernel();
    const auto t0 = Clock::now();
    if (!CheckSaveData(system, p, report, error)) {
        SetRestoreHints(std::nullopt);
        return false;
    }
    p.no_writes.emplace();
    SCOPE_EXIT {
        SetRestoreHints(std::nullopt);
    };

    Kernel::KProcess* process = nullptr;
    for (int i = 0; i < 2000 && process == nullptr; ++i) {
        process = system.ApplicationProcess();
        if (process == nullptr || process->GetState() != Kernel::KProcess::State::Running) {
            process = nullptr;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }
    if (process == nullptr) {
        return Failed(error, "the game did not start");
    }
    if (!FitsRunningGame(system, p, error)) {
        return Failed(error, error.message);
    }
    if (CaptureLayout(*process).code_region_start != p.meta.hints.layout.code_region_start ||
        GetInteger(process->GetEntryPoint()) != p.meta.hints.code_address) {
        return Failed(error, "the game could not be placed where the state needs it");
    }

    bool ok = false;
    std::string message;
    kernel.RunOnHostThreadInProcess(process, "StateLoad", [&] {
        try {
            ok = FinishLoadInProcess(system, *process, p, message);
        } catch (const std::exception& e) {
            message = e.what();
        }
    });
    if (!ok) {
        return Failed(error, message);
    }
    if (Settings::IsDockedMode() != (p.meta.docked != 0)) {
        system.GetAppletManager().OperationModeChanged();
    }
    report.milliseconds =
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
    LOG_INFO(Core, "State loaded in {} ms, {} save files differ, {} file changes refused",
             report.milliseconds, report.changed_saves.size(),
             FileSys::ScopedWriteBlock::Refused());
    return true;
}

}
