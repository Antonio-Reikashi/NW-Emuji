// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <string>
#include <vector>

#include "common/common_types.h"
#include "core/savestate/state_io.h"

namespace Core {
class System;
}

namespace Core::SaveState {

struct SaveFileRecord {
    std::string path;
    u64 size{};
    u64 checksum{};
    bool open{};

    bool operator==(const SaveFileRecord&) const = default;
};

std::vector<SaveFileRecord> ListSaveFiles(Core::System& system, u64 title_id);

void WriteSaveList(StateWriter& w, const std::vector<SaveFileRecord>& files);
bool ReadSaveList(StateReader& r, std::vector<SaveFileRecord>& files);

struct SaveComparison {
    std::vector<std::string> changed;
    std::string unusable;
};
SaveComparison CompareSaveFiles(const std::vector<SaveFileRecord>& then,
                                const std::vector<SaveFileRecord>& now);

}
