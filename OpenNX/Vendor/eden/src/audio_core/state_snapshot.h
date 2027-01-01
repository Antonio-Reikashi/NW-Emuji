// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <span>
#include <string>
#include <vector>

#include "common/common_types.h"

namespace AudioCore {

namespace Renderer {
class System;
}
namespace AudioOut {
class System;
}

void RegisterForSnapshot(Renderer::System* system);
void UnregisterForSnapshot(Renderer::System* system);
void RegisterForSnapshot(AudioOut::System* system);
void UnregisterForSnapshot(AudioOut::System* system);

std::vector<u8> SaveAudioState();

bool RestoreAudioState(std::span<const u8> data, std::string& error);

u64 AudioStateLayout();

}
