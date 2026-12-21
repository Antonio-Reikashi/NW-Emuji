// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: Copyright 2018 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <span>

#include "common/common_funcs.h"
#include "common/logging.h"
#include "common/lz4_compression.h"
#include "common/random.h"
#include "common/settings.h"
#include "common/swap.h"
#include "common/zbic_compression.h"
#include "core/core.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/hle/kernel/code_set.h"
#include "core/hle/kernel/k_process.h"
#include "core/loader/exefs_program.h"
#include "core/savestate/restore_hints.h"
#include "core/memory.h"

namespace Loader {
namespace {


struct ModuleSegment {
    u32_le offset;
    u32_le location;
    u32_le size;
    u32_le extra;
};
static_assert(sizeof(ModuleSegment) == 0x10);

struct ModuleHeader {
    u32_le magic;
    u32_le version;
    u32 reserved;
    u32_le flags;
    std::array<ModuleSegment, 3> segments;
    std::array<u8, 0x20> build_id;
    std::array<u32_le, 3> stored_size;
    std::array<u8, 0x1C> padding;
    std::array<u32_le, 6> extents;
    std::array<std::array<u8, 0x20>, 3> hashes;

    bool IsCompressed(size_t i) const {
        return ((flags >> i) & 1) != 0;
    }
    bool UsesZbic() const {
        return ((flags >> 7) & 1) != 0;
    }
};
static_assert(sizeof(ModuleHeader) == 0x100);
static_assert(std::is_trivially_copyable_v<ModuleHeader>);

struct ArgumentHeader {
    u32_le allocated_size;
    u32_le actual_size;
    std::array<u8, 0x18> padding;
};
static_assert(sizeof(ArgumentHeader) == 0x20);

constexpr u32 ArgumentAllocation = 0x9000;
constexpr u32 ModuleMagic = Common::MakeMagic('N', 'S', 'O', '0');

constexpr std::array StaticModules = {"rtld",    "main",    "subsdk0", "subsdk1", "subsdk2",
                                      "subsdk3", "subsdk4", "subsdk5", "subsdk6", "subsdk7",
                                      "subsdk8", "subsdk9", "sdk"};

constexpr u32 PageAlign(u64 size) {
    return static_cast<u32>((size + Core::Memory::YUZU_PAGEMASK) & ~Core::Memory::YUZU_PAGEMASK);
}

std::optional<VAddr> PlaceModule(Kernel::KProcess* process, Core::System& system,
                                 const FileSys::VfsFile& file, VAddr base, bool with_args) {
    ModuleHeader header{};
    if (file.GetSize() < sizeof(header) || file.ReadObject(&header) != sizeof(header) ||
        header.magic != ModuleMagic) {
        return std::nullopt;
    }

    const auto& last = header.segments[2];
    Kernel::CodeSet codeset;
    codeset.memory.resize(u64(last.location) + last.size);

    std::vector<u8> stored;
    std::vector<u8> unpacked;
    for (size_t i = 0; i < header.segments.size(); ++i) {
        const auto& seg = header.segments[i];
        if (u64(seg.location) + seg.size > codeset.memory.size()) {
            return std::nullopt;
        }
        stored.resize(header.stored_size[i]);
        if (file.Read(stored.data(), stored.size(), seg.offset) != stored.size()) {
            return std::nullopt;
        }
        u8* const dst = codeset.memory.data() + seg.location;
        if (!header.IsCompressed(i)) {
            std::memcpy(dst, stored.data(), std::min<size_t>(seg.size, stored.size()));
        } else {
            unpacked.resize(seg.size);
            int produced;
            if (header.UsesZbic()) {
                produced = Common::Compression::DecompressDataZBIC(
                    std::span<u8>{unpacked}, std::span<const u8>{stored});
            } else {
                produced = Common::Compression::DecompressDataLZ4(
                    unpacked.data(), seg.size, stored.data(), stored.size());
            }
            if (produced != int(seg.size) && !(header.UsesZbic() && produced > 0)) {
                LOG_ERROR(Loader, "{}: segment {} unpacked to {} of {} bytes", file.GetName(), i,
                          produced, seg.size);
                return std::nullopt;
            }
            std::memcpy(dst, unpacked.data(), seg.size);
        }
        codeset.segments[i].addr = seg.location;
        codeset.segments[i].offset = seg.location;
        codeset.segments[i].size = seg.size;
    }

    const auto args = Settings::values.program_args.GetValue();
    if (with_args && !args.empty()) {
        codeset.DataSegment().size += ArgumentAllocation;
        const ArgumentHeader arg_header{ArgumentAllocation, static_cast<u32>(args.size()), {}};
        const size_t at = codeset.memory.size();
        codeset.memory.resize(at + ArgumentAllocation);
        std::memcpy(codeset.memory.data() + at, &arg_header, sizeof(arg_header));
        std::memcpy(codeset.memory.data() + at + sizeof(arg_header), args.data(),
                    std::min<size_t>(args.size(), ArgumentAllocation - sizeof(arg_header)));
    }

    const u32 bss = header.segments[2].extra;
    codeset.DataSegment().size += bss;
    const u32 image_size = PageAlign(codeset.memory.size() + bss);
    codeset.memory.resize(image_size);
    for (auto& seg : codeset.segments) {
        seg.size = PageAlign(seg.size);
    }

    if (process == nullptr) {
        return base + image_size;
    }
    if (file.GetName() == "main") {
        system.SetApplicationProcessBuildID(header.build_id);
    }
    process->LoadModule(system.Kernel(), std::move(codeset), base);
    return base + image_size;
}

}

bool IsExecutableModule(const FileSys::VirtualFile& file) {
    u32 magic{};
    return file && file->ReadObject(&magic) == sizeof(magic) && magic == ModuleMagic;
}

ResultStatus LoadExeFsModules(Kernel::KProcess& process, Core::System& system,
                              const FileSys::VirtualDir& exefs,
                              const FileSys::ProgramMetadata& metadata) {
    if (!exefs) {
        return ResultStatus::ErrorUnsupportedContent;
    }

    VAddr code_size{};
    for (const char* name : StaticModules) {
        if (const auto module = exefs->GetFile(name)) {
            const auto next = PlaceModule(nullptr, system, *module, code_size,
                                          std::strcmp(name, "rtld") == 0);
            if (!next) {
                LOG_ERROR(Loader, "module {} is not a valid executable module", name);
                return ResultStatus::ErrorUnsupportedContent;
            }
            code_size = *next;
        }
    }
    if (code_size == 0) {
        return ResultStatus::ErrorUnsupportedContent;
    }

    const u64 seed = Settings::values.rng_seed_enabled.GetValue()
                         ? Settings::values.rng_seed.GetValue()
                         : Common::Random::Random64(0);
    size_t aslr_offset = (seed << 12) & 0xfff000;
    if (const auto* hints = Core::SaveState::GetRestoreHints(); hints != nullptr) {
        const auto offset =
            Core::SaveState::CodeOffset(metadata.GetAddressSpaceType(), hints->code_address);
        if (!offset) {
            return ResultStatus::ErrorUnsupportedContent;
        }
        aslr_offset = *offset;
    }
    if (process.LoadFromMetadata(system.Kernel(), metadata, code_size, 0, aslr_offset).IsError()) {
        return ResultStatus::ErrorUnableToParseKernelMetadata;
    }

    VAddr next_addr = GetInteger(process.GetEntryPoint());
    for (const char* name : StaticModules) {
        if (const auto module = exefs->GetFile(name)) {
            const VAddr at = next_addr;
            const auto next = PlaceModule(&process, system, *module, at,
                                          std::strcmp(name, "rtld") == 0);
            if (!next) {
                return ResultStatus::ErrorUnsupportedContent;
            }
            LOG_INFO(Loader, "module {} at {:#x}", name, at);
            next_addr = *next;
        }
    }
    return ResultStatus::Success;
}

}
