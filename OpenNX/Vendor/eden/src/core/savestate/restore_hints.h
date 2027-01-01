// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <optional>

#include "common/common_types.h"
#include "core/file_sys/program_metadata.h"
#include "core/savestate/memory_state.h"

namespace Core::SaveState {

struct RestoreHints {
    u64 code_address{};
    u64 main_thread_stack_size{};
    u64 process_local_region{};
    ProcessLayout layout;
};

std::optional<u64> CodeOffset(FileSys::ProgramAddressSpaceType type, u64 code_address);

const RestoreHints* GetRestoreHints();
void SetRestoreHints(std::optional<RestoreHints> hints);

}
