// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2019 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstring>
#include <span>

#include "core/file_sys/system_archive/data/open_fonts.h"
#include "core/file_sys/system_archive/shared_font.h"
#include "core/file_sys/vfs/vfs_vector.h"
#include "core/hle/service/ns/platform_service_manager.h"

namespace FileSys::SystemArchive {

namespace {

VirtualFile PackBFTTF(std::span<const u8> data, const std::string& name) {
    std::vector<u32> vec((data.size() + sizeof(u32) - 1) / sizeof(u32));
    std::memcpy(vec.data(), data.data(), data.size());

    std::vector<u8> bfttf(vec.size() * sizeof(u32) + sizeof(u64));

    size_t offset = 0;
    Service::NS::EncodeSharedFont(vec, bfttf, offset);
    return std::make_shared<VectorVfsFile>(std::move(bfttf), name);
}

VirtualDir MakeFontDirectory(std::vector<VirtualFile> files) {
    return std::make_shared<VectorVfsDirectory>(std::move(files), std::vector<VirtualDir>{});
}

} // Anonymous namespace

VirtualDir FontNintendoExtension() {
    return MakeFontDirectory({
        PackBFTTF(SharedFontData::OpenFontJapanese(), "nintendo_ext_003.bfttf"),
        PackBFTTF(SharedFontData::OpenFontJapanese(), "nintendo_ext2_003.bfttf"),
    });
}

VirtualDir FontStandard() {
    return MakeFontDirectory({
        PackBFTTF(SharedFontData::OpenFontJapanese(), "nintendo_udsg-r_std_003.bfttf"),
    });
}

VirtualDir FontKorean() {
    return MakeFontDirectory({
        PackBFTTF(SharedFontData::OpenFontKorean(), "nintendo_udsg-r_ko_003.bfttf"),
    });
}

VirtualDir FontChineseTraditional() {
    return MakeFontDirectory({
        PackBFTTF(SharedFontData::OpenFontJapanese(), "nintendo_udjxh-db_zh-tw_003.bfttf"),
    });
}

VirtualDir FontChineseSimple() {
    return MakeFontDirectory({
        PackBFTTF(SharedFontData::OpenFontJapanese(), "nintendo_udsg-r_org_zh-cn_003.bfttf"),
        PackBFTTF(SharedFontData::OpenFontJapanese(), "nintendo_udsg-r_ext_zh-cn_003.bfttf"),
    });
}

} // namespace FileSys::SystemArchive
