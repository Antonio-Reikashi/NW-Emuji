// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <format>

#include "common/logging.h"
#include "core/core.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/service/nvdrv/core/container.h"
#include "core/hle/service/nvdrv/core/nvmap.h"
#include "core/hle/service/nvdrv/devices/nvhost_as_gpu.h"
#include "core/hle/service/nvdrv/devices/nvhost_ctrl.h"
#include "core/hle/service/nvdrv/nvdrv.h"
#include "core/savestate/allocator_state.h"
#include "core/savestate/nvdrv_state.h"
#include "core/savestate/state_io.h"
#include "video_core/host1x/host1x.h"
#include "video_core/memory_manager.h"

namespace Service::Nvidia::NvCore {

std::vector<NvMap::SavedHandle> NvMap::GetState(u32& next_id) {
    std::scoped_lock lock(handles_lock);
    next_id = next_handle_id.load();
    std::vector<SavedHandle> out;
    for (const auto& [id, handle] : handles) {
        std::scoped_lock handle_lock(handle->mutex);
        SavedHandle s;
        s.size = handle->size;
        s.aligned_size = handle->aligned_size;
        s.orig_size = handle->orig_size;
        s.align = handle->align;
        s.address = handle->address;
        s.pins = handle->pins;
        s.dupes = handle->dupes;
        s.internal_dupes = handle->internal_dupes;
        s.id = id;
        s.flags = handle->flags.raw;
        s.session = static_cast<u32>(handle->session_id.id);
        s.low_address = handle->pin_virt_address;
        s.kind = handle->kind;
        s.allocated = handle->allocated;
        s.shared_mapped = handle->is_shared_mem_mapped;
        s.has_device_address = handle->d_address != 0;
        out.push_back(s);
    }
    std::sort(out.begin(), out.end(),
              [](const SavedHandle& a, const SavedHandle& b) { return a.id < b.id; });
    return out;
}

void NvMap::SetHandles(const std::vector<SavedHandle>& saved, u32 next_id) {
    std::scoped_lock lock(handles_lock);
    for (const auto& s : saved) {
        auto handle = std::make_shared<Handle>(s.orig_size, s.id);
        handle->size = s.size;
        handle->aligned_size = s.aligned_size;
        handle->align = s.align;
        handle->address = s.address;
        handle->flags.raw = s.flags;
        handle->session_id.id = s.session;
        handle->kind = s.kind;
        handle->allocated = s.allocated != 0;
        handle->is_shared_mem_mapped = s.shared_mapped != 0;
        handle->dupes = s.dupes + 1;
        handle->internal_dupes = s.internal_dupes;
        handles.insert_or_assign(s.id, std::move(handle));
    }
    next_handle_id = next_id;
}

void NvMap::FinishHandles(const std::vector<SavedHandle>& saved) {
    for (const auto& s : saved) {
        auto handle = GetHandle(s.id);
        if (handle == nullptr) {
            continue;
        }
        if (s.has_device_address != 0 && handle->d_address == 0) {
            (void)PinHandle(s.id, false);
        }
        std::scoped_lock lock(handle->mutex);
        if (s.low_address != 0 && handle->pin_virt_address == 0) {
            host1x.Allocator().AllocateFixed(s.low_address, static_cast<u32>(handle->aligned_size));
            host1x.gmmu_manager.Map(GPUVAddr(s.low_address), handle->d_address, handle->aligned_size);
            handle->pin_virt_address = s.low_address;
        }
        handle->dupes = s.dupes;
        handle->internal_dupes = s.internal_dupes;
        handle->pins = s.pins;
        if (s.pins == 0 && handle->d_address != 0 && !handle->unmap_queue_entry) {
            std::scoped_lock queue_lock(unmap_queue_lock);
            unmap_queue.push_back(handle);
            handle->unmap_queue_entry = std::prev(unmap_queue.end());
        }
    }
}

std::pair<NvMap::Handle::Id, u64> NvMap::FindDeviceAddress(DAddr address) {
    std::scoped_lock lock(handles_lock);
    std::pair<Handle::Id, u64> best{0, 0};
    for (const auto& [id, handle] : handles) {
        if (handle->d_address != 0 && address >= handle->d_address &&
            address < handle->d_address + handle->aligned_size &&
            (best.first == 0 || id < best.first)) {
            best = {id, address - handle->d_address};
        }
    }
    return best;
}

}

