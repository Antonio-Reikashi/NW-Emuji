// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace nwpack {

inline constexpr char kPackSuffix[] = ".psv.nwpk";
inline std::string pack_name(std::string_view title) { return std::string(title) + kPackSuffix; }
inline bool is_pack_name(std::string_view name) {
    const std::string_view suffix(kPackSuffix);
    return name.size() > suffix.size() && name.substr(name.size() - suffix.size()) == suffix;
}
inline constexpr uint32_t kHeaderSize = 128;
inline constexpr uint32_t kVersion = 1;
inline constexpr uint32_t kRawFrame = 0x80000000u;
inline constexpr uint8_t kKindFile = 1;
inline constexpr uint8_t kKindDir = 2;

struct Entry {
    std::string path;
    uint8_t kind = 0;
    uint64_t size = 0;
    uint64_t offset = 0;
    int64_t mtime = 0;
    bool is_dir() const { return kind == kKindDir; }
};

struct Stats {
    uint64_t reads = 0;
    uint64_t frame_hits = 0;
    uint64_t frame_misses = 0;
    uint64_t prefetched = 0;
    uint64_t bytes_read = 0;
    uint64_t max_read_us = 0;
    uint64_t max_decode_us = 0;
    uint64_t cache_bytes = 0;
};

uint32_t crc32(const void *data, size_t size, uint32_t crc = 0);
std::string fold_case(std::string_view path);

class Pack : public std::enable_shared_from_this<Pack> {
public:
    ~Pack();

    static std::shared_ptr<Pack> open(const std::filesystem::path &file, std::string *error = nullptr);

    const Entry *find(std::string_view rel) const;
    std::vector<std::string> children(std::string_view rel) const;
    const std::vector<Entry> &entries() const { return entries_; }

    int64_t read(const Entry &entry, uint64_t offset, void *dst, size_t size, bool sequential = false);
    int64_t read_stream(uint64_t offset, void *dst, size_t size, bool cache = true);

    uint64_t data_size() const { return data_size_; }
    uint32_t frame_size() const { return frame_size_; }
    uint64_t frame_count() const { return frame_offsets_.empty() ? 0 : frame_offsets_.size() - 1; }
    const uint8_t *content_sha256() const { return sha256_; }
    const std::filesystem::path &file() const { return file_; }
    Stats stats() const;

    static void set_cache_budget(size_t bytes);

private:
    Pack() = default;
    std::shared_ptr<const std::vector<uint8_t>> frame(uint64_t index, bool prefetch, bool cache = true);
    bool decode(uint64_t index, std::vector<uint8_t> &out);
    void prefetch_after(uint64_t index);
    void prefetch_loop();

    uint64_t id_ = 0;
    std::filesystem::path file_;
    int fd_ = -1;
    uint32_t frame_size_ = 0;
    uint64_t data_size_ = 0;
    uint8_t sha256_[32] = {};
    std::vector<uint64_t> frame_offsets_;
    std::vector<uint8_t> frame_raw_;
    std::vector<Entry> entries_;
    std::unordered_map<std::string, size_t> lookup_;
    std::unordered_map<std::string, std::vector<size_t>> dirs_;

    mutable std::mutex stats_mutex_;
    Stats stats_;

    std::mutex prefetch_mutex_;
    std::vector<uint64_t> prefetch_queue_;
    bool prefetch_running_ = false;
    std::atomic<bool> closing_{ false };
    std::atomic<int> prefetch_threads_{ 0 };
};

struct Resolved {
    std::shared_ptr<Pack> pack;
    std::string rel;
    const Entry *entry = nullptr;
};

Resolved resolve(const std::filesystem::path &vita_root, const std::filesystem::path &host_path);
bool title_is_packed(const std::filesystem::path &vita_root, std::string_view title);
void reset_mounts();
Stats mounted_stats();

bool read_whole(const std::filesystem::path &vita_root, const std::filesystem::path &host_path, std::vector<uint8_t> &out);

FILE *open_stream(std::shared_ptr<Pack> pack, const Entry &entry);

}
