// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <chrono>
#include <atomic>
#include <cstring>
#include <filesystem>
#include <list>
#include <mutex>
#include <random>
#include <span>
#include <string_view>
#include <unordered_map>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common/assert.h"
#include "common/digest.h"
#include "common/logging.h"
#include "common/swap.h"
#include "common/zstd_compression.h"
#include "core/file_sys/nup_archive.h"
#include "core/file_sys/nup_compressed.h"
#include "core/file_sys/vfs/vfs.h"
#include "core/file_sys/vfs/vfs_vector.h"

namespace FileSys::Nup {
namespace {

constexpr u64 SuperblockSize = 0x80;
constexpr u64 TocHeaderSize = 0x30;
constexpr u64 PackageRecordSize = 0x40;
constexpr u64 DirRecordSize = 0x18;
constexpr u64 FileRecordSize = 0x50;
constexpr u64 ExtentAlignment = 16;
constexpr u32 NoDirectory = 0xFFFFFFFF;
constexpr u8 PackageFlagStandaloneUpdate = 0x01;
constexpr u8 CodecStored = 0;
constexpr u8 CodecZstd = 1;
constexpr u64 MaxTocSize = 1ULL << 30;

using Sha256 = std::array<u8, 32>;

template <typename T>
T Get(std::span<const u8> data, u64 offset) {
    T value;
    std::memcpy(&value, data.data() + offset, sizeof(T));
    return value;
}

u16 Get16(std::span<const u8> d, u64 o) {
    return Get<u16_le>(d, o);
}
u32 Get32(std::span<const u8> d, u64 o) {
    return Get<u32_le>(d, o);
}
u64 Get64(std::span<const u8> d, u64 o) {
    return Get<u64_le>(d, o);
}

bool AllZero(std::span<const u8> d) {
    return std::all_of(d.begin(), d.end(), [](u8 b) { return b == 0; });
}

bool FitsWithin(u64 a, u64 b, u64 limit) {
    return a <= limit && b <= limit - a;
}

using Hasher = Common::Digest::Sha256Stream;

Sha256 HashOf(std::span<const u8> data) {
    return Common::Digest::Sha256(data);
}

std::string HexOf(std::span<const u8> data) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string out;
    out.reserve(data.size() * 2);
    for (u8 b : data) {
        out.push_back(digits[b >> 4]);
        out.push_back(digits[b & 15]);
    }
    return out;
}

class Source {
public:
    explicit Source(VirtualFile file_) : file{std::move(file_)}, size{file->GetSize()} {
        const auto path = file->GetFullPath();
        if (!path.empty()) {
            fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd >= 0) {
                struct stat st{};
                if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || u64(st.st_size) != size) {
                    ::close(fd);
                    fd = -1;
                }
            }
        }
    }
    ~Source() {
        if (fd >= 0) {
            ::close(fd);
        }
    }

    u64 Size() const {
        return size;
    }

    std::size_t Read(u8* out, std::size_t length, u64 offset) const {
        if (offset >= size) {
            return 0;
        }
        length = static_cast<std::size_t>(std::min<u64>(length, size - offset));
        if (fd < 0) {
            return file->Read(out, length, offset);
        }
        std::size_t done = 0;
        while (done < length) {
            const ssize_t n = ::pread(fd, out + done, length - done, off_t(offset + done));
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n <= 0) {
                break;
            }
            done += std::size_t(n);
        }
        return done;
    }

private:
    VirtualFile file;
    u64 size;
    int fd = -1;
};

struct DirRecord {
    u32 name_off, name_len, first_child, child_count;
};

struct FileRecord {
    u32 name_off, name_len;
    u64 size, extent_offset, extent_size;
    Sha256 sha256;
    u8 codec;
};

class MemoryCache {
public:
    struct Entry {
        std::mutex inflate_lock;
        std::shared_ptr<const std::vector<u8>> data;
        std::list<Entry*>::iterator lru_pos;
        bool in_lru = false;
    };

    std::shared_ptr<const std::vector<u8>> Lookup(Entry& entry) {
        std::scoped_lock lk{lock};
        if (entry.data) {
            lru.splice(lru.begin(), lru, entry.lru_pos);
        }
        return entry.data;
    }

    void Publish(Entry& entry, std::shared_ptr<const std::vector<u8>> data, u64 budget) {
        std::scoped_lock lk{lock};
        resident += data->size();
        entry.data = std::move(data);
        lru.push_front(&entry);
        entry.lru_pos = lru.begin();
        entry.in_lru = true;
        while (resident > budget && lru.size() > 1) {
            Entry* victim = lru.back();
            DropLocked(*victim);
        }
    }

    void Forget(Entry& entry) {
        std::scoped_lock lk{lock};
        DropLocked(entry);
    }

    u64 Resident() {
        std::scoped_lock lk{lock};
        return resident;
    }

    void DropAll() {
        std::scoped_lock lk{lock};
        while (!lru.empty()) {
            DropLocked(*lru.back());
        }
    }

private:
    void DropLocked(Entry& entry) {
        if (!entry.in_lru) {
            return;
        }
        resident -= entry.data->size();
        entry.data.reset();
        lru.erase(entry.lru_pos);
        entry.in_lru = false;
    }

    std::mutex lock;
    std::list<Entry*> lru;
    u64 resident = 0;
};

MemoryCache& Cache() {
    static MemoryCache cache;
    return cache;
}

std::mutex options_lock;
Options options_value;

}

