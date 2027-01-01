// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "core/file_sys/romfs_factory.h"
#include "core/file_sys/vfs/vfs_types.h"

namespace Service::FileSystem {

class RomFsController {
public:
    explicit RomFsController(std::shared_ptr<FileSys::RomFSFactory> factory_, u64 program_id_);
    ~RomFsController();

    FileSys::VirtualFile OpenRomFSCurrentProcess();

private:
    const std::shared_ptr<FileSys::RomFSFactory> factory;
    const u64 program_id;
};

} // namespace Service::FileSystem
