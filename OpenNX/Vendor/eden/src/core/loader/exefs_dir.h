// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifndef NX_PACKAGE_TITLES
#error "exefs_dir.h is only part of builds with NX_PACKAGE_TITLES"
#endif

#include <memory>
#include <string>
#include <vector>

#include "common/common_types.h"
#include "core/file_sys/program_metadata.h"
#include "core/loader/loader.h"

namespace FileSys {
class NACP;
}

namespace Loader {

class AppLoader_ExeFs final : public AppLoader {
public:
    explicit AppLoader_ExeFs(FileSys::VirtualFile file);
    ~AppLoader_ExeFs() override;

    static FileType IdentifyType(const FileSys::VirtualFile& file);

    FileType GetFileType() const override {
        return IdentifyType(file);
    }

    LoadResult Load(Kernel::KProcess& process, Core::System& system) override;

    ResultStatus ReadIcon(std::vector<u8>& buffer) override;
    ResultStatus ReadProgramId(u64& out_program_id) override;
    ResultStatus ReadRomFS(FileSys::VirtualFile& out_file) override;
    ResultStatus ReadTitle(std::string& title) override;
    ResultStatus ReadControlData(FileSys::NACP& control) override;

    bool IsFolder() const {
        return folder;
    }

private:
    FileSys::VirtualDir exefs;
    FileSys::VirtualDir romfs_dir;
    FileSys::VirtualFile romfs;
    bool romfs_built = false;
    bool folder = false;
    FileSys::ProgramMetadata metadata;
    bool metadata_loaded = false;
    std::unique_ptr<FileSys::NACP> nacp;
    std::vector<u8> icon_data;
    std::string name;
    u64 program_id{};
};

}