void SetOptions(const Options& options) {
    std::scoped_lock lk{options_lock};
    options_value = options;
}

Options GetOptions() {
    std::scoped_lock lk{options_lock};
    return options_value;
}

u64 ResidentBytes() {
    return Cache().Resident();
}

void TrimMemory() {
    Cache().DropAll();
}

struct Archive::Impl {
    std::unique_ptr<Source> source;
    std::string container_name;
    u64 blob_offset{};
    u64 dir_count{};
    std::vector<u8> toc;
    u64 string_pool_off{}, string_pool_size{};
    std::vector<DirRecord> dirs;
    std::vector<FileRecord> files;
    std::vector<u32> children;
    std::vector<Package> packages;
    std::array<u8, 16> uuid{};
    u64 total_size{};
    std::mutex entries_lock;
    std::unordered_map<u32, std::unique_ptr<MemoryCache::Entry>> entries;

    ~Impl() {
        for (auto& [index, entry] : entries) {
            Cache().Forget(*entry);
        }
    }

    std::string_view Name(u32 off, u32 len) const {
        return {reinterpret_cast<const char*>(toc.data() + string_pool_off + off), len};
    }

    bool IsDirNode(u32 node) const {
        return node < dir_count;
    }

    MemoryCache::Entry& EntryFor(u32 file_index) {
        std::scoped_lock lk{entries_lock};
        auto& slot = entries[file_index];
        if (!slot) {
            slot = std::make_unique<MemoryCache::Entry>();
        }
        return *slot;
    }

    bool StreamExtent(const FileRecord& f, const std::function<bool(std::span<const u8>)>& sink) const {
        std::vector<u8> buffer(std::min<u64>(f.extent_size, 1ULL << 20));
        u64 done = 0;
        while (done < f.extent_size) {
            const auto want = std::size_t(std::min<u64>(buffer.size(), f.extent_size - done));
            if (source->Read(buffer.data(), want, f.extent_offset + done) != want) {
                return false;
            }
            if (!sink(std::span<const u8>{buffer.data(), want})) {
                return false;
            }
            done += want;
        }
        return true;
    }

    bool Inflate(const FileRecord& f, const std::function<bool(std::span<const u8>)>& sink) const {
        Hasher hasher;
        u64 consumed = 0;
        u64 written = 0;
        const auto produced = Common::Compression::DecompressStreamZSTD(
            [&](std::span<u8> out) -> std::size_t {
                const auto want = std::size_t(std::min<u64>(out.size(), f.extent_size - consumed));
                if (want == 0) {
                    return 0;
                }
                const auto got = source->Read(out.data(), want, f.extent_offset + consumed);
                consumed += got;
                return got;
            },
            [&](std::span<const u8> piece) {
                written += piece.size();
                if (written > f.size) {
                    return false;
                }
                hasher.Update(piece);
                return sink(piece);
            });
        return produced && *produced == f.size && consumed == f.extent_size &&
               hasher.Finish() == f.sha256;
    }

    std::shared_ptr<const std::vector<u8>> InflateToMemory(u32 index) {
        const auto& f = files[index];
        auto& entry = EntryFor(index);
        if (auto data = Cache().Lookup(entry)) {
            return data;
        }
        std::scoped_lock lk{entry.inflate_lock};
        if (auto data = Cache().Lookup(entry)) {
            return data;
        }
        auto data = std::make_shared<std::vector<u8>>();
        data->reserve(f.size);
        if (!Inflate(f, [&](std::span<const u8> piece) {
                data->insert(data->end(), piece.begin(), piece.end());
                return true;
            })) {
            LOG_ERROR(Service_FS, "{}: file {} failed its size or hash check", container_name,
                      Name(f.name_off, f.name_len));
            return nullptr;
        }
        Cache().Publish(entry, data, GetOptions().memory_budget);
        return data;
    }

    bool GoesToCache(u32 index) const {
        const auto& f = files[index];
        return f.codec == CodecZstd && f.size > GetOptions().memory_file_limit;
    }

    std::string CachePath(u32 index) const {
        return (std::filesystem::path{GetOptions().cache_directory} / (HexOf(files[index].sha256) + ".bin"))
            .string();
    }

    bool InCache(u32 index) const {
        std::error_code ec;
        const auto path = CachePath(index);
        return std::filesystem::is_regular_file(path, ec) &&
               std::filesystem::file_size(path, ec) == files[index].size;
    }

