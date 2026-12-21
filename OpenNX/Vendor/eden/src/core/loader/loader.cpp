// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <array>
#include <memory>
#include <ostream>
#include <string>
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/string_util.h"
#include "core/core.h"
#include "core/loader/nro.h"
#ifdef NX_PACKAGE_TITLES
#include "core/loader/exefs_dir.h"
#include "core/loader/nup.h"
#endif

namespace Loader {

FileType IdentifyFile(FileSys::VirtualFile file) {
    if (AppLoader_NRO::IdentifyType(file) == FileType::NRO) {
        return FileType::NRO;
    }
    return FileType::Unknown;
}

FileType GuessFromFilename(const std::string& name) {
    const auto extension =
        Common::ToLower(std::string(Common::FS::GetExtensionFromFilename(name)));
    return extension == "nro" ? FileType::NRO : FileType::Unknown;
}

std::string GetFileTypeString(FileType type) {
    return type == FileType::NRO ? "NRO" : "unknown";
}

constexpr std::array<const char*, 20> RESULT_MESSAGES{
    "The operation completed successfully.",
    "The loader requested to load is already loaded.",
    "The operation is not implemented.",
    "The loader is not initialized properly.",
    "The NPDM file has a bad header.",
    "The NPDM has a bad ACID header.",
    "The NPDM has a bad ACI header,",
    "The NPDM file has a bad file access control.",
    "The NPDM has a bad file access header.",
    "The NPDM has bad kernel capability descriptors.",
    "The PFS/HFS partition has a bad header.",
    "The PFS/HFS partition has incorrect size as determined by the header.",
    "This file is not supported. Only homebrew executables (NRO) can be loaded.",
    "The file could not be found or does not exist.",
    "Unable to completely parse the kernel metadata when loading the emulated process",
    "The RomFS could not be found.",
    "The ELF file has incorrect size as determined by the header.",
    "There was a general error loading the NRO into emulated memory.",
    "There is no icon available.",
    "There is no control data available.",
};

std::string GetResultStatusString(ResultStatus status) {
    return RESULT_MESSAGES.at(static_cast<std::size_t>(status));
}

std::ostream& operator<<(std::ostream& os, ResultStatus status) {
    os << RESULT_MESSAGES.at(static_cast<std::size_t>(status));
    return os;
}

AppLoader::AppLoader(FileSys::VirtualFile file_) : file(std::move(file_)) {}
AppLoader::~AppLoader() = default;

std::unique_ptr<AppLoader> GetLoader(Core::System& system, FileSys::VirtualFile file,
                                     std::size_t program_index) {
    if (!file) {
        return nullptr;
    }


#ifdef NX_PACKAGE_TITLES
    if (AppLoader_NUP::IdentifyType(file) == FileType::NUP) {
        return std::make_unique<AppLoader_NUP>(std::move(file), program_index);
    }
    if (AppLoader_ExeFs::IdentifyType(file) == FileType::ExeFs) {
        return std::make_unique<AppLoader_ExeFs>(std::move(file));
    }
#endif

    if (IdentifyFile(file) != FileType::NRO) {
        LOG_ERROR(Loader, "{} is not a program this build can start (NUP, NRO, NSO)", file->GetName());
        return nullptr;
    }
    if (GuessFromFilename(file->GetName()) != FileType::NRO) {
        LOG_WARNING(Loader, "{} is an NRO without the .nro extension", file->GetName());
    }

    LOG_DEBUG(Loader, "Loading file {} as NRO...", file->GetName());
    return std::make_unique<AppLoader_NRO>(std::move(file));
}

} // namespace Loader
