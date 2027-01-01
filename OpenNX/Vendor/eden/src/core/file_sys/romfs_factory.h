// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <memory>

#include "common/common_types.h"
#include "core/file_sys/vfs/vfs_types.h"

namespace Loader {
class AppLoader;
} // namespace Loader

namespace FileSys {

enum class StorageId : u8 {
    None = 0,
    Host = 1,
    GameCard = 2,
    NandSystem = 3,
    NandUser = 4,
    SdCard = 5,
};

class RomFSFactory {
public:
    explicit RomFSFactory(Loader::AppLoader& app_loader);
    ~RomFSFactory();

    [[nodiscard]] VirtualFile OpenCurrentProcess() const;

private:
    VirtualFile file;
};

} // namespace FileSys