    std::optional<std::string> InflateToCache(u32 index,
                                              const std::function<bool(u64)>& on_bytes = {}) {
        const auto& f = files[index];
        const auto dir = GetOptions().cache_directory;
        if (dir.empty()) {
            return std::nullopt;
        }
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        const auto final_path = CachePath(index);
        auto& entry = EntryFor(index);
        std::scoped_lock lk{entry.inflate_lock};
        if (std::filesystem::is_regular_file(final_path, ec) &&
            std::filesystem::file_size(final_path, ec) == f.size) {
            return final_path;
        }
        const auto part_prefix = HexOf(f.sha256) + ".bin.part";
        for (const auto& item : std::filesystem::directory_iterator{dir, ec}) {
            if (item.path().filename().string().starts_with(part_prefix)) {
                std::filesystem::remove(item.path(), ec);
            }
        }
        std::random_device rd;
        const auto part_path = final_path + ".part" + std::to_string(rd());
        const int out = ::open(part_path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (out < 0) {
            LOG_ERROR(Service_FS, "cannot create {}", part_path);
            return std::nullopt;
        }
        LOG_INFO(Service_FS, "{}: inflating {} ({} MiB) into the cache", container_name,
                 Name(f.name_off, f.name_len), f.size >> 20);
        Common::Log::Stop();
        const auto inflate_start = std::chrono::steady_clock::now();
        u64 written = 0;
        const bool ok = Inflate(f, [&](std::span<const u8> piece) {
            written += piece.size();
            if (on_bytes && !on_bytes(written)) {
                return false;
            }
            std::size_t done = 0;
            while (done < piece.size()) {
                const ssize_t n = ::write(out, piece.data() + done, piece.size() - done);
                if (n < 0 && errno == EINTR) {
                    continue;
                }
                if (n <= 0) {
                    return false;
                }
                done += std::size_t(n);
            }
            return true;
        });
        ::close(out);
        if (!ok) {
            std::filesystem::remove(part_path, ec);
            LOG_ERROR(Service_FS, "{}: file {} failed its size or hash check", container_name,
                      Name(f.name_off, f.name_len));
            return std::nullopt;
        }
        std::filesystem::rename(part_path, final_path, ec);
        if (ec) {
            std::filesystem::remove(part_path, ec);
            return std::nullopt;
        }
        LOG_INFO(Service_FS, "{}: {} inflated in {} ms", container_name, Name(f.name_off, f.name_len),
                 std::chrono::duration_cast<std::chrono::milliseconds>(
                     std::chrono::steady_clock::now() - inflate_start)
                     .count());
        return final_path;
    }
};

namespace {

class StoredFile final : public VfsFile {
public:
    StoredFile(std::shared_ptr<Archive::Impl> impl_, u32 index_, std::string name_)
        : impl{std::move(impl_)}, index{index_}, name{std::move(name_)} {}

    std::string GetName() const override {
        return name;
    }
    std::size_t GetSize() const override {
        return impl->files[index].size;
    }
    bool Resize(std::size_t) override {
        return false;
    }
    VirtualDir GetContainingDirectory() const override {
        return nullptr;
    }
    bool IsWritable() const override {
        return false;
    }
    bool IsReadable() const override {
        return true;
    }
    std::size_t Read(u8* data, std::size_t length, std::size_t offset) const override {
        const auto& f = impl->files[index];
        if (offset >= f.size) {
            return 0;
        }
        length = std::size_t(std::min<u64>(length, f.size - offset));
        return impl->source->Read(data, length, f.extent_offset + offset);
    }
    std::size_t Write(const u8*, std::size_t, std::size_t) override {
        return 0;
    }
    bool Rename(std::string_view) override {
        return false;
    }

private:
    std::shared_ptr<Archive::Impl> impl;
    u32 index;
    std::string name;
};

class PackedFile final : public VfsFile {
public:
    PackedFile(std::shared_ptr<Archive::Impl> impl_, u32 index_, std::string name_)
        : impl{std::move(impl_)}, index{index_}, name{std::move(name_)} {}
    ~PackedFile() override {
        if (cache_fd >= 0) {
            ::close(cache_fd);
        }
    }

    std::string GetName() const override {
        return name;
    }
    std::size_t GetSize() const override {
        return impl->files[index].size;
    }
    bool Resize(std::size_t) override {
        return false;
    }
    VirtualDir GetContainingDirectory() const override {
        return nullptr;
    }
    bool IsWritable() const override {
        return false;
    }
    bool IsReadable() const override {
        return true;
    }
    std::size_t Read(u8* data, std::size_t length, std::size_t offset) const override {
        const auto& f = impl->files[index];
        if (offset >= f.size || length == 0) {
            return 0;
        }
        length = std::size_t(std::min<u64>(length, f.size - offset));
        if (f.size > GetOptions().memory_file_limit) {
            if (const int fd = CacheFd(); fd >= 0) {
                std::size_t done = 0;
                while (done < length) {
                    const ssize_t n = ::pread(fd, data + done, length - done, off_t(offset + done));
                    if (n < 0 && errno == EINTR) {
                        continue;
                    }
                    if (n <= 0) {
                        break;
                    }
                    done += std::size_t(n);
                }
                return done;
            }
        }
        const auto bytes = impl->InflateToMemory(index);
        if (!bytes) {
            return 0;
        }
        std::memcpy(data, bytes->data() + offset, length);
        return length;
    }
    std::size_t Write(const u8*, std::size_t, std::size_t) override {
        return 0;
    }
    bool Rename(std::string_view) override {
        return false;
    }

private:
    int CacheFd() const {
        std::scoped_lock lk{fd_lock};
        if (cache_fd >= 0 || cache_failed) {
            return cache_fd;
        }
        if (const auto path = impl->InflateToCache(index)) {
            cache_fd = ::open(path->c_str(), O_RDONLY | O_CLOEXEC);
        }
        cache_failed = cache_fd < 0;
        return cache_fd;
    }

