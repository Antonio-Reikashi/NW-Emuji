// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace emuji_bios {

inline constexpr std::uint32_t kRamBytes = 32u * 1024u * 1024u;
inline constexpr std::size_t kMaxFileBytes = 64u * 1024u * 1024u;
inline constexpr std::uint16_t kMaxProgramHeaders = 128;

enum class ElfProfile {
    Strict,
    Ps2Observed
};

enum class ErrorCode {
    None, FileTooLarge, TruncatedHeader, InvalidIdentification, UnsupportedFormat,
    InvalidHeader, InvalidProgramTable, UnsupportedProgramType, InvalidSegment,
    FileRange, AddressOverflow, RamRange, SegmentOrder, SegmentOverlap,
    NoLoadSegments, InvalidEntry, StackOverlap, InvalidRegisterInfo
};

struct Error {
    ErrorCode code = ErrorCode::None;
    std::string message;
};

template <typename T> struct Result {
    std::optional<T> value;
    Error error;
    explicit operator bool() const noexcept { return value.has_value(); }
};

struct LoadSegment {
    std::uint32_t file_offset = 0;
    std::uint32_t address = 0;
    std::uint32_t file_size = 0;
    std::uint32_t memory_size = 0;
    std::uint32_t flags = 0;
};

struct MipsRegisterInfo {
    std::uint32_t general_mask = 0;
    std::array<std::uint32_t, 4> coprocessor_masks{};
    std::uint32_t gp_bits = 0;
};

struct LoadPlan {
    std::uint32_t entry = 0;
    std::uint32_t elf_flags = 0;
    std::vector<LoadSegment> segments;
    std::optional<MipsRegisterInfo> register_info;
    ElfProfile profile = ElfProfile::Strict;
};

struct LoadedProgram {
    LoadPlan plan;
    std::vector<std::uint8_t> ram;
};

Result<LoadPlan> inspectElf(const std::vector<std::uint8_t>& file,
                          ElfProfile profile = ElfProfile::Strict);
Result<LoadedProgram> loadElf(const std::vector<std::uint8_t>& file,
                            ElfProfile profile = ElfProfile::Strict);

}

namespace original_hle = emuji_bios;
