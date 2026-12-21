// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <span>
#include <string>
#include <vector>

#include "common/common_types.h"

namespace Core::SaveState {

struct StateIdentity {
    u64 title_id{};
    std::array<u8, 0x20> build_id{};
    u64 code_hash{};
    u32 title_version{};
    u32 reserved{};

    bool operator==(const StateIdentity&) const = default;
};

struct StateFileHeader {
    std::array<char, 8> magic{};
    u32 file_version{};
    u32 content_version{};
    u64 layout{};
    StateIdentity identity;
    s64 created_at{};
    u64 checksum{};
};

struct StateRecordHeader {
    u32 tag{};
    u32 flags{};
    u64 address{};
    u64 raw_size{};
    u64 stored_size{};
    u64 checksum{};
};

enum class StateFileError {
    None,
    Open,
    NotAState,
    OtherVersion,
    Damaged,
    Write,
    NoSpace,
};

class StateFileWriter {
public:
    StateFileWriter() = default;
    ~StateFileWriter();
    StateFileWriter(const StateFileWriter&) = delete;
    StateFileWriter& operator=(const StateFileWriter&) = delete;

    bool Open(const std::filesystem::path& path);
    bool AddSection(u32 tag, std::span<const u8> raw);
    bool AddMemory(u64 address, u64 raw_size, std::span<const u8> stored);
    bool Commit(StateFileHeader header,
                const std::function<bool(const std::filesystem::path&)>& accept = {});

    StateFileError Error() const {
        return m_error.load();
    }
    u64 BytesWritten() const {
        return m_offset;
    }

private:
    bool WriteRecord(StateRecordHeader header, std::span<const u8> stored);
    bool WriteAll(const void* data, size_t size);
    void Discard();

    std::mutex m_mutex;
    std::filesystem::path m_path;
    std::filesystem::path m_part;
    int m_fd{-1};
    u64 m_offset{};
    u64 m_records{};
    u64 m_chain{};
    std::atomic<StateFileError> m_error{StateFileError::None};
};

class StateFileReader {
public:
    struct Piece {
        u64 address{};
        u64 raw_size{};
        u64 stored_size{};
        u64 offset{};
        u64 checksum{};
    };

    StateFileReader() = default;
    ~StateFileReader();
    StateFileReader(const StateFileReader&) = delete;
    StateFileReader& operator=(const StateFileReader&) = delete;

    StateFileError Open(const std::filesystem::path& path, u32 content_version, u64 layout,
                        bool memory = true, u32 oldest_version = 0);
    StateFileError OpenHeader(const std::filesystem::path& path);

    const StateFileHeader& Header() const {
        return m_header;
    }
    bool HasSection(u32 tag) const {
        return m_sections.contains(tag);
    }
    std::span<const u8> Section(u32 tag) const {
        return m_sections.at(tag);
    }
    const std::vector<Piece>& Pieces() const {
        return m_pieces;
    }
    bool ReadPiece(const Piece& piece, std::vector<u8>& scratch, std::span<u8> out) const;

private:
    StateFileError CheckRecords(bool memory);
    bool ReadAt(u64 offset, void* data, size_t size) const;

    int m_fd{-1};
    u64 m_size{};
    StateFileHeader m_header;
    std::map<u32, std::vector<u8>> m_sections;
    std::vector<Piece> m_pieces;
};

constexpr u64 MemoryPieceBytes = 4ull << 20;

}
