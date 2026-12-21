// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <functional>
#include <span>
#include <string>

#include "common/common_types.h"
#include "core/savestate/state_io.h"

namespace Service::Nvidia {
class Module;
}

namespace Core::SaveState {

void SaveDriverMemory(Service::Nvidia::Module& module, StateWriter& w);

bool RestoreDriverHandles(Service::Nvidia::Module& module, std::span<const u8> data);
bool RestoreDriverSpaces(Service::Nvidia::Module& module, std::span<const u8> data);

void SaveDriverEvents(Service::Nvidia::Module& module, StateWriter& w);
bool RestoreDriverEvents(Service::Nvidia::Module& module, std::span<const u8> data);

bool DriverStateFits(std::span<const u8> memory, std::span<const u8> events,
                     const std::function<bool(u64, u64)>& is_mapped, std::string& error);

}
