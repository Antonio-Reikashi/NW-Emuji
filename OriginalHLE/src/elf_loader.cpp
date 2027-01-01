// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "original_hle/elf_loader.hpp"

#include <algorithm>
#include <utility>

namespace emuji_bios {
namespace {

std::uint16_t word16(const std::vector<std::uint8_t>& bytes, std::size_t at) {
    return static_cast<std::uint16_t>(bytes[at]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(bytes[at + 1]) << 8);
}

std::uint32_t word32(const std::vector<std::uint8_t>& bytes, std::size_t at) {
    std::uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i) {
        value |= static_cast<std::uint32_t>(bytes[at + i]) << (8 * i);
    }
    return value;
}

bool insideFile(std::uint64_t start, std::uint64_t length, std::size_t size) {
    return start <= size && length <= static_cast<std::uint64_t>(size) - start;
}

template <typename T> Result<T> fail(ErrorCode code, const char* message) {
    return {std::nullopt, {code, message}};
}

std::optional<std::uint32_t> ramAlias(std::uint32_t address) {
    if (address >= 0x80000000u && address < 0xC0000000u && (address & 0x1FFFFFFFu) < kRamBytes) return address & 0x1FFFFFFFu;
    if ((address >= 0x20000000u && address < 0x20000000u + kRamBytes) || (address >= 0x30000000u && address < 0x30000000u + kRamBytes))
        return address & (kRamBytes - 1);
    return std::nullopt;
}

}

