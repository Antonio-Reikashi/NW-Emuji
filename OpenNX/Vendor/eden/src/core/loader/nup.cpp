// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "common/logging.h"
#include "core/core.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/nup_archive.h"
#include "core/file_sys/romfs.h"
#include "core/file_sys/romfs_factory.h"
#include "core/file_sys/vfs/vfs_vector.h"
#include "core/hle/kernel/k_process.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/exefs_program.h"
#include "core/loader/nup.h"

namespace Loader {

AppLoader_NUP::AppLoader_NUP(FileSys::VirtualFile file_, std::size_t program_index_)
    : AppLoader(std::move(file_)) {
    archive = FileSys::Nup::Archive::Open(file, &open_error);
    if (!archive) {
        LOG_ERROR(Loader, "{}: {}", file->GetName(), open_error);
        return;
    }
    if (program_index_ >= FileSys::Nup::MaxPrograms || !archive->ProgramPackage(u8(program_index_))) {
        open_error = "the container has no program " + std::to_string(program_index_);
        LOG_ERROR(Loader, "{}: {}", file->GetName(), open_error);
        archive.reset();
        return;
    }
    program_index = u8(program_index_);
    exefs = archive->ProgramExeFS(program_index);

    if (const auto* program = archive->ProgramPackage(program_index)) {
        program_id = program->title_id;
    }
    FileSys::VirtualFile npdm = exefs ? exefs->GetFile("main.npdm") : nullptr;
    if (!npdm) {
        if (const auto* record = archive->ApplicationMeta(FileSys::Nup::MetaType::Npdm)) {
            npdm = std::make_shared<FileSys::VectorVfsFile>(*record, "main.npdm");
        }
    }
    if (npdm && metadata.Load(npdm) == ResultStatus::Success) {
        metadata_loaded = true;
        program_id = metadata.GetTitleID();
    }

    auto control = archive->ProgramSideDirectory("control", program_index);
    if (!control && program_index != 0) {
        control = archive->ProgramSideDirectory("control");
    }
    if (control) {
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
    if (!nacp) {
        if (const auto* record = archive->ApplicationMeta(FileSys::Nup::MetaType::Nacp)) {
            nacp = std::make_unique<FileSys::NACP>(
                std::make_shared<FileSys::VectorVfsFile>(*record, "control.nacp"));
        }
    }
    if (icon_data.empty()) {
        if (const auto* record = archive->ApplicationMeta(FileSys::Nup::MetaType::Icon)) {
            icon_data = *record;
        }
    }
    if (const auto* record = archive->ApplicationMeta(FileSys::Nup::MetaType::TitleName)) {
        title_name.assign(record->begin(), record->end());
    }
    for (const auto* addon : archive->AddOnPackages()) {
        LOG_INFO(Loader, "add-on package {:016X} is not mounted", addon->title_id);
    }
}

AppLoader_NUP::~AppLoader_NUP() = default;

FileType AppLoader_NUP::IdentifyType(const FileSys::VirtualFile& file) {
    return FileSys::Nup::Archive::HasSignature(file) ? FileType::NUP : FileType::Error;
}

AppLoader_NUP::LoadResult AppLoader_NUP::Load(Kernel::KProcess& process, Core::System& system) {
    if (is_loaded) {
        return {ResultStatus::ErrorAlreadyLoaded, {}};
    }
    if (!archive) {
        return {ResultStatus::ErrorUnsupportedContent, {}};
    }
    if (!exefs || !metadata_loaded) {
        return {ResultStatus::ErrorBadNPDMHeader, {}};
    }
    LOG_INFO(Loader, "{} packages, {} files, program {} of {}", archive->Packages().size(),
             archive->FileCount(), program_index, archive->ProgramIndices().size());
    metadata.Print();

    if (const auto res = LoadExeFsModules(process, system, exefs, metadata);
        res != ResultStatus::Success) {
        return {res, {}};
    }

    system.GetFileSystemController().RegisterProcess(
        process.GetProcessId(), program_id, std::make_unique<FileSys::RomFSFactory>(*this));

    is_loaded = true;
    return {ResultStatus::Success,
            LoadParameters{metadata.GetMainThreadPriority(), metadata.GetMainThreadStackSize()}};
}

ResultStatus AppLoader_NUP::ReadIcon(std::vector<u8>& buffer) {
    if (icon_data.empty()) {
        return ResultStatus::ErrorNoIcon;
    }
    buffer = icon_data;
    return ResultStatus::Success;
}

ResultStatus AppLoader_NUP::ReadProgramId(u64& out_program_id) {
    if (!archive) {
        return ResultStatus::ErrorUnsupportedContent;
    }
    out_program_id = program_id;
    return ResultStatus::Success;
}

ResultStatus AppLoader_NUP::ReadRomFS(FileSys::VirtualFile& out_file) {
    if (!archive) {
        return ResultStatus::ErrorUnsupportedContent;
    }
    if (!romfs_built) {
        romfs_built = true;
        if (const auto tree = archive->ProgramRomFS(program_index)) {
            romfs = FileSys::CreateRomFS(tree);
        }
    }
    if (!romfs) {
        return ResultStatus::ErrorNoRomFS;
    }
    out_file = romfs;
    return ResultStatus::Success;
}

ResultStatus AppLoader_NUP::ReadTitle(std::string& title) {
    if (nacp) {
        title = nacp->GetApplicationName();
        if (!title.empty()) {
            return ResultStatus::Success;
        }
    }
    if (!title_name.empty()) {
        title = title_name;
        return ResultStatus::Success;
    }
    return ResultStatus::ErrorNoControl;
}

ResultStatus AppLoader_NUP::ReadControlData(FileSys::NACP& control) {
    if (!nacp) {
        return ResultStatus::ErrorNoControl;
    }
    control = *nacp;
    return ResultStatus::Success;
}

}
