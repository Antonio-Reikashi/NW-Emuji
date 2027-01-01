// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <atomic>
#include <string>
#include <vector>

#include "common/common_types.h"
#include "core/savestate/state_file.h"
#include "core/savestate/state_io.h"

namespace Kernel {
class KProcess;
}

namespace Core::SaveState {

struct ProcessLayout {
    u64 address_space_start{};
    u64 address_space_end{};
    u64 code_region_start{};
    u64 code_region_end{};
    u64 heap_region_start{};
    u64 heap_region_end{};
    u64 alias_region_start{};
    u64 alias_region_end{};
    u64 stack_region_start{};
    u64 stack_region_end{};
    u64 kernel_map_region_start{};
    u64 kernel_map_region_end{};
    u64 alias_code_region_start{};
    u64 alias_code_region_end{};
    u64 current_heap_end{};
    u64 mapped_physical_memory_size{};
    u64 max_heap_size{};

    bool operator==(const ProcessLayout&) const = default;
};

struct SavedBlock {
    u64 address{};
    u64 size{};
    u32 state{};
    u8 permission{};
    u8 attribute{};
    u8 original_permission{};
    u8 disable_merge_attribute{};
    u16 ipc_lock_count{};
    u16 device_use_count{};
    u32 reserved{};
    u64 alias_source{};

    bool SameLayout(const SavedBlock& other) const {
        return address == other.address && size == other.size && state == other.state &&
               permission == other.permission && attribute == other.attribute;
    }
};

struct MemoryMap {
    ProcessLayout layout;
    std::vector<SavedBlock> blocks;
};

static_assert(sizeof(ProcessLayout) == 136);
static_assert(sizeof(SavedBlock) == 40);

struct EqualMemory {
    u64 address{};
    u64 source{};
};
static_assert(sizeof(EqualMemory) == 16);
constexpr u64 EqualMemoryBytes = 64ull << 10;

struct MemoryStats {
    u64 mapped_bytes{};
    u64 read_bytes{};
    u64 stored_bytes{};
    u64 pieces{};
    u64 equal_bytes{};
};

ProcessLayout CaptureLayout(Kernel::KProcess& process);
std::vector<SavedBlock> CaptureBlocks(Kernel::KProcess& process);
bool BlockHoldsData(u32 state);

MemoryMap CaptureMap(Kernel::KProcess& process);
void WriteMemoryMap(StateWriter& w, const MemoryMap& map);
bool ReadMemoryMap(StateReader& r, MemoryMap& map, std::string& error);

bool WriteContents(Kernel::KProcess& process, const MemoryMap& map, StateFileWriter& file,
                   std::vector<EqualMemory>& equal, MemoryStats& stats,
                   const std::atomic<bool>* cancel = nullptr);

bool ContentsMatchMap(const MemoryMap& map, const StateFileReader& file);
bool EqualMemoryFits(const MemoryMap& map, std::span<const EqualMemory> equal);

bool ReadContents(Kernel::KProcess& process, const MemoryMap& map, const StateFileReader& file,
                  std::span<const EqualMemory> equal, MemoryStats& stats);

u64 ChecksumContents(Kernel::KProcess& process, const MemoryMap& map);

std::string CompareBlocks(const std::vector<SavedBlock>& expected,
                          const std::vector<SavedBlock>& actual);

}