Result<LoadPlan> inspectElf(const std::vector<std::uint8_t>& file, ElfProfile profile) {
    if (profile != ElfProfile::Strict && profile != ElfProfile::Ps2Observed)
        return fail<LoadPlan>(ErrorCode::UnsupportedFormat, "Unknown ELF load profile");
    if (file.size() > kMaxFileBytes) {
        return fail<LoadPlan>(ErrorCode::FileTooLarge, "File exceeds the 64 MiB laboratory limit");
    }
    if (file.size() < 52) {
        return fail<LoadPlan>(ErrorCode::TruncatedHeader, "ELF32 header requires 52 bytes");
    }
    if (file[0] != 0x7f || file[1] != 'E' || file[2] != 'L' || file[3] != 'F') {
        return fail<LoadPlan>(ErrorCode::InvalidIdentification, "ELF magic is invalid");
    }
    if (file[4] != 1 || file[5] != 1 || file[6] != 1 || file[7] != 0 || file[8] != 0 ||
        word16(file, 16) != 2 || word16(file, 18) != 8 || word32(file, 20) != 1) {
        return fail<LoadPlan>(ErrorCode::UnsupportedFormat,
                              "Requires ELF32 little-endian ET_EXEC EM_MIPS, version 1, unspecified ABI");
    }
    if (word16(file, 40) != 52) {
        return fail<LoadPlan>(ErrorCode::InvalidHeader, "Unexpected ELF32 header size");
    }

    const auto table_offset = word32(file, 28);
    const auto entry_size = word16(file, 42);
    const auto count = word16(file, 44);
    const std::uint32_t max_count = profile == ElfProfile::Ps2Observed ? 0xffffu : kMaxProgramHeaders;
    if (table_offset < 52 || entry_size != 32 || count == 0 || count > max_count ||
        !insideFile(table_offset, static_cast<std::uint64_t>(entry_size) * count, file.size())) {
        return fail<LoadPlan>(ErrorCode::InvalidProgramTable,
                              "Program table is missing, oversized, overlapping the ELF header or truncated");
    }

    LoadPlan plan;
    plan.profile = profile;
    plan.entry = word32(file, 24);
    plan.elf_flags = word32(file, 36);
    std::optional<std::uint32_t> previous_address;
    bool seen_load = false;
    for (std::uint16_t i = 0; i < count; ++i) {
        const auto at = static_cast<std::size_t>(table_offset) + static_cast<std::size_t>(i) * 32;
        const auto type = word32(file, at);
        if (type == 0) {
            continue;
        }
        if (type == 0x70000000) {
            const auto offset = word32(file, at + 4);
            const auto address = word32(file, at + 8);
            const auto alignment = word32(file, at + 28);
            if (plan.register_info || seen_load || word32(file, at + 16) != 24 ||
                word32(file, at + 20) != 24 || word32(file, at + 24) != 4 ||
                (offset & 3u) != 0 || (address & 3u) != 0 ||
                (alignment > 1 && ((alignment & (alignment - 1)) != 0 ||
                 (address % alignment) != (offset % alignment)))) {
                return fail<LoadPlan>(ErrorCode::InvalidRegisterInfo,
                    "REGINFO must be unique, before PT_LOAD, read-only, word-aligned and exactly 24 bytes");
            }
            if (!insideFile(offset, 24, file.size())) {
                return fail<LoadPlan>(ErrorCode::FileRange,
                    "REGINFO record falls outside the input file");
            }
            MipsRegisterInfo info;
            info.general_mask = word32(file, offset);
            for (std::size_t reg = 0; reg < info.coprocessor_masks.size(); ++reg)
                info.coprocessor_masks[reg] = word32(file, offset + 4 + reg * 4);
            info.gp_bits = word32(file, offset + 20);
            plan.register_info = info;
            continue;
        }
        if (type != 1) {
            return fail<LoadPlan>(ErrorCode::UnsupportedProgramType,
                                  "Only PT_NULL, PT_LOAD and PT_MIPS_REGINFO are modeled");
        }
        seen_load = true;
        LoadSegment segment{word32(file, at + 4), word32(file, at + 8),
                            word32(file, at + 16), word32(file, at + 20), word32(file, at + 24)};
        if (profile == ElfProfile::Ps2Observed && segment.file_size == 0 && segment.memory_size == 0)
            continue;
        const auto alignment = word32(file, at + 28);
        if (segment.file_size > segment.memory_size || (segment.flags & ~7u) != 0 ||
            (alignment > 1 && ((alignment & (alignment - 1)) != 0 ||
             (segment.address % alignment) != (segment.file_offset % alignment)))) {
            return fail<LoadPlan>(ErrorCode::InvalidSegment,
                                  "Invalid PT_LOAD sizes, permission bits or alignment");
        }
        if (!insideFile(segment.file_offset, segment.file_size, file.size())) {
            return fail<LoadPlan>(ErrorCode::FileRange, "PT_LOAD bytes fall outside the input file");
        }
        auto end = static_cast<std::uint64_t>(segment.address) + segment.memory_size;
        if (end > (std::uint64_t{1} << 32)) {
            return fail<LoadPlan>(ErrorCode::AddressOverflow, "PT_LOAD range overflows the 32-bit address space");
        }
        if (profile == ElfProfile::Ps2Observed) {
            const auto physical = ramAlias(segment.address);
            if (physical && *physical + static_cast<std::uint64_t>(segment.memory_size) <= kRamBytes) {
                segment.address = *physical;
                end = static_cast<std::uint64_t>(segment.address) + segment.memory_size;
            }
        }
        if (profile == ElfProfile::Ps2Observed && segment.file_size == 0 && segment.address >= kRamBytes)
            continue;
        if (segment.address > kRamBytes || end > kRamBytes) {
            return fail<LoadPlan>(ErrorCode::RamRange, "Only flat RAM addresses 0..32 MiB are modeled; aliases are unsupported");
        }
        if (profile == ElfProfile::Strict && previous_address && segment.address < *previous_address) {
            return fail<LoadPlan>(ErrorCode::SegmentOrder, "PT_LOAD entries must be sorted by virtual address");
        }
        previous_address = segment.address;
        if (segment.memory_size == 0) {
            continue;
        }
        if (profile == ElfProfile::Strict && !plan.segments.empty()) {
            const auto& previous = plan.segments.back();
            if (segment.address < static_cast<std::uint64_t>(previous.address) + previous.memory_size) {
                return fail<LoadPlan>(ErrorCode::SegmentOverlap, "PT_LOAD memory ranges overlap");
            }
        }
        plan.segments.push_back(segment);
    }
    if (plan.segments.empty()) {
        return fail<LoadPlan>(ErrorCode::NoLoadSegments, "No nonempty PT_LOAD segments");
    }
    const bool executable_entry = std::any_of(plan.segments.begin(), plan.segments.end(),
        [&](const LoadSegment& segment) {
            const auto entry = profile == ElfProfile::Ps2Observed ? ramAlias(plan.entry).value_or(plan.entry) : plan.entry;
            return (segment.flags & 1u) != 0 && entry >= segment.address &&
                   static_cast<std::uint64_t>(entry) + 4 <=
                       static_cast<std::uint64_t>(segment.address) + segment.memory_size;
        });
    if (plan.entry == 0 || (plan.entry & 3u) != 0 || !executable_entry) {
        return fail<LoadPlan>(ErrorCode::InvalidEntry,
                              "Entry must be nonzero, 4-byte aligned and wholly inside an executable segment");
    }
    return {std::move(plan), {}};
}

Result<LoadedProgram> loadElf(const std::vector<std::uint8_t>& file, ElfProfile profile) {
    auto inspected = inspectElf(file, profile);
    if (!inspected) {
        return {std::nullopt, std::move(inspected.error)};
    }
    LoadedProgram loaded{std::move(*inspected.value), std::vector<std::uint8_t>(kRamBytes, 0)};
    for (const auto& segment : loaded.plan.segments) {
        std::copy_n(file.begin() + segment.file_offset, segment.file_size,
                    loaded.ram.begin() + segment.address);
        std::fill(loaded.ram.begin() + segment.address + segment.file_size,
                  loaded.ram.begin() + segment.address + segment.memory_size, 0);
    }
    return {std::move(loaded), {}};
}

}
