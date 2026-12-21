// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstring>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common/cityhash.h"
#include "common/logging.h"
#include "common/zstd_compression.h"
#include "core/savestate/state_file.h"

namespace Core::SaveState {

namespace {

constexpr std::array<char, 8> Magic{'N', 'X', 'S', 'T', 'A', 'T', 'E', '2'};
constexpr u32 FileVersion = 2;

constexpr u32 Tag(char a, char b, char c, char d) {
    return u32(u8(a)) | (u32(u8(b)) << 8) | (u32(u8(c)) << 16) | (u32(u8(d)) << 24);
}
constexpr u32 TagMemory = Tag('M', 'E', 'M', 'C');
constexpr u32 TagEnd = Tag('E', 'N', 'D', '!');

constexpr u64 MaxSectionBytes = 1ull << 30;
constexpr u64 MaxRecords = 1u << 20;

u64 Hash(std::span<const u8> data) {
    return Common::CityHash64(reinterpret_cast<const char*>(data.data()), data.size());
}

u64 HeaderChecksum(const StateFileHeader& h) {
    return Common::CityHash64(reinterpret_cast<const char*>(&h), offsetof(StateFileHeader, checksum));
}

u64 Chain(u64 chain, const StateRecordHeader& r) {
    return Common::CityHash64WithSeed(reinterpret_cast<const char*>(&r), sizeof(r), chain);
}

constexpr u64 StoredLimit(u64 raw) {
    return raw + raw / 128 + 1024;
}

}

StateFileWriter::~StateFileWriter() {
    Discard();
}

void StateFileWriter::Discard() {
    if (m_fd >= 0) {
        ::close(m_fd);
        m_fd = -1;
        ::unlink(m_part.c_str());
    }
}

bool StateFileWriter::Open(const std::filesystem::path& path) {
    m_path = path;
    m_part = path.string() + ".part";
    m_fd = ::open(m_part.c_str(), O_CREAT | O_TRUNC | O_RDWR | O_CLOEXEC, 0644);
    if (m_fd < 0) {
        m_error = errno == ENOSPC ? StateFileError::NoSpace : StateFileError::Write;
        return false;
    }
    const StateFileHeader empty{};
    return WriteAll(&empty, sizeof(empty));
}

bool StateFileWriter::WriteAll(const void* data, size_t size) {
    const auto* p = static_cast<const u8*>(data);
    while (size > 0) {
        const ssize_t n = ::write(m_fd, p, std::min<size_t>(size, 64u << 20));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            m_error = errno == ENOSPC || errno == EDQUOT ? StateFileError::NoSpace
                                                         : StateFileError::Write;
            return false;
        }
        p += n;
        size -= static_cast<size_t>(n);
        m_offset += static_cast<u64>(n);
    }
    return true;
}

bool StateFileWriter::WriteRecord(StateRecordHeader header, std::span<const u8> stored) {
    header.stored_size = stored.size();
    header.checksum = Hash(stored);
    std::scoped_lock lk{m_mutex};
    if (m_fd < 0 || m_error.load() != StateFileError::None) {
        return false;
    }
    ++m_records;
    m_chain = Chain(m_chain, header);
    return WriteAll(&header, sizeof(header)) && WriteAll(stored.data(), stored.size());
}

bool StateFileWriter::AddSection(u32 tag, std::span<const u8> raw) {
    const auto stored = Common::Compression::CompressDataZSTD(raw.data(), raw.size(), 1);
    return WriteRecord({.tag = tag, .raw_size = raw.size()}, stored);
}

bool StateFileWriter::AddMemory(u64 address, u64 raw_size, std::span<const u8> stored) {
    return WriteRecord({.tag = TagMemory, .address = address, .raw_size = raw_size}, stored);
}

bool StateFileWriter::Commit(StateFileHeader header,
                             const std::function<bool(const std::filesystem::path&)>& accept) {
    std::scoped_lock lk{m_mutex};
    if (m_fd < 0 || m_error.load() != StateFileError::None) {
        return false;
    }
    const StateRecordHeader end{.tag = TagEnd, .address = m_records, .checksum = m_chain};
    if (!WriteAll(&end, sizeof(end))) {
        return false;
    }
    header.magic = Magic;
    header.file_version = FileVersion;
    header.created_at = std::chrono::duration_cast<std::chrono::seconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
    header.checksum = HeaderChecksum(header);
    const auto failed = [this] {
        m_error = errno == ENOSPC ? StateFileError::NoSpace : StateFileError::Write;
        return false;
    };
    if (::pwrite(m_fd, &header, sizeof(header), 0) != ssize_t(sizeof(header))) {
        return failed();
    }
    if (accept && !accept(m_part)) {
        return false;
    }
    if (::fsync(m_fd) != 0) {
        return failed();
    }
    if (::rename(m_part.c_str(), m_path.c_str()) != 0) {
        m_error = StateFileError::Write;
        return false;
    }
    ::close(m_fd);
    m_fd = -1;
    if (const int dir = ::open(m_path.parent_path().c_str(), O_RDONLY | O_CLOEXEC); dir >= 0) {
        (void)::fsync(dir);
        ::close(dir);
    }
    return true;
}

