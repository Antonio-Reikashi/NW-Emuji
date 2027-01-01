// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "core/hle/service/filesystem/romfs_controller.h"

namespace Service::FileSystem {

RomFsController::RomFsController(std::shared_ptr<FileSys::RomFSFactory> factory_, u64 program_id_)
    : factory{std::move(factory_)}, program_id{program_id_} {}
RomFsController::~RomFsController() = default;

FileSys::VirtualFile RomFsController::OpenRomFSCurrentProcess() {
    return factory->OpenCurrentProcess();
}

} // namespace Service::FileSystem