namespace Service::Nvidia::Devices {

namespace {

struct SavedMapping {
    u64 offset{};
    u64 size{};
    u64 handle_offset{};
    u32 handle{};
    u8 fixed{};
    u8 big_page{};
    u8 sparse{};
    u8 known_handle{};
};

struct SavedAllocation {
    u64 offset{};
    u64 size{};
    u32 page_size{};
    u8 sparse{};
    u8 big_pages{};
    u16 reserved{};
};

struct SavedRun {
    u64 gpu_addr{};
    u64 size{};
    u64 handle_offset{};
    u32 handle{};
    u32 kind{};
    u8 big{};
    u8 sparse{};
    u8 reserved[6]{};
};

constexpr u64 MaxItems = 1u << 22;

static_assert(sizeof(SavedMapping) == 32);
static_assert(sizeof(SavedAllocation) == 24);
static_assert(sizeof(SavedRun) == 40);

template <typename Allocator>
void WriteAllocator(Core::SaveState::StateWriter& w, Allocator& allocator) {
    const auto state = allocator.GetState();
    w.Put(state.linear_end);
    w.Put<u64>(state.blocks.size());
    for (const auto& [start, used] : state.blocks) {
        w.Put(start);
        w.Put<u8>(used);
    }
}

}

void nvhost_as_gpu::SaveState(Core::SaveState::StateWriter& w) {
    std::scoped_lock lock(mutex);
    w.Put<u8>(vm.initialised);
    if (!vm.initialised) {
        return;
    }
    WriteAllocator(w, *vm.small_page_allocator);
    WriteAllocator(w, *vm.big_page_allocator);

    std::vector<SavedAllocation> allocations;
    for (const auto& [offset, a] : allocation_map) {
        allocations.push_back({offset, a.size, a.page_size, u8(a.sparse), u8(a.big_pages), 0});
    }
    w.PutVector(allocations);
    for (const auto& [offset, a] : allocation_map) {
        w.PutVector(a.mappings);
    }

    std::vector<SavedMapping> mappings;
    for (const auto& [offset, m] : mapping_map) {
        const auto [handle, handle_offset] = nvmap.FindDeviceAddress(m.ptr);
        mappings.push_back({offset, m.size, handle_offset, m.handle, u8(m.fixed), u8(m.big_page),
                            u8(m.sparse_alloc), u8(handle != 0)});
        if (handle != 0 && handle != m.handle) {
            if (const auto own = nvmap.GetHandle(m.handle); own != nullptr && own->d_address != 0) {
                mappings.back().handle_offset = m.ptr - own->d_address;
            }
        }
    }
    w.PutVector(mappings);
    w.PutVector(std::vector<s64>(map_buffer_offsets.begin(), map_buffer_offsets.end()));

    std::vector<SavedRun> runs;
    const auto add_range = [&](u64 start, u64 size) {
        for (const auto& run : gmmu->GetPageRuns(start, size)) {
            u64 done = 0;
            while (done < run.size) {
                SavedRun s;
                s.gpu_addr = run.gpu_addr + done;
                s.kind = static_cast<u32>(run.kind);
                s.big = run.big;
                s.sparse = run.reserved;
                s.size = run.size - done;
                if (!run.reserved) {
                    const auto [handle, offset] = nvmap.FindDeviceAddress(run.dev_addr + done);
                    s.handle = handle;
                    s.handle_offset = offset;
                    if (handle != 0) {
                        const auto h = nvmap.GetHandle(handle);
                        const u64 page = run.big ? vm.big_page_size : VM::YUZU_PAGESIZE;
                        s.size = std::min(s.size, Common::AlignUp(h->aligned_size - offset, page));
                    }
                }
                runs.push_back(s);
                done += s.size;
            }
        }
    };
    for (const auto& [offset, a] : allocation_map) {
        add_range(offset, a.size);
    }
    for (const auto& [offset, m] : mapping_map) {
        if (!m.fixed) {
            add_range(offset, Common::AlignUp(m.size, m.big_page ? vm.big_page_size
                                                                  : u64{VM::YUZU_PAGESIZE}));
        }
    }
    w.PutVector(runs);
}

namespace {

struct SavedSpace {
    using Ranges = Common::FlatAllocator<u32, 0, 32>::State;

