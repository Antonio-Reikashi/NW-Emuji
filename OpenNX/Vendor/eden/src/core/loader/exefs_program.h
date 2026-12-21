// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#if !defined(NX_PACKAGE_TITLES)
#error "exefs_program.h is only part of builds with a program loader option"
#endif

#include "core/file_sys/program_metadata.h"
#include "core/file_sys/vfs/vfs_types.h"
#include "core/loader/loader.h"

namespace Core {
class System;
}

namespace Kernel {
class KProcess;
}

namespace Loader {

ResultStatus LoadExeFsModules(Kernel::KProcess& process, Core::System& system,
                              const FileSys::VirtualDir& exefs,
                              const FileSys::ProgramMetadata& metadata);

bool IsExecutableModule(const FileSys::VirtualFile& file);

}
