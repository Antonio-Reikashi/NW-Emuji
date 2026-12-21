// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include <vector>
#include "core/core.h"
#include "core/file_sys/application_control.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/vfs/vfs_vector.h"
#include "core/hle/service/glue/glue_manager.h"
#include "core/loader/loader.h"

namespace FileSys {

ControlMetadata GetApplicationControl(Core::System& system, u64 application_id) {
    if (application_id == 0) {
        return {};
    }

    std::vector<u8> control;
    if (system.GetARPManager().GetControlProperty(&control, application_id).IsError() ||
        control.size() < sizeof(RawNACP)) {
        return {};
    }

    auto nacp = std::make_unique<NACP>(
        std::make_shared<VectorVfsFile>(std::move(control), "control.nacp"));

    VirtualFile icon;
    if (system.IsPoweredOn() && system.GetApplicationProcessProgramID() == application_id) {
        std::vector<u8> icon_data;
        if (system.GetAppLoader().ReadIcon(icon_data) == Loader::ResultStatus::Success) {
            icon = std::make_shared<VectorVfsFile>(std::move(icon_data), "icon.dat");
        }
    }

    return {std::move(nacp), std::move(icon)};
}

}
