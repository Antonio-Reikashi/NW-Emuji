// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWPack.h"

#include <zstd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <list>
#include <thread>
#include <pthread.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#if defined(__ARM_FEATURE_CRC32)
#include <arm_acle.h>
#endif

namespace nwpack {

namespace {

uint16_t le16(const uint8_t *p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t *p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t le64(const uint8_t *p) { return uint64_t(le32(p)) | uint64_t(le32(p + 4)) << 32; }

bool pread_all(int fd, void *dst, size_t size, uint64_t offset) {
    auto *out = static_cast<uint8_t *>(dst);
    while (size > 0) {
        const ssize_t n = ::pread(fd, out, size, static_cast<off_t>(offset));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return false;
        out += n;
        size -= size_t(n);
        offset += uint64_t(n);
    }
    return true;
}

uint64_t now_us() {
    return uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

class FrameCache {
public:
    using Data = std::shared_ptr<const std::vector<uint8_t>>;

    Data get(uint64_t pack, uint64_t frame) {
        std::lock_guard lock(mutex_);
        const auto it = map_.find(Key{ pack, frame });
        if (it == map_.end())
            return nullptr;
        order_.splice(order_.begin(), order_, it->second);
        return it->second->data;
    }

    void put(uint64_t pack, uint64_t frame, Data data) {
        std::lock_guard lock(mutex_);
        const Key key{ pack, frame };
        if (map_.count(key))
            return;
        bytes_ += data->size();
        order_.push_front(Item{ key, std::move(data) });
        map_.emplace(key, order_.begin());
        while (bytes_ > budget_ && order_.size() > 1) {
            auto &last = order_.back();
            bytes_ -= last.data->size();
            map_.erase(last.key);
            order_.pop_back();
        }
    }

    void drop(uint64_t pack) {
        std::lock_guard lock(mutex_);
        for (auto it = order_.begin(); it != order_.end();) {
            if (it->key.pack == pack) {
                bytes_ -= it->data->size();
                map_.erase(it->key);
                it = order_.erase(it);
            } else {
                ++it;
            }
        }
    }

    void set_budget(size_t bytes) {
        std::lock_guard lock(mutex_);
        budget_ = std::max<size_t>(bytes, 4u << 20);
    }

    size_t bytes() {
        std::lock_guard lock(mutex_);
        return bytes_;
    }

private:
    struct Key {
        uint64_t pack, frame;
        bool operator==(const Key &o) const { return pack == o.pack && frame == o.frame; }
    };
    struct KeyHash {
        size_t operator()(const Key &k) const { return std::hash<uint64_t>()(k.pack * 0x9E3779B97F4A7C15ull ^ k.frame); }
    };
    struct Item {
        Key key;
        Data data;
    };
    std::mutex mutex_;
    std::list<Item> order_;
    std::unordered_map<Key, std::list<Item>::iterator, KeyHash> map_;
    size_t bytes_ = 0;
    size_t budget_ = 96u << 20;
};

FrameCache &cache() {
    static FrameCache instance;
    return instance;
}

std::atomic<uint64_t> next_pack_id{ 1 };

}

uint32_t crc32(const void *data, size_t size, uint32_t crc) {
    const auto *p = static_cast<const uint8_t *>(data);
    crc = ~crc;
#if defined(__ARM_FEATURE_CRC32)
    while (size >= 8) {
        uint64_t v;
        std::memcpy(&v, p, 8);
        crc = __crc32d(crc, v);
        p += 8;
        size -= 8;
    }
    while (size--)
        crc = __crc32b(crc, *p++);
#else
    static const auto table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[i] = c;
        }
        return t;
    }();
    while (size--)
        crc = table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
#endif
    return ~crc;
}

std::string fold_case(std::string_view path) {
    std::string out(path);
    for (auto &c : out) {
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
        else if (c == '\\')
            c = '/';
    }
    while (!out.empty() && out.back() == '/')
        out.pop_back();
    size_t start = 0;
    while (start < out.size() && (out[start] == '/' || (out[start] == '.' && (start + 1 == out.size() || out[start + 1] == '/'))))
        ++start;
    return out.substr(start);
}

Pack::~Pack() {
    closing_ = true;
    cache().drop(id_);
    if (fd_ >= 0)
        ::close(fd_);
}

void Pack::set_cache_budget(size_t bytes) {
    cache().set_budget(bytes);
}

std::shared_ptr<Pack> Pack::open(const std::filesystem::path &file, std::string *error) {
    const auto fail = [&](const char *why) -> std::shared_ptr<Pack> {
        if (error)
            *error = why;
        return nullptr;
    };
    std::shared_ptr<Pack> pack(new Pack());
    pack->id_ = next_pack_id++;
    pack->file_ = file;
    pack->fd_ = ::open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (pack->fd_ < 0)
        return fail("cannot open pack");
    struct stat st {};
    if (fstat(pack->fd_, &st) != 0)
        return fail("cannot stat pack");
    const uint64_t file_size = uint64_t(st.st_size);

    uint8_t h[kHeaderSize];
    if (file_size < kHeaderSize || !pread_all(pack->fd_, h, sizeof(h), 0))
        return fail("short header");
    if (std::memcmp(h, "NWPK", 4) != 0 || le16(h + 4) != kVersion || le16(h + 6) != kHeaderSize)
        return fail("not a pack");
    if (crc32(h, 124) != le32(h + 124))
        return fail("header checksum");
    pack->frame_size_ = le32(h + 8);
    pack->data_size_ = le64(h + 16);
    const uint64_t frames = le64(h + 24);
    const uint64_t table_offset = le64(h + 32);
    const uint64_t index_offset = le64(h + 40);
    const uint32_t index_csize = le32(h + 48);
    const uint32_t index_size = le32(h + 52);
    const uint32_t entry_count = le32(h + 56);
    const uint32_t index_crc = le32(h + 60);
    std::memcpy(pack->sha256_, h + 64, 32);
    const uint32_t table_crc = le32(h + 96);
    if (pack->frame_size_ < 4096 || pack->frame_size_ > (4u << 20))
        return fail("frame size");
    if (frames != (pack->data_size_ + pack->frame_size_ - 1) / pack->frame_size_)
        return fail("frame count");
    if (table_offset > file_size || frames * 4 > file_size - table_offset)
        return fail("frame table bounds");
    if (index_offset > file_size || index_csize > file_size - index_offset || index_size > (256u << 20))
        return fail("index bounds");

    std::vector<uint8_t> table(size_t(frames * 4));
    if (!table.empty() && !pread_all(pack->fd_, table.data(), table.size(), table_offset))
        return fail("frame table read");
    if (crc32(table.data(), table.size()) != table_crc)
        return fail("frame table checksum");
    pack->frame_offsets_.resize(size_t(frames + 1));
    pack->frame_raw_.resize(size_t(frames));
    uint64_t pos = kHeaderSize;
    for (uint64_t i = 0; i < frames; ++i) {
        const uint32_t v = le32(table.data() + i * 4);
        pack->frame_offsets_[i] = pos;
        pack->frame_raw_[i] = (v & kRawFrame) ? 1 : 0;
        pos += v & ~kRawFrame;
    }
    pack->frame_offsets_[frames] = pos;
    if (pos > table_offset)
        return fail("frame data bounds");

    std::vector<uint8_t> packed(index_csize), index(index_size);
    if (!pread_all(pack->fd_, packed.data(), packed.size(), index_offset))
        return fail("index read");
    if (ZSTD_decompress(index.data(), index.size(), packed.data(), packed.size()) != index.size())
        return fail("index decode");
    if (crc32(index.data(), index.size()) != index_crc)
        return fail("index checksum");

    pack->entries_.reserve(entry_count);
    size_t at = 0;
    for (uint32_t i = 0; i < entry_count; ++i) {
        if (index.size() - at < 32)
            return fail("index entry");
        const uint8_t *e = index.data() + at;
        Entry entry;
        entry.kind = e[0];
        const uint16_t len = le16(e + 2);
        entry.size = le64(e + 8);
        entry.offset = le64(e + 16);
        entry.mtime = int64_t(le64(e + 24));
        at += 32;
        if (index.size() - at < len)
            return fail("index path");
        entry.path.assign(reinterpret_cast<const char *>(index.data() + at), len);
        at += len;
        if (entry.kind != kKindFile && entry.kind != kKindDir)
            return fail("entry kind");
        if (entry.kind == kKindFile && (entry.offset > pack->data_size_ || entry.size > pack->data_size_ - entry.offset))
            return fail("entry bounds");
        pack->entries_.push_back(std::move(entry));
    }
    for (size_t i = 0; i < pack->entries_.size(); ++i) {
        const std::string key = fold_case(pack->entries_[i].path);
        pack->lookup_.emplace(key, i);
        const auto slash = key.rfind('/');
        pack->dirs_[slash == std::string::npos ? std::string() : key.substr(0, slash)].push_back(i);
    }
    return pack;
}

const Entry *Pack::find(std::string_view rel) const {
    static const Entry root{ "", kKindDir, 0, 0, 0 };
    const std::string key = fold_case(rel);
    if (key.empty())
        return &root;
    const auto it = lookup_.find(key);
    return it == lookup_.end() ? nullptr : &entries_[it->second];
}

std::vector<std::string> Pack::children(std::string_view rel) const {
    std::vector<std::string> names;
    const auto it = dirs_.find(fold_case(rel));
    if (it == dirs_.end())
        return names;
    for (const size_t i : it->second) {
        const auto &path = entries_[i].path;
        const auto slash = path.rfind('/');
        names.push_back(slash == std::string::npos ? path : path.substr(slash + 1));
    }
    return names;
}

bool Pack::decode(uint64_t index, std::vector<uint8_t> &out) {
    const uint64_t begin = frame_offsets_[index];
    const uint64_t stored = frame_offsets_[index + 1] - begin;
    const uint64_t want = std::min<uint64_t>(frame_size_, data_size_ - index * frame_size_);
    out.resize(size_t(want));
    if (frame_raw_[index]) {
        return stored == want && pread_all(fd_, out.data(), out.size(), begin);
    }
    thread_local std::vector<uint8_t> input;
    thread_local ZSTD_DCtx *dctx = ZSTD_createDCtx();
    input.resize(size_t(stored));
    if (!dctx || !pread_all(fd_, input.data(), input.size(), begin))
        return false;
    const size_t got = ZSTD_decompressDCtx(dctx, out.data(), out.size(), input.data(), input.size());
    return !ZSTD_isError(got) && got == want;
}

std::shared_ptr<const std::vector<uint8_t>> Pack::frame(uint64_t index, bool prefetch, bool keep) {
    const uint64_t id = id_;
    if (!keep) {
        auto data = std::make_shared<std::vector<uint8_t>>();
        return decode(index, *data) ? data : nullptr;
    }
    if (auto hit = cache().get(id, index)) {
        if (!prefetch) {
            std::lock_guard lock(stats_mutex_);
            ++stats_.frame_hits;
        }
        return hit;
    }
    auto data = std::make_shared<std::vector<uint8_t>>();
    const uint64_t start = now_us();
    if (!decode(index, *data))
        return nullptr;
    const uint64_t took = now_us() - start;
    {
        std::lock_guard lock(stats_mutex_);
        if (prefetch)
            ++stats_.prefetched;
        else
            ++stats_.frame_misses;
        stats_.max_decode_us = std::max(stats_.max_decode_us, took);
    }
    cache().put(id, index, data);
    return data;
}

void Pack::prefetch_after(uint64_t index) {
    constexpr uint64_t kAhead = 4;
    std::lock_guard lock(prefetch_mutex_);
    for (uint64_t i = index + 1; i <= index + kAhead && i < frame_count(); ++i) {
        if (std::find(prefetch_queue_.begin(), prefetch_queue_.end(), i) == prefetch_queue_.end())
            prefetch_queue_.push_back(i);
    }
    if (prefetch_running_ || prefetch_queue_.empty())
        return;
    prefetch_running_ = true;
    std::thread([self = shared_from_this()] { self->prefetch_loop(); }).detach();
}

void Pack::prefetch_loop() {
    pthread_setname_np("Pack prefetch");
    for (;;) {
        uint64_t next;
        {
            std::lock_guard lock(prefetch_mutex_);
            if (prefetch_queue_.empty() || closing_) {
                prefetch_running_ = false;
                return;
            }
            next = prefetch_queue_.front();
            prefetch_queue_.erase(prefetch_queue_.begin());
        }
        frame(next, true);
    }
}

int64_t Pack::read_stream(uint64_t offset, void *dst, size_t size, bool keep) {
    if (offset >= data_size_ || size == 0)
        return 0;
    size = size_t(std::min<uint64_t>(size, data_size_ - offset));
    auto *out = static_cast<uint8_t *>(dst);
    size_t done = 0;
    while (done < size) {
        const uint64_t at = offset + done;
        const uint64_t index = at / frame_size_;
        const auto data = frame(index, false, keep);
        if (!data)
            return -1;
        const size_t inner = size_t(at - index * frame_size_);
        const size_t n = std::min(size - done, data->size() - inner);
        std::memcpy(out + done, data->data() + inner, n);
        done += n;
    }
    return int64_t(done);
}

int64_t Pack::read(const Entry &entry, uint64_t offset, void *dst, size_t size, bool sequential) {
    if (entry.kind != kKindFile || offset >= entry.size)
        return 0;
    size = size_t(std::min<uint64_t>(size, entry.size - offset));
    const uint64_t start = now_us();
    const int64_t got = read_stream(entry.offset + offset, dst, size);
    const uint64_t took = now_us() - start;
    {
        std::lock_guard lock(stats_mutex_);
        ++stats_.reads;
        if (got > 0)
            stats_.bytes_read += uint64_t(got);
        stats_.max_read_us = std::max(stats_.max_read_us, took);
    }
    if (got > 0 && sequential) {
        const uint64_t end = entry.offset + offset + uint64_t(got);
        if (end < entry.offset + entry.size)
            prefetch_after((end - 1) / frame_size_);
    }
    return got;
}

Stats Pack::stats() const {
    std::lock_guard lock(stats_mutex_);
    Stats s = stats_;
    s.cache_bytes = cache().bytes();
    return s;
}

namespace {

struct MountTable {
    std::mutex mutex;
    std::unordered_map<std::string, std::shared_ptr<Pack>> packs;
    std::vector<std::shared_ptr<Pack>> retired;
};

MountTable &mounts() {
    static MountTable table;
    return table;
}

std::shared_ptr<Pack> pack_for_title_dir(const std::filesystem::path &dir) {
    auto &table = mounts();
    const std::string key = dir.string();
    std::lock_guard lock(table.mutex);
    const auto it = table.packs.find(key);
    if (it != table.packs.end())
        return it->second;
    std::shared_ptr<Pack> pack;
    std::error_code ec;
    const auto file = dir / pack_name(dir.filename().string());
    if (std::filesystem::is_regular_file(file, ec))
        pack = Pack::open(file);
    table.packs.emplace(key, pack);
    return pack;
}

bool split_title_path(const std::filesystem::path &vita_root, const std::filesystem::path &host_path,
    std::filesystem::path &title_dir, std::string &rest) {
    const auto rel = host_path.lexically_normal().lexically_relative(vita_root.lexically_normal());
    auto it = rel.begin();
    if (it == rel.end() || *it != "ux0")
        return false;
    if (++it == rel.end() || *it != "app")
        return false;
    if (++it == rel.end() || it->empty() || *it == "..")
        return false;
    title_dir = vita_root / "ux0" / "app" / *it;
    rest.clear();
    for (++it; it != rel.end(); ++it) {
        if (it->empty() || *it == ".")
            continue;
        if (*it == "..")
            return false;
        if (!rest.empty())
            rest += '/';
        rest += it->string();
    }
    return true;
}

}

Resolved resolve(const std::filesystem::path &vita_root, const std::filesystem::path &host_path) {
    Resolved out;
    std::filesystem::path title_dir;
    if (!split_title_path(vita_root, host_path, title_dir, out.rel))
        return out;
    out.pack = pack_for_title_dir(title_dir);
    if (out.pack)
        out.entry = out.pack->find(out.rel);
    return out;
}

bool title_is_packed(const std::filesystem::path &vita_root, std::string_view title) {
    return pack_for_title_dir(vita_root / "ux0" / "app" / std::string(title)) != nullptr;
}

void reset_mounts() {
    auto &table = mounts();
    std::lock_guard lock(table.mutex);
    table.packs.clear();
}

Stats mounted_stats() {
    auto &table = mounts();
    std::lock_guard lock(table.mutex);
    Stats total;
    for (const auto &[key, pack] : table.packs) {
        if (!pack)
            continue;
        const Stats s = pack->stats();
        total.reads += s.reads;
        total.frame_hits += s.frame_hits;
        total.frame_misses += s.frame_misses;
        total.prefetched += s.prefetched;
        total.bytes_read += s.bytes_read;
        total.max_read_us = std::max(total.max_read_us, s.max_read_us);
        total.max_decode_us = std::max(total.max_decode_us, s.max_decode_us);
        total.cache_bytes = s.cache_bytes;
    }
    return total;
}

bool read_whole(const std::filesystem::path &vita_root, const std::filesystem::path &host_path, std::vector<uint8_t> &out) {
    const Resolved r = resolve(vita_root, host_path);
    if (!r.entry || r.entry->is_dir())
        return false;
    out.resize(size_t(r.entry->size));
    return r.pack->read(*r.entry, 0, out.data(), out.size()) == int64_t(out.size());
}

namespace {

struct Stream {
    std::shared_ptr<Pack> pack;
    Entry entry;
    uint64_t pos = 0;
    uint64_t last_end = UINT64_MAX;
};

int stream_read(void *cookie, char *buf, int size) {
    auto *s = static_cast<Stream *>(cookie);
    if (size <= 0)
        return 0;
    const bool sequential = s->pos == s->last_end;
    const int64_t got = s->pack->read(s->entry, s->pos, buf, size_t(size), sequential);
    if (got < 0) {
        errno = EIO;
        return -1;
    }
    s->pos += uint64_t(got);
    s->last_end = s->pos;
    return int(got);
}

fpos_t stream_seek(void *cookie, fpos_t offset, int whence) {
    auto *s = static_cast<Stream *>(cookie);
    int64_t base = 0;
    if (whence == SEEK_CUR)
        base = int64_t(s->pos);
    else if (whence == SEEK_END)
        base = int64_t(s->entry.size);
    else if (whence != SEEK_SET) {
        errno = EINVAL;
        return -1;
    }
    const int64_t target = base + int64_t(offset);
    if (target < 0) {
        errno = EINVAL;
        return -1;
    }
    s->pos = uint64_t(target);
    return fpos_t(target);
}

int stream_write(void *, const char *, int) {
    errno = EROFS;
    return -1;
}

int stream_close(void *cookie) {
    delete static_cast<Stream *>(cookie);
    return 0;
}

}

FILE *open_stream(std::shared_ptr<Pack> pack, const Entry &entry) {
    if (!pack || entry.kind != kKindFile)
        return nullptr;
    auto *s = new Stream{ std::move(pack), entry };
    FILE *f = funopen(s, stream_read, stream_write, stream_seek, stream_close);
    if (!f) {
        delete s;
        return nullptr;
    }
    setvbuf(f, nullptr, _IONBF, 0);
    return f;
}

}