    bool initialised{};
    Ranges small_pages;
    Ranges big_pages;
    std::vector<SavedAllocation> allocations;
    std::vector<std::vector<u64>> allocation_mappings;
    std::vector<SavedMapping> mappings;
    std::vector<s64> offsets;
    std::vector<SavedRun> runs;
};

bool ReadSpace(Core::SaveState::StateReader& r, SavedSpace& s) {
    s.initialised = r.Get<u8>() != 0;
    if (!s.initialised) {
        return r.Ok();
    }
    if (!Core::SaveState::ReadRanges(r, s.small_pages) ||
        !Core::SaveState::ReadRanges(r, s.big_pages)) {
        return false;
    }
    s.allocations = r.GetVector<SavedAllocation>(MaxItems);
    for (size_t i = 0; r.Ok() && i < s.allocations.size(); ++i) {
        s.allocation_mappings.push_back(r.GetVector<u64>(MaxItems));
    }
    s.mappings = r.GetVector<SavedMapping>(MaxItems);
    s.offsets = r.GetVector<s64>(MaxItems);
    s.runs = r.GetVector<SavedRun>(MaxItems);
    return r.Ok();
}

}

bool nvhost_as_gpu::RestoreState(Core::SaveState::StateReader& r) {
    SavedSpace saved;
    if (!ReadSpace(r, saved)) {
        return false;
    }
    std::scoped_lock lock(mutex);
    if (saved.initialised != vm.initialised) {
        LOG_ERROR(Core, "GPU address space: set up {}, in the state {}", vm.initialised,
                  saved.initialised);
        return false;
    }
    if (!saved.initialised) {
        return true;
    }
    if (!allocation_map.empty() || !mapping_map.empty()) {
        LOG_ERROR(Core, "GPU address space: {} allocations and {} mappings before the state",
                  allocation_map.size(), mapping_map.size());
        return false;
    }
    vm.small_page_allocator->SetState(saved.small_pages);
    vm.big_page_allocator->SetState(saved.big_pages);
    for (size_t i = 0; i < saved.allocations.size(); ++i) {
        const auto& a = saved.allocations[i];
        const auto& mappings = saved.allocation_mappings[i];
        allocation_map[a.offset] = {
            .mappings = {mappings.begin(), mappings.end()},
            .size = a.size,
            .page_size = a.page_size,
            .sparse = a.sparse != 0,
            .big_pages = a.big_pages != 0,
        };
    }
    const auto device_address = [&](u32 id) -> DAddr {
        const auto handle = nvmap.GetHandle(id);
        return handle != nullptr ? handle->d_address : 0;
    };
    for (const auto& m : saved.mappings) {
        const DAddr base = device_address(m.handle);
        mapping_map.insert_or_assign(
            m.offset, Mapping(m.handle, base != 0 ? base + m.handle_offset : 0, m.offset, m.size,
                              m.fixed != 0, m.big_page != 0, m.sparse != 0));
    }
    map_buffer_offsets.clear();
    for (const s64 offset : saved.offsets) {
        map_buffer_offsets.insert(offset);
    }
    for (const auto& run : saved.runs) {
        if (run.sparse != 0) {
            gmmu->MapSparse(run.gpu_addr, run.size, run.big != 0);
            continue;
        }
        const DAddr base = run.handle != 0 ? device_address(run.handle) : 0;
        if (base == 0) {
            continue;
        }
        gmmu->Map(run.gpu_addr, base + run.handle_offset, run.size,
                  static_cast<Tegra::PTEKind>(run.kind), run.big != 0);
    }
    return true;
}

namespace {

struct SavedEvent {
    u32 status{};
    u32 fails{};
    u32 syncpoint{};
    u32 value{};
    u32 registered{};
};
static_assert(sizeof(SavedEvent) == 20);

bool IsPossible(const SavedEvent& e) {
    return e.status <= static_cast<u32>(EventState::Cancelled) && e.syncpoint < MaxSyncPoints;
}

}

void nvhost_ctrl::SaveEvents(Core::SaveState::StateWriter& w) {
    const auto lock = NvEventsLock();
    for (auto& event : events) {
        event.WaitWhileSignalling();
        w.Put(SavedEvent{static_cast<u32>(event.status.load()), event.fails, event.assigned_syncpt,
                         event.assigned_value, event.registered});
    }
}

bool nvhost_ctrl::RestoreEvents(Core::SaveState::StateReader& r) {
    const auto lock = NvEventsLock();
    for (u32 slot = 0; slot < events.size(); ++slot) {
        auto& event = events[slot];
        const auto s = r.Get<SavedEvent>();
        if (!r.Ok() || !IsPossible(s) || (s.registered != 0) != event.registered) {
            return false;
        }
        event.fails = s.fails;
        event.assigned_syncpt = s.syncpoint;
        event.assigned_value = s.value;
        event.status = static_cast<EventState>(s.status);
        if (event.status == EventState::Waiting) {
            ArmEvent(slot);
        }
    }
    return true;
}

bool nvhost_as_gpu::SkipState(Core::SaveState::StateReader& r) {
    SavedSpace saved;
    return ReadSpace(r, saved);
}

bool nvhost_ctrl::SkipEvents(Core::SaveState::StateReader& r) {
    for (u32 slot = 0; slot < MaxNvEvents; ++slot) {
        if (const auto s = r.Get<SavedEvent>(); !r.Ok() || !IsPossible(s)) {
            return false;
        }
    }
    return true;
}

}

