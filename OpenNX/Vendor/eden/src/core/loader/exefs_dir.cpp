// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/logging.h"
#include "core/core.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/romfs_factory.h"
#include "core/file_sys/vfs/vfs_vector.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/exefs_dir.h"
#include "core/loader/exefs_program.h"

namespace Loader {

namespace {

FileSys::VirtualDir Child(const FileSys::VirtualDir& dir, std::string_view name) {
    return dir ? dir->GetSubdirectory(name) : nullptr;
}

}

AppLoader_ExeFs::AppLoader_ExeFs(FileSys::VirtualFile file_) : AppLoader(std::move(file_)) {
    if (!file) {
        return;
    }
    name = file->GetName();
    const auto dir = file->GetContainingDirectory();
    const auto npdm = name == "main" && dir ? dir->GetFile("main.npdm") : nullptr;
    if (npdm) {
        folder = true;
        exefs = dir;
        metadata_loaded = metadata.Load(npdm) == ResultStatus::Success;
        const auto root = dir->GetName() == "exefs" && dir->GetParentDirectory() ? dir->GetParentDirectory() : dir;
        romfs_dir = Child(root, "romfs");
        if (const auto control = Child(root, "control")) {
            if (const auto nacp_file = control->GetFile("control.nacp")) {
                nacp = std::make_unique<FileSys::NACP>(nacp_file);
            }
            for (const auto& language : FileSys::LANGUAGE_NAMES) {
                if (const auto icon = control->GetFile("icon_" + std::string(language) + ".dat")) {
                    icon_data = icon->ReadAllBytes();
                    break;
                }
            }
        }
        if (root && root != dir) {
            name = root->GetName();
        }
    } else {
        auto main = std::make_shared<FileSys::VectorVfsFile>(file->ReadAllBytes(), "main");
        exefs = std::make_shared<FileSys::VectorVfsDirectory>(
            std::vector<FileSys::VirtualFile>{std::move(main)}, std::vector<FileSys::VirtualDir>{}, "exefs");
        metadata = FileSys::ProgramMetadata::GetDefault();
        metadata_loaded = true;
        if (const auto dot = name.rfind('.'); dot != std::string::npos && dot > 0) {
            name.resize(dot);
        }
    }
    if (metadata_loaded) {
        program_id = metadata.GetTitleID();
    }
}

AppLoader_ExeFs::~AppLoader_ExeFs() = default;

FileType AppLoader_ExeFs::IdentifyType(const FileSys::VirtualFile& file) {
    return IsExecutableModule(file) ? FileType::ExeFs : FileType::Error;
}

AppLoader_ExeFs::LoadResult AppLoader_ExeFs::Load(Kernel::KProcess& process, Core::System& system) {
    if (is_loaded) {
        return {ResultStatus::ErrorAlreadyLoaded, {}};
    }
    if (!exefs) {
        return {ResultStatus::ErrorUnsupportedContent, {}};
    }
    if (!metadata_loaded) {
        return {ResultStatus::ErrorBadNPDMHeader, {}};
    }
    metadata.Print();
    if (const auto res = LoadExeFsModules(process, system, exefs, metadata); res != ResultStatus::Success) {
        return {res, {}};
    }
    system.GetFileSystemController().RegisterProcess(process.GetProcessId(), program_id,
                                                     std::make_unique<FileSys::RomFSFactory>(*this));
    is_loaded = true;
    return {ResultStatus::Success, LoadParameters{metadata.GetMainThreadPriority(), metadata.GetMainThreadStackSize()}};
}

ResultStatus AppLoader_ExeFs::ReadIcon(std::vector<u8>& buffer) {
    if (icon_data.empty()) {
        return ResultStatus::ErrorNoIcon;
    }
    buffer = icon_data;
    return ResultStatus::Success;
}

ResultStatus AppLoader_ExeFs::ReadProgramId(u64& out_program_id) {
    if (!exefs) {
        return ResultStatus::ErrorUnsupportedContent;
    }
    out_program_id = program_id;
    return ResultStatus::Success;
}

ResultStatus AppLoader_ExeFs::ReadRomFS(FileSys::VirtualFile& out_file) {
    if (!romfs_built) {
        romfs_built = true;
        if (romfs_dir) {
            romfs = FileSys::CreateRomFS(romfs_dir);
        }
    }
    if (!romfs) {
        return ResultStatus::ErrorNoRomFS;
    }
    out_file = romfs;
    return ResultStatus::Success;
}

ResultStatus AppLoader_ExeFs::ReadTitle(std::string& title) {
    if (nacp) {
        title = nacp->GetApplicationName();
        if (!title.empty()) {
            return ResultStatus::Success;
        }
    }
    if (name.empty()) {
        return ResultStatus::ErrorNoControl;
    }
    title = name;
    return ResultStatus::Success;
}

ResultStatus AppLoader_ExeFs::ReadControlData(FileSys::NACP& control) {
    if (!nacp) {
        return ResultStatus::ErrorNoControl;
    }
    control = *nacp;
    return ResultStatus::Success;
}

}