StateFileReader::~StateFileReader() {
    if (m_fd >= 0) {
        ::close(m_fd);
    }
}

bool StateFileReader::ReadAt(u64 offset, void* data, size_t size) const {
    auto* p = static_cast<u8*>(data);
    while (size > 0) {
        const ssize_t n = ::pread(m_fd, p, size, static_cast<off_t>(offset));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        p += n;
        offset += static_cast<u64>(n);
        size -= static_cast<size_t>(n);
    }
    return true;
}

StateFileError StateFileReader::Open(const std::filesystem::path& path, u32 content_version,
                                     u64 layout, bool memory, u32 oldest_version) {
    if (const auto error = OpenHeader(path); error != StateFileError::None) {
        return error;
    }
    const u32 oldest = oldest_version != 0 ? oldest_version : content_version;
    if (m_header.content_version < oldest || m_header.content_version > content_version ||
        m_header.layout != layout) {
        return StateFileError::OtherVersion;
    }
    return CheckRecords(memory);
}

StateFileError StateFileReader::OpenHeader(const std::filesystem::path& path) {
    m_fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (m_fd < 0) {
        return StateFileError::Open;
    }
    struct stat st{};
    if (::fstat(m_fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        return StateFileError::Open;
    }
    m_size = static_cast<u64>(st.st_size);
    if (m_size < sizeof(StateFileHeader) || !ReadAt(0, &m_header, sizeof(m_header))) {
        return StateFileError::Damaged;
    }
    if (m_header.magic != Magic) {
        return StateFileError::NotAState;
    }
    if (m_header.file_version != FileVersion) {
        return StateFileError::OtherVersion;
    }
    if (m_header.checksum != HeaderChecksum(m_header)) {
        return StateFileError::Damaged;
    }
    return StateFileError::None;
}

StateFileError StateFileReader::CheckRecords(bool memory) {
    const u64 size = m_size;
    std::vector<u8> buffer;
    u64 offset = sizeof(StateFileHeader);
    u64 chain = 0;
    u64 records = 0;
    while (true) {
        StateRecordHeader r;
        if (size - offset < sizeof(r) || !ReadAt(offset, &r, sizeof(r))) {
            return StateFileError::Damaged;
        }
        offset += sizeof(r);
        if (r.tag == TagEnd) {
            if (r.address != records || r.checksum != chain || offset != size) {
                return StateFileError::Damaged;
            }
            return StateFileError::None;
        }
        const bool is_memory = r.tag == TagMemory;
        if (++records > MaxRecords || r.stored_size > size - offset ||
            r.raw_size > (is_memory ? MemoryPieceBytes : MaxSectionBytes) ||
            r.stored_size > StoredLimit(r.raw_size)) {
            return StateFileError::Damaged;
        }
        chain = Chain(chain, r);
        if (is_memory && !memory) {
            m_pieces.push_back({r.address, r.raw_size, r.stored_size, offset, r.checksum});
            offset += r.stored_size;
            continue;
        }
        buffer.resize(r.stored_size);
        if (!ReadAt(offset, buffer.data(), buffer.size()) || Hash(buffer) != r.checksum) {
            return StateFileError::Damaged;
        }
        if (is_memory) {
            m_pieces.push_back({r.address, r.raw_size, r.stored_size, offset, r.checksum});
        } else {
            std::vector<u8> raw(r.raw_size);
            if (m_sections.contains(r.tag) ||
                (r.raw_size != 0 &&
                 Common::Compression::DecompressDataZSTD(buffer, raw) != r.raw_size)) {
                return StateFileError::Damaged;
            }
            m_sections[r.tag] = std::move(raw);
        }
        offset += r.stored_size;
    }
}

bool StateFileReader::ReadPiece(const Piece& piece, std::vector<u8>& scratch,
                                std::span<u8> out) const {
    if (piece.stored_size == 0) {
        std::memset(out.data(), 0, out.size());
        return out.size() == piece.raw_size;
    }
    scratch.resize(piece.stored_size);
    return out.size() == piece.raw_size && ReadAt(piece.offset, scratch.data(), scratch.size()) &&
           Hash(scratch) == piece.checksum &&
           Common::Compression::DecompressDataZSTD(scratch, out) == piece.raw_size;
}

}
