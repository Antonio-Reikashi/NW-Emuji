// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#ifndef NX_PACKAGE_TITLES
#error "nup_archive.h is only part of builds with NX_PACKAGE_TITLES"
#endif

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "common/common_types.h"
#include "core/file_sys/vfs/vfs_types.h"

namespace FileSys::Nup {

constexpr std::size_t MaxPrograms = 16;

enum class PackageKind : u8 {
    Base = 0,
    Update = 1,
    AddOn = 2,
    AddOnUpdate = 3,
    System = 4,
};

enum class MetaType : u16 {
    Npdm = 0x0001,
    Nacp = 0x0002,
    Icon = 0x0003,
    DisplayVersion = 0x0004,
    TitleName = 0x0005,
    Publisher = 0x0006,
    BuildId = 0x0007,
    SourceName = 0x0008,
    LocalizedTitles = 0x0009,
    LocalizedIcons = 0x000A,
};

struct Package {
    u64 title_id{};
    u32 version{};
    PackageKind kind{};
    bool standalone_update{};
    u8 program_index{};
    u32 root_dir{};
    std::optional<u32> exefs_dir;
    std::optional<u32> romfs_dir;
    std::map<u16, std::vector<u8>> meta;
    std::map<std::string, std::vector<u8>> localized_titles;
    std::map<std::string, std::vector<u8>> localized_icons;
};

struct Options {
    std::string cache_directory;
    u64 memory_file_limit = 16ULL << 20;
    u64 memory_budget = 96ULL << 20;
};
void SetOptions(const Options& options);
Options GetOptions();

u64 ResidentBytes();

void TrimMemory();

class Archive : public std::enable_shared_from_this<Archive> {
public:
    ~Archive();

    static std::shared_ptr<Archive> Open(VirtualFile file, std::string* error = nullptr);

    static bool HasSignature(const VirtualFile& file);

    const std::vector<Package>& Packages() const;
    std::vector<u8> ProgramIndices() const;
    const Package* BasePackage(u8 program_index = 0) const;
    std::vector<const Package*> UpdatePackages(u8 program_index = 0) const;
    std::vector<const Package*> AddOnPackages() const;

    const Package* ProgramPackage(u8 program_index = 0) const;

    VirtualDir PackageDirectory(const Package& package, u32 dir_index) const;

    VirtualDir ProgramExeFS(u8 program_index = 0) const;

    VirtualDir ProgramRomFS(u8 program_index = 0) const;

    VirtualDir ProgramSideDirectory(std::string_view name, u8 program_index = 0) const;

    const std::vector<u8>* ApplicationMeta(MetaType type) const;

    bool VerifyAll(const std::function<bool(u64, u64)>& progress, std::string* error) const;

    u64 PendingCacheBytes() const;
    bool PrepareCache(const std::function<bool(u64, u64)>& progress, std::string* error) const;

    u64 FileCount() const;
    u64 TotalContentSize() const;
    const std::array<u8, 16>& Uuid() const;

    struct Impl;

private:
    explicit Archive(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl;
};

}
