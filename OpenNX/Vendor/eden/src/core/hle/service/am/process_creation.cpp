// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2024 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include "core/core.h"
#include "core/file_sys/control_metadata.h"
#include "core/hle/service/am/process_creation.h"
#include "core/hle/service/glue/glue_manager.h"
#include "core/hle/service/os/process.h"
#include "core/loader/loader.h"

namespace Service::AM {

std::unique_ptr<Process> CreateApplicationProcess(std::vector<u8>& out_control,
                                                  std::unique_ptr<Loader::AppLoader>& out_loader,
                                                  Loader::ResultStatus& out_load_result,
                                                  Core::System& system, FileSys::VirtualFile file,
                                                  std::size_t program_index) {
    out_loader = Loader::GetLoader(system, std::move(file), program_index);
    if (!out_loader) {
        out_load_result = Loader::ResultStatus::ErrorUnsupportedContent;
        return nullptr;
    }

    auto process = std::make_unique<Process>(system);
    if (!process->Initialize(*out_loader, out_load_result)) {
        return nullptr;
    }

    FileSys::NACP nacp;
    if (out_loader->ReadControlData(nacp) == Loader::ResultStatus::Success) {
        out_control = nacp.GetRawBytes();
    } else {
        out_control.assign(sizeof(FileSys::RawNACP), 0);
    }

    Service::Glue::ApplicationLaunchProperty launch{};
    launch.title_id = process->GetProgramId();
    launch.version = 0;
    launch.base_game_storage_id = FileSys::StorageId::None;
    launch.update_storage_id = FileSys::StorageId::None;

    system.GetARPManager().Register(launch.title_id, launch, out_control);
    return process;
}

} // namespace Service::AM
