// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/logging.h"
#include "core/core.h"
#include "core/file_sys/romfs_factory.h"
#include "core/file_sys/vfs/vfs_vector.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/exefs_dir.h"
#include "core/loader/exefs_program.h"

namespace Loader {

AppLoader_ExeFs::AppLoader_ExeFs(FileSys::VirtualFile file_) : AppLoader(std::move(file_)) {
    if (!file) {
        return;
    }
    name = file->GetName();
    auto main = std::make_shared<FileSys::VectorVfsFile>(file->ReadAllBytes(), "main");
    exefs = std::make_shared<FileSys::VectorVfsDirectory>(
        std::vector<FileSys::VirtualFile>{std::move(main)}, std::vector<FileSys::VirtualDir>{}, "exefs");
    metadata = FileSys::ProgramMetadata::GetDefault();
    metadata_loaded = true;
    if (const auto dot = name.rfind('.'); dot != std::string::npos && dot > 0) {
        name.resize(dot);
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
    return ResultStatus::ErrorNoIcon;
}

ResultStatus AppLoader_ExeFs::ReadProgramId(u64& out_program_id) {
    if (!exefs) {
        return ResultStatus::ErrorUnsupportedContent;
    }
    out_program_id = program_id;
    return ResultStatus::Success;
}

ResultStatus AppLoader_ExeFs::ReadRomFS(FileSys::VirtualFile& out_file) {
    return ResultStatus::ErrorNoRomFS;
}

ResultStatus AppLoader_ExeFs::ReadTitle(std::string& title) {
    if (name.empty()) {
        return ResultStatus::ErrorNoControl;
    }
    title = name;
    return ResultStatus::Success;
}

ResultStatus AppLoader_ExeFs::ReadControlData(FileSys::NACP& control) {
    return ResultStatus::ErrorNoControl;
}

}