    std::shared_ptr<Archive::Impl> impl;
    u32 index;
    std::string name;
    mutable std::mutex fd_lock;
    mutable int cache_fd = -1;
    mutable bool cache_failed = false;
};

VirtualFile MakeFile(const std::shared_ptr<Archive::Impl>& impl, u32 index) {
    const auto& f = impl->files[index];
    std::string name{impl->Name(f.name_off, f.name_len)};
    if (f.codec == CodecZstd) {
        return std::make_shared<PackedFile>(impl, index, std::move(name));
    }
    return std::make_shared<StoredFile>(impl, index, std::move(name));
}

VirtualDir Overlay(const std::shared_ptr<Archive::Impl>& impl, const std::vector<u32>& layers,
                   std::string name) {
    struct Slot {
        std::optional<u32> file;
        std::vector<u32> dirs;
    };
    std::map<std::string, Slot, std::less<>> entries;
    for (const u32 dir : layers) {
        const auto& d = impl->dirs[dir];
        for (u32 i = 0; i < d.child_count; ++i) {
            const u32 node = impl->children[d.first_child + i];
            if (impl->IsDirNode(node)) {
                const auto& c = impl->dirs[node];
                auto& slot = entries[std::string{impl->Name(c.name_off, c.name_len)}];
                slot.file.reset();
                slot.dirs.push_back(node);
            } else {
                const u32 fi = node - u32(impl->dir_count);
                const auto& c = impl->files[fi];
                auto& slot = entries[std::string{impl->Name(c.name_off, c.name_len)}];
                slot.dirs.clear();
                slot.file = fi;
            }
        }
    }
    std::vector<VirtualFile> files;
    std::vector<VirtualDir> subdirs;
    for (auto& [entry_name, slot] : entries) {
        if (slot.file) {
            files.push_back(MakeFile(impl, *slot.file));
        } else {
            subdirs.push_back(Overlay(impl, slot.dirs, entry_name));
        }
    }
    return std::make_shared<VectorVfsDirectory>(std::move(files), std::move(subdirs),
                                                std::move(name));
}

std::optional<u32> ChildDir(const Archive::Impl& impl, u32 dir, std::string_view name) {
    const auto& d = impl.dirs[dir];
    for (u32 i = 0; i < d.child_count; ++i) {
        const u32 node = impl.children[d.first_child + i];
        if (impl.IsDirNode(node)) {
            const auto& c = impl.dirs[node];
            if (impl.Name(c.name_off, c.name_len) == name) {
                return node;
            }
        }
    }
    return std::nullopt;
}

class Validator {
public:
    explicit Validator(std::string* error_) : error{error_} {}

    bool Fail(std::string message) {
        if (error) {
            *error = std::move(message);
        }
        return false;
    }

    bool ParseLocalized(std::span<const u8> payload,
                        std::map<std::string, std::vector<u8>>& out) {
        u64 pos = 0;
        while (pos < payload.size()) {
            const u8 lang_len = payload[pos];
            pos += 1;
            if (lang_len == 0) {
                return Fail("localized record with an empty language tag");
            }
            if (!FitsWithin(pos, u64(lang_len) + 4, payload.size())) {
                return Fail("localized record overruns its metadata record");
            }
            std::string lang{reinterpret_cast<const char*>(payload.data() + pos), lang_len};
            std::transform(lang.begin(), lang.end(), lang.begin(),
                           [](char c) { return char(std::tolower(static_cast<unsigned char>(c))); });
            pos += lang_len;
            const u32 data_len = Get32(payload, pos);
            pos += 4;
            if (!FitsWithin(pos, data_len, payload.size())) {
                return Fail("localized record overruns its metadata record");
            }
            if (!out.emplace(lang, std::vector<u8>(payload.begin() + pos,
                                                   payload.begin() + pos + data_len))
                     .second) {
                return Fail("duplicate language tag " + lang);
            }
            pos += data_len;
        }
        return true;
    }

