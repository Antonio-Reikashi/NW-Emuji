// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <span>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "common/common_types.h"

namespace Core::SaveState {

struct InputObject;

constexpr u32 RequestMagic = 0x49434653;
constexpr u32 ReplyMagic = 0x4F434653;
struct JournalEntry;

std::span<const u32> RequestArgs(std::span<const u32> message);
size_t PayloadStart(std::span<const u32> message);
bool ReplyResult(std::span<const u32> message, u32& result);

void PlaceBuffers(std::span<u32> message, const std::function<u64(u64, u64)>& place);

enum class DriverDevice : u8 {
    Unknown,
    Memory,
    AddressSpace,
    Channel,
    Control,
    Query,
    Media,
    Display,
};
DriverDevice DriverDeviceFromName(std::string_view path);

bool LeavesState(std::string_view handler, u32 command, std::span<const u32> message,
                 bool has_output_buffer, DriverDevice device);

bool ControlLeavesState(u32 command);

void PruneHistory(std::vector<JournalEntry>& entries);

void DropTransient(std::vector<JournalEntry>& entries);

bool IsMeasurement(const JournalEntry& e, size_t word);

std::string HistoryFault(const std::vector<JournalEntry>& entries, std::set<u64>& known,
                         const std::function<bool(const JournalEntry&, size_t)>& not_needed);

}