namespace Core::SaveState {

using Service::Nvidia::Devices::nvdevice;
using Service::Nvidia::NvCore::NvMap;

static_assert(sizeof(NvMap::SavedHandle) == 80);

namespace {

template <typename Device>
std::vector<std::pair<s32, Device*>> DevicesOf(
    Service::Nvidia::Module& module, Device* (Service::Nvidia::Devices::nvdevice::*as)()) {
    std::vector<std::pair<s32, Device*>> out;
    for (const auto& [fd, device] : module.OpenFiles()) {
        if (auto* d = (device.get()->*as)()) {
            out.emplace_back(fd, d);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

}

void SaveDriverMemory(Service::Nvidia::Module& module, StateWriter& w) {
    u32 next_id{};
    const auto handles = module.GetContainer().GetNvMapFile().GetState(next_id);
    w.Put(next_id);
    w.PutVector(handles);

    const auto spaces = DevicesOf(module, &nvdevice::AsAddressSpace);
    w.Put<u64>(spaces.size());
    for (const auto& [fd, as] : spaces) {
        w.Put<s32>(fd);
        as->SaveState(w);
    }
}

void SaveDriverEvents(Service::Nvidia::Module& module, StateWriter& w) {
    const auto devices = DevicesOf(module, &nvdevice::AsControl);
    w.Put<u64>(devices.size());
    for (const auto& [fd, device] : devices) {
        w.Put<s32>(fd);
        device->SaveEvents(w);
    }
}

bool RestoreDriverEvents(Service::Nvidia::Module& module, std::span<const u8> data) {
    StateReader r{data};
    const auto devices = DevicesOf(module, &nvdevice::AsControl);
    if (r.Get<u64>() != devices.size()) {
        return false;
    }
    for (const auto& [fd, device] : devices) {
        if (r.Get<s32>() != fd || !device->RestoreEvents(r)) {
            return false;
        }
    }
    return r.Ok() && r.AtEnd();
}

bool RestoreDriverHandles(Service::Nvidia::Module& module, std::span<const u8> data) {
    StateReader r{data};
    const u32 next_id = r.Get<u32>();
    const auto handles = r.GetVector<NvMap::SavedHandle>(1u << 22);
    if (!r.Ok()) {
        return false;
    }
    auto& container = module.GetContainer();
    container.GetNvMapFile().SetHandles(handles, next_id);
    for (const auto& handle : handles) {
        if (handle.allocated == 0 || handle.address == 0) {
            continue;
        }
        auto* const session =
            container.GetSession(Service::Nvidia::NvCore::SessionId{handle.session});
        bool is_io{};
        if (session == nullptr || session->process == nullptr ||
            session->process->GetPageTable()
                .LockForMapDeviceAddressSpace(&is_io, handle.address, handle.size,
                                              Kernel::KMemoryPermission::None, true, false)
                .IsError()) {
            LOG_ERROR(Core, "memory of handle {} at {:#x}+{:#x} cannot be shared", handle.id,
                      handle.address, handle.size);
            return false;
        }
    }
    return true;
}

bool RestoreDriverSpaces(Service::Nvidia::Module& module, std::span<const u8> data) {
    StateReader r{data};
    (void)r.Get<u32>();
    const auto handles = r.GetVector<NvMap::SavedHandle>(1u << 22);
    if (!r.Ok()) {
        return false;
    }
    module.GetContainer().GetNvMapFile().FinishHandles(handles);
    const u64 count = r.Get<u64>();
    for (u64 i = 0; r.Ok() && i < count; ++i) {
        const s32 fd = r.Get<s32>();
        const auto it = module.OpenFiles().find(fd);
        auto* as = it != module.OpenFiles().end() ? it->second->AsAddressSpace() : nullptr;
        if (as == nullptr || !as->RestoreState(r)) {
            LOG_ERROR(Core, "GPU address space {} of {} (file {}) {}", i + 1, count, fd,
                      as == nullptr ? "is not open" : "does not fit");
            return false;
        }
    }
    return r.Ok() && r.AtEnd();
}

bool DriverStateFits(std::span<const u8> memory, std::span<const u8> events,
                     const std::function<bool(u64, u64)>& is_mapped, std::string& error) {
    StateReader r{memory};
    (void)r.Get<u32>();
    const auto handles = r.GetVector<NvMap::SavedHandle>(1u << 22);
    if (!r.Ok()) {
        error = "the GPU memory handles are damaged";
        return false;
    }
    for (const auto& handle : handles) {
        if (handle.allocated != 0 && handle.address != 0 && !is_mapped(handle.address, handle.size)) {
            error = std::format("GPU memory handle {} uses memory at {:#x}+{:#x} that is not mapped",
                                handle.id, handle.address, handle.size);
            return false;
        }
    }
    const u64 spaces = r.Get<u64>();
    for (u64 i = 0; r.Ok() && i < spaces; ++i) {
        (void)r.Get<s32>();
        if (!Service::Nvidia::Devices::nvhost_as_gpu::SkipState(r)) {
            error = std::format("GPU address space {} of {} cannot be read", i + 1, spaces);
            return false;
        }
    }
    if (!r.Ok() || !r.AtEnd()) {
        error = "the GPU address spaces are damaged";
        return false;
    }
    if (events.empty()) {
        return true;
    }
    StateReader e{events};
    const u64 devices = e.Get<u64>();
    for (u64 i = 0; e.Ok() && i < devices; ++i) {
        (void)e.Get<s32>();
        if (!Service::Nvidia::Devices::nvhost_ctrl::SkipEvents(e)) {
            break;
        }
    }
    if (!e.Ok() || !e.AtEnd()) {
        error = "the GPU events are damaged";
        return false;
    }
    return true;
}

}
