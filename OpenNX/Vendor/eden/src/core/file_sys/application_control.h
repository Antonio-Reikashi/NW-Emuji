// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <memory>
#include <utility>
#include "common/common_types.h"
#include "core/file_sys/vfs/vfs_types.h"

namespace Core {
class System;
}

namespace FileSys {

class NACP;

using ControlMetadata = std::pair<std::unique_ptr<NACP>, VirtualFile>;

[[nodiscard]] ControlMetadata GetApplicationControl(Core::System& system, u64 application_id);

}