    bool ParseMeta(std::span<const u8> block, Package& package) {
        bool shifted = false;
        for (u64 pos = 0; pos + 8 <= block.size();) {
            const u32 size = Get32(block, pos + 4);
            if (Get16(block, pos) == 0) {
                shifted = true;
                break;
            }
            if (!FitsWithin(pos + 8, size, block.size())) {
                break;
            }
            pos += 8 + u64(size);
        }
        if (shifted) {
            LOG_WARNING(Service_FS, "metadata block uses types numbered from 0");
        }
        u64 pos = 0;
        while (pos + 8 <= block.size()) {
            u16 type = Get16(block, pos);
            if (shifted && type < u16(MetaType::LocalizedIcons)) {
                ++type;
            }
            const u16 reserved = Get16(block, pos + 2);
            const u32 size = Get32(block, pos + 4);
            if (reserved != 0) {
                return Fail("metadata record with a non-zero reserved field");
            }
            pos += 8;
            if (!FitsWithin(pos, size, block.size())) {
                break;
            }
            std::span<const u8> payload = block.subspan(pos, size);
            if (type == u16(MetaType::LocalizedTitles) &&
                !ParseLocalized(payload, package.localized_titles)) {
                return false;
            }
            if (type == u16(MetaType::LocalizedIcons) &&
                !ParseLocalized(payload, package.localized_icons)) {
                return false;
            }
            if (type == u16(MetaType::BuildId) && size != 32) {
                return Fail("build ID record is not 32 bytes");
            }
            package.meta.try_emplace(type, payload.begin(), payload.end());
            pos += size;
        }
        return true;
    }

private:
    std::string* error;
};

}

Archive::Archive(std::unique_ptr<Impl> impl_) : impl{std::move(impl_)} {}
Archive::~Archive() = default;

bool Archive::HasSignature(const VirtualFile& file) {
    if (HasCompressedSignature(file)) {
        return true;
    }
    std::array<u8, 4> magic{};
    return file && file->GetSize() >= SuperblockSize &&
           file->Read(magic.data(), magic.size(), 0) == magic.size() && magic[0] == 'N' &&
           magic[1] == 'U' && magic[2] == 'P' && (magic[3] == 1 || magic[3] == 2);
}

std::shared_ptr<Archive> Archive::Open(VirtualFile file, std::string* error) {
    Validator v{error};
    if (!file) {
        v.Fail("no file");
        return nullptr;
    }
    if (HasCompressedSignature(file)) {
        std::string reason;
        file = OpenCompressed(std::move(file), &reason);
        if (!file) {
            v.Fail(std::move(reason));
            return nullptr;
        }
    }
    auto impl = std::make_unique<Impl>();
    impl->container_name = file->GetName();
    impl->source = std::make_unique<Source>(file);
    const u64 actual_size = impl->source->Size();

    std::array<u8, SuperblockSize> sb{};
    if (actual_size < SuperblockSize || impl->source->Read(sb.data(), sb.size(), 0) != sb.size()) {
        v.Fail("file too short for a superblock");
        return nullptr;
    }
    const std::span<const u8> s{sb};
    if (!(sb[0] == 'N' && sb[1] == 'U' && sb[2] == 'P' && (sb[3] == 1 || sb[3] == 2))) {
        v.Fail("not a format version 1 or 2 container");
        return nullptr;
    }
    const u8 format_version = sb[3];
    const u16 header_size = Get16(s, 0x04);
    const u16 header_version = Get16(s, 0x06);
    const u64 toc_offset = Get64(s, 0x08);
    const u64 toc_size = Get64(s, 0x10);
    Sha256 toc_sha{};
    std::memcpy(toc_sha.data(), sb.data() + 0x18, toc_sha.size());
    const u64 blob_offset = Get64(s, 0x38);
    const u64 file_size = Get64(s, 0x40);
    const u32 package_count = Get32(s, 0x48);
    const u32 flags = Get32(s, 0x4C);
    std::memcpy(impl->uuid.data(), sb.data() + 0x50, impl->uuid.size());

    if (header_size < SuperblockSize || header_version < 1) {
        v.Fail("bad superblock size or version");
        return nullptr;
    }
    if (header_version == 1 && !AllZero(s.subspan(0x60, 0x20))) {
        v.Fail("superblock reserved bytes are not zero");
        return nullptr;
    }
    if (flags != 0) {
        v.Fail("unknown superblock flags");
        return nullptr;
    }
    if (file_size != actual_size) {
        v.Fail("recorded file size does not match the file");
        return nullptr;
    }
    if (toc_offset != header_size || toc_size < TocHeaderSize || toc_size > MaxTocSize ||
        !FitsWithin(toc_offset, toc_size, file_size)) {
        v.Fail("table of contents out of range");
        return nullptr;
    }
    if (blob_offset % ExtentAlignment != 0 || blob_offset < toc_offset + toc_size ||
        blob_offset > file_size) {
        v.Fail("blob region out of range or misaligned");
        return nullptr;
    }
    if (package_count < 1) {
        v.Fail("no packages");
        return nullptr;
    }

    impl->toc.resize(toc_size);
    if (impl->source->Read(impl->toc.data(), toc_size, toc_offset) != toc_size) {
        v.Fail("cannot read the table of contents");
        return nullptr;
    }
    if (HashOf(impl->toc) != toc_sha) {
        v.Fail("table of contents hash mismatch");
        return nullptr;
    }
    const std::span<const u8> t{impl->toc};
    if (!(t[0] == 'T' && t[1] == 'O' && t[2] == 'C' && t[3] == 1)) {
        v.Fail("bad table of contents signature");
        return nullptr;
    }
    if (Get32(t, 0x04) != package_count) {
        v.Fail("package count differs between superblock and table of contents");
        return nullptr;
    }
    const u64 dir_count = Get64(t, 0x08);
    const u64 file_count = Get64(t, 0x10);
    impl->string_pool_off = Get64(t, 0x18);
    impl->string_pool_size = Get64(t, 0x20);
    if (Get64(t, 0x28) != 0) {
        v.Fail("table of contents reserved field is not zero");
        return nullptr;
    }
    if (dir_count == 0 || dir_count > toc_size / DirRecordSize ||
        file_count > toc_size / FileRecordSize || dir_count + file_count > 0xFFFFFFFFULL) {
        v.Fail("record counts out of range");
        return nullptr;
    }
    const u64 packages_off = TocHeaderSize;
    const u64 dirs_off = packages_off + u64(package_count) * PackageRecordSize;
    const u64 files_off = dirs_off + dir_count * DirRecordSize;
    const u64 children_off = files_off + file_count * FileRecordSize;
    if (children_off > toc_size) {
        v.Fail("records overrun the table of contents");
        return nullptr;
    }
    if (!FitsWithin(impl->string_pool_off, impl->string_pool_size, toc_size)) {
        v.Fail("string pool out of range");
        return nullptr;
    }
    impl->dir_count = dir_count;
    const u64 node_count = dir_count + file_count;

    auto name_ok = [&](u32 off, u32 len, bool allow_empty) {
        if (!FitsWithin(off, len, impl->string_pool_size)) {
            return false;
        }
        const auto name = impl->Name(off, len);
        if (name.empty()) {
            return allow_empty;
        }
        return name != "." && name != ".." && name.find('/') == std::string_view::npos &&
               name.find('\0') == std::string_view::npos;
    };

    u64 child_slots = 0;
    impl->dirs.resize(dir_count);
    for (u64 i = 0; i < dir_count; ++i) {
        const u64 o = dirs_off + i * DirRecordSize;
        auto& d = impl->dirs[i];
        d = {Get32(t, o), Get32(t, o + 4), Get32(t, o + 8), Get32(t, o + 12)};
        if (Get64(t, o + 16) != 0) {
            v.Fail("directory reserved field is not zero");
            return nullptr;
        }
        if (!name_ok(d.name_off, d.name_len, true)) {
            v.Fail("bad directory name");
            return nullptr;
        }
        child_slots += d.child_count;
    }
    if (child_slots > (toc_size - children_off) / 4) {
        v.Fail("children array overruns the table of contents");
        return nullptr;
    }
    const u64 children_end = children_off + child_slots * 4;
    if (impl->string_pool_size != 0 && impl->string_pool_off < children_end &&
        impl->string_pool_off + impl->string_pool_size > packages_off) {
        v.Fail("string pool overlaps the records");
        return nullptr;
    }
    impl->children.resize(child_slots);
    for (u64 i = 0; i < child_slots; ++i) {
        impl->children[i] = Get32(t, children_off + i * 4);
        if (impl->children[i] >= node_count) {
            v.Fail("child node out of range");
            return nullptr;
        }
    }

    struct Range {
        u64 begin, end;
        u32 file;
    };
    std::vector<Range> extents;
    impl->files.resize(file_count);
    for (u64 i = 0; i < file_count; ++i) {
        const u64 o = files_off + i * FileRecordSize;
        auto& f = impl->files[i];
        f.name_off = Get32(t, o);
        f.name_len = Get32(t, o + 4);
        f.size = Get64(t, o + 8);
        f.extent_offset = Get64(t, o + 0x10);
        f.extent_size = Get64(t, o + 0x18);
        std::memcpy(f.sha256.data(), impl->toc.data() + o + 0x20, 32);
        f.codec = t[o + 0x40];
        const u8 codec_flags = t[o + 0x41];
        if (!name_ok(f.name_off, f.name_len, false)) {
            v.Fail("bad file name");
            return nullptr;
        }
        if (f.codec != CodecStored && f.codec != CodecZstd) {
            v.Fail("unsupported file codec " + std::to_string(f.codec));
            return nullptr;
        }
        if (codec_flags != 0 || Get16(t, o + 0x42) != 0 || !AllZero(t.subspan(o + 0x44, 12))) {
            v.Fail("file record flags or reserved bytes are not zero");
            return nullptr;
        }
        if (f.size == 0) {
            if (f.extent_offset != 0 || f.extent_size != 0 || f.codec != CodecStored) {
                v.Fail("empty file with an extent");
                return nullptr;
            }
            if (f.sha256 != HashOf({})) {
                v.Fail("empty file with a wrong hash");
                return nullptr;
            }
            continue;
        }
        if (f.extent_size == 0 || f.extent_offset < blob_offset ||
            f.extent_offset % ExtentAlignment != 0 ||
            !FitsWithin(f.extent_offset, f.extent_size, file_size)) {
            v.Fail("file extent out of range or misaligned");
            return nullptr;
        }
        if (f.codec == CodecStored && f.extent_size != f.size) {
            v.Fail("stored file whose extent size differs from its size");
            return nullptr;
        }
        impl->total_size += f.size;
        extents.push_back({f.extent_offset, f.extent_offset + f.extent_size, u32(i)});
    }

    std::array<bool, MaxPrograms> has_base{};
    impl->packages.reserve(package_count);
    std::vector<Range> meta_ranges;
    Hasher uuid_hasher;
    for (u32 i = 0; i < package_count; ++i) {
        const u64 o = packages_off + u64(i) * PackageRecordSize;
        Package p;
        p.title_id = Get64(t, o);
        p.root_dir = Get32(t, o + 0x08);
        const u32 exefs = Get32(t, o + 0x0C);
        const u32 romfs = Get32(t, o + 0x10);
        p.version = Get32(t, o + 0x14);
        const u8 kind = t[o + 0x18];
        const u8 pflags = t[o + 0x19];
        const u64 meta_offset = Get64(t, o + 0x20);
        const u32 meta_size = Get32(t, o + 0x28);
        const u16 program_index = Get16(t, o + 0x1A);
        if (Get32(t, o + 0x1C) != 0 || !AllZero(t.subspan(o + 0x2C, 20)) ||
            (format_version == 1 && program_index != 0)) {
            v.Fail("package reserved bytes are not zero");
            return nullptr;
        }
        if (program_index >= MaxPrograms) {
            v.Fail("program index " + std::to_string(program_index) + " out of range");
            return nullptr;
        }
        p.program_index = u8(program_index);
        if (kind > u8(PackageKind::System)) {
            v.Fail("unknown package kind " + std::to_string(kind));
            return nullptr;
        }
        p.kind = PackageKind(kind);
        if ((pflags & ~PackageFlagStandaloneUpdate) != 0) {
            v.Fail("unknown package flags");
            return nullptr;
        }
        p.standalone_update = (pflags & PackageFlagStandaloneUpdate) != 0;
        if (p.standalone_update && p.kind != PackageKind::Update) {
            v.Fail("standalone flag on a package that is not an update");
            return nullptr;
        }
        if (p.root_dir >= dir_count || (exefs != NoDirectory && exefs >= dir_count) ||
            (romfs != NoDirectory && romfs >= dir_count)) {
            v.Fail("package directory out of range");
            return nullptr;
        }
        if (exefs != NoDirectory) {
            p.exefs_dir = exefs;
        }
        if (romfs != NoDirectory) {
            p.romfs_dir = romfs;
        }
        if (p.kind == PackageKind::Base) {
            if (has_base[p.program_index]) {
                v.Fail("more than one base package for program " +
                       std::to_string(p.program_index));
                return nullptr;
            }
            has_base[p.program_index] = true;
        }
        if ((meta_offset == 0) != (meta_size == 0)) {
            v.Fail("inconsistent metadata block");
            return nullptr;
        }
        if (meta_size != 0) {
            if (meta_offset < toc_offset + toc_size || !FitsWithin(meta_offset, meta_size, file_size)) {
                v.Fail("metadata block out of range");
                return nullptr;
            }
            std::vector<u8> block(meta_size);
            if (impl->source->Read(block.data(), meta_size, meta_offset) != meta_size ||
                !v.ParseMeta(block, p)) {
                if (error && error->empty()) {
                    *error = "cannot read a metadata block";
                }
                return nullptr;
            }
            meta_ranges.push_back({meta_offset, meta_offset + meta_size, 0});
        }
        std::array<u8, 13> id{};
        const u64_le tid{p.title_id};
        const u32_le ver{p.version};
        std::memcpy(id.data(), &tid, 8);
        std::memcpy(id.data() + 8, &ver, 4);
        id[12] = kind;
        uuid_hasher.Update(id);
        impl->packages.push_back(std::move(p));
    }
    for (const auto& p : impl->packages) {
        const bool program_has_base = has_base[p.program_index];
        if (p.kind == PackageKind::Update && p.standalone_update == program_has_base) {
            v.Fail(program_has_base ? "standalone update next to a base package"
                                    : "update without a base is not marked standalone");
            return nullptr;
        }
    }
    if (format_version == 1 && std::count(has_base.begin(), has_base.end(), true) > 1) {
        v.Fail("more than one base package");
        return nullptr;
    }
    const auto uuid_full = uuid_hasher.Finish();
    if (!std::equal(impl->uuid.begin(), impl->uuid.end(), uuid_full.begin())) {
        v.Fail("container UUID does not match its packages");
        return nullptr;
    }

    std::sort(extents.begin(), extents.end(),
              [](const Range& a, const Range& b) { return a.begin < b.begin; });
    for (std::size_t i = 1; i < extents.size(); ++i) {
        const auto& a = extents[i - 1];
        const auto& b = extents[i];
        if (b.begin >= a.end) {
            continue;
        }
        const auto& fa = impl->files[a.file];
        const auto& fb = impl->files[b.file];
        if (a.begin == b.begin && a.end == b.end && fa.sha256 == fb.sha256 &&
            fa.size == fb.size && fa.codec == fb.codec) {
            continue;
        }
        v.Fail("overlapping file extents");
        return nullptr;
    }
    for (const auto& m : meta_ranges) {
        const auto it = std::lower_bound(extents.begin(), extents.end(), m.end,
                                         [](const Range& r, u64 end) { return r.begin < end; });
        if (it != extents.begin() && std::prev(it)->end > m.begin) {
            v.Fail("metadata block overlaps file data");
            return nullptr;
        }
    }

    std::vector<u8> parents(node_count, 0);
    for (u64 d = 0; d < dir_count; ++d) {
        const auto& dir = impl->dirs[d];
        if (!FitsWithin(dir.first_child, dir.child_count, child_slots)) {
            v.Fail("directory children out of range");
            return nullptr;
        }
        std::string_view previous;
        for (u32 c = 0; c < dir.child_count; ++c) {
            const u32 node = impl->children[dir.first_child + c];
            if (++parents[node] > 1) {
                v.Fail("node listed in more than one directory");
                return nullptr;
            }
            const auto name =
                node < dir_count
                    ? impl->Name(impl->dirs[node].name_off, impl->dirs[node].name_len)
                    : impl->Name(impl->files[node - dir_count].name_off,
                                 impl->files[node - dir_count].name_len);
            if (c > 0 && !(previous < name)) {
                v.Fail("directory children are not sorted or not unique");
                return nullptr;
            }
            if (node < dir_count && name.empty()) {
                v.Fail("unnamed subdirectory");
                return nullptr;
            }
            previous = name;
        }
    }
    for (const auto& p : impl->packages) {
        if (parents[p.root_dir] != 0) {
            v.Fail("package root inside another directory");
            return nullptr;
        }
    }

    impl->blob_offset = blob_offset;
    return std::shared_ptr<Archive>(new Archive(std::move(impl)));
}

const std::vector<Package>& Archive::Packages() const {
    return impl->packages;
}

std::vector<u8> Archive::ProgramIndices() const {
    std::vector<u8> out;
    for (const auto& p : impl->packages) {
        if ((p.kind == PackageKind::Base || p.kind == PackageKind::Update) &&
            std::find(out.begin(), out.end(), p.program_index) == out.end()) {
            out.push_back(p.program_index);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

const Package* Archive::BasePackage(u8 program_index) const {
    for (const auto& p : impl->packages) {
        if (p.kind == PackageKind::Base && p.program_index == program_index) {
            return &p;
        }
    }
    return nullptr;
}

std::vector<const Package*> Archive::UpdatePackages(u8 program_index) const {
    std::vector<const Package*> out;
    for (const auto& p : impl->packages) {
        if (p.kind == PackageKind::Update && p.program_index == program_index) {
            out.push_back(&p);
        }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const Package* a, const Package* b) { return a->version < b->version; });
    return out;
}

std::vector<const Package*> Archive::AddOnPackages() const {
    std::vector<const Package*> out;
    for (const auto& p : impl->packages) {
        if (p.kind == PackageKind::AddOn) {
            out.push_back(&p);
        }
    }
    return out;
}

const Package* Archive::ProgramPackage(u8 program_index) const {
    if (const auto* base = BasePackage(program_index)) {
        return base;
    }
    const auto updates = UpdatePackages(program_index);
    return updates.empty() ? nullptr : updates.back();
}

namespace {
std::vector<const Package*> ProgramLayers(const Archive& archive, u8 program_index) {
    std::vector<const Package*> layers;
    if (const auto* base = archive.BasePackage(program_index)) {
        layers.push_back(base);
    }
    for (const auto* update : archive.UpdatePackages(program_index)) {
        layers.push_back(update);
    }
    return layers;
}
}

VirtualDir Archive::PackageDirectory(const Package& package, u32 dir_index) const {
    (void)package;
    if (dir_index >= impl->dirs.size()) {
        return nullptr;
    }
    std::shared_ptr<Impl> shared{shared_from_this(), impl.get()};
    const auto& d = impl->dirs[dir_index];
    return Overlay(shared, {dir_index}, std::string{impl->Name(d.name_off, d.name_len)});
}

VirtualDir Archive::ProgramExeFS(u8 program_index) const {
    const auto layers = ProgramLayers(*this, program_index);
    for (auto it = layers.rbegin(); it != layers.rend(); ++it) {
        if ((*it)->exefs_dir) {
            return PackageDirectory(**it, *(*it)->exefs_dir);
        }
    }
    return nullptr;
}

VirtualDir Archive::ProgramRomFS(u8 program_index) const {
    std::vector<u32> dirs;
    for (const auto* p : ProgramLayers(*this, program_index)) {
        if (p->romfs_dir) {
            dirs.push_back(*p->romfs_dir);
        }
    }
    if (dirs.empty()) {
        return nullptr;
    }
    std::shared_ptr<Impl> shared{shared_from_this(), impl.get()};
    return Overlay(shared, dirs, "romfs");
}

VirtualDir Archive::ProgramSideDirectory(std::string_view name, u8 program_index) const {
    std::vector<u32> dirs;
    for (const auto* p : ProgramLayers(*this, program_index)) {
        if (const auto child = ChildDir(*impl, p->root_dir, name)) {
            dirs.push_back(*child);
        }
    }
    if (dirs.empty()) {
        return nullptr;
    }
    std::shared_ptr<Impl> shared{shared_from_this(), impl.get()};
    return Overlay(shared, dirs, std::string{name});
}

const std::vector<u8>* Archive::ApplicationMeta(MetaType type) const {
    const Package* app = BasePackage();
    if (!app && !impl->packages.empty()) {
        app = &impl->packages.front();
    }
    if (!app) {
        return nullptr;
    }
    const auto it = app->meta.find(u16(type));
    return it == app->meta.end() ? nullptr : &it->second;
}

bool Archive::VerifyAll(const std::function<bool(u64, u64)>& progress, std::string* error) const {
    const u64 total = impl->total_size;
    u64 done = 0;
    for (const auto& f : impl->files) {
        if (f.size == 0) {
            continue;
        }
        bool ok;
        if (f.codec == CodecZstd) {
            ok = impl->Inflate(f, [](std::span<const u8>) { return true; });
        } else {
            Hasher h;
            ok = impl->StreamExtent(f, [&](std::span<const u8> piece) {
                h.Update(piece);
                return true;
            }) && h.Finish() == f.sha256;
        }
        if (!ok) {
            if (error) {
                *error = "file " + std::string{impl->Name(f.name_off, f.name_len)} +
                         " failed its hash check";
            }
            return false;
        }
        done += f.size;
        if (progress && !progress(done, total)) {
            if (error) {
                *error = "stopped";
            }
            return false;
        }
    }
    return true;
}

u64 Archive::FileCount() const {
    return impl->files.size();
}

u64 Archive::PendingCacheBytes() const {
    u64 total = 0;
    for (u32 index = 0; index < u32(impl->files.size()); ++index) {
        if (impl->GoesToCache(index) && !impl->InCache(index)) {
            total += impl->files[index].size;
        }
    }
    return total;
}

bool Archive::PrepareCache(const std::function<bool(u64, u64)>& progress, std::string* error) const {
    const u64 total = PendingCacheBytes();
    u64 before = 0;
    for (u32 index = 0; index < u32(impl->files.size()); ++index) {
        if (!impl->GoesToCache(index) || impl->InCache(index)) {
            continue;
        }
        bool stopped = false;
        const auto path = impl->InflateToCache(index, [&](u64 written) {
            if (progress && !progress(before + written, total)) {
                stopped = true;
                return false;
            }
            return true;
        });
        if (!path) {
            if (error) {
                *error = stopped ? "stopped" : "a game file could not be prepared";
            }
            return false;
        }
        before += impl->files[index].size;
    }
    return true;
}

u64 Archive::TotalContentSize() const {
    return impl->total_size;
}

const std::array<u8, 16>& Archive::Uuid() const {
    return impl->uuid;
}

}
