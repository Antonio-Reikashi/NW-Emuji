// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWCompress.h"

#include "NWPack.h"

#include <CommonCrypto/CommonDigest.h>
#include <libchdr/chd.h>
#include <zstd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <functional>
#include <memory>
#include <pthread.h>
#include <string>
#include <sys/qos.h>
#include <sys/stat.h>
#include <thread>
#include <tuple>
#include <unistd.h>
#include <vector>

namespace {

void put16le(uint8_t *p, uint16_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
void put32le(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i)); }
void put64le(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; ++i) p[i] = uint8_t(v >> (8 * i)); }
void put16be(uint8_t *p, uint16_t v) { p[0] = uint8_t(v >> 8); p[1] = uint8_t(v); }
void put32be(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (24 - 8 * i)); }
void put64be(uint8_t *p, uint64_t v) { for (int i = 0; i < 8; ++i) p[i] = uint8_t(v >> (56 - 8 * i)); }
uint32_t get32le(const uint8_t *p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
uint64_t get64le(const uint8_t *p) { return uint64_t(get32le(p)) | uint64_t(get32le(p + 4)) << 32; }

int write_error(int err) { return (err == ENOSPC || err == EDQUOT) ? NWC_NO_SPACE : NWC_WRITE_FAILED; }

bool pread_all(int fd, void *dst, size_t size, uint64_t offset) {
    auto *out = static_cast<uint8_t *>(dst);
    while (size > 0) {
        const ssize_t n = ::pread(fd, out, size, off_t(offset));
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

class Output {
public:
    ~Output() {
        if (fd_ >= 0)
            ::close(fd_);
    }
    int open(const char *path) {
        fd_ = ::open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd_ < 0)
            return status_ = write_error(errno);
        buffer_.reserve(kBuffer);
        return NWC_OK;
    }
    int write(const void *data, size_t size) {
        if (status_ != NWC_OK)
            return status_;
        const auto *p = static_cast<const uint8_t *>(data);
        if (buffer_.size() + size > kBuffer && flush() != NWC_OK)
            return status_;
        if (size >= kBuffer)
            return write_raw(p, size);
        buffer_.insert(buffer_.end(), p, p + size);
        pos_ += size;
        return NWC_OK;
    }
    int write_at(uint64_t offset, const void *data, size_t size) {
        if (flush() != NWC_OK)
            return status_;
        const auto *p = static_cast<const uint8_t *>(data);
        while (size > 0) {
            const ssize_t n = ::pwrite(fd_, p, size, off_t(offset));
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                return status_ = write_error(n < 0 ? errno : ENOSPC);
            p += n;
            size -= size_t(n);
            offset += uint64_t(n);
        }
        return NWC_OK;
    }
    int finish() {
        if (flush() != NWC_OK)
            return status_;
        if (::fcntl(fd_, F_FULLFSYNC) != 0 && ::fsync(fd_) != 0)
            return status_ = write_error(errno);
        const int fd = fd_;
        fd_ = -1;
        if (::close(fd) != 0)
            return status_ = write_error(errno);
        return NWC_OK;
    }
    uint64_t position() const { return pos_; }
    int status() const { return status_; }

private:
    static constexpr size_t kBuffer = 4u << 20;
    int flush() {
        if (status_ != NWC_OK || buffer_.empty())
            return status_;
        const uint64_t start = pos_ - buffer_.size();
        std::vector<uint8_t> pending;
        pending.swap(buffer_);
        buffer_.reserve(kBuffer);
        pos_ = start;
        return write_raw(pending.data(), pending.size());
    }
    int write_raw(const uint8_t *p, size_t size) {
        while (size > 0) {
            const ssize_t n = ::write(fd_, p, size);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                return status_ = write_error(n < 0 ? errno : ENOSPC);
            p += n;
            size -= size_t(n);
            pos_ += uint64_t(n);
        }
        return NWC_OK;
    }
    int fd_ = -1;
    int status_ = NWC_OK;
    uint64_t pos_ = 0;
    std::vector<uint8_t> buffer_;
};

struct Unit {
    std::vector<uint8_t> in;
    size_t in_len = 0;
    std::vector<uint8_t> out;
    size_t out_len = 0;
};

struct Pipeline {
    int level = 3;
    int threads = 2;
    int qos = 0;
    bool checksum = false;
    size_t unit_size = 0;
    uint64_t units = 0;
    uint64_t total_bytes = 0;
    NWCProgress progress = nullptr;
    void *user = nullptr;
    std::function<int(uint64_t, Unit &)> fill;
    std::function<int(uint64_t, const Unit &)> store;
    std::function<size_t(ZSTD_CCtx *, const Unit &, uint8_t *, size_t)> pack;

    int run() {
        const size_t batch = size_t(std::max(1, threads)) * 8;
        std::vector<Unit> slots(batch);
        for (auto &slot : slots) {
            slot.in.resize(unit_size);
            slot.out.resize(ZSTD_compressBound(unit_size));
        }
        std::vector<ZSTD_CCtx *> contexts(size_t(std::max(1, threads)), nullptr);
        for (auto &context : contexts) {
            context = ZSTD_createCCtx();
            if (!context)
                return cleanup(contexts, NWC_NO_MEMORY);
            ZSTD_CCtx_setParameter(context, ZSTD_c_compressionLevel, level);
            ZSTD_CCtx_setParameter(context, ZSTD_c_checksumFlag, checksum ? 1 : 0);
            ZSTD_CCtx_setParameter(context, ZSTD_c_contentSizeFlag, 1);
        }
        uint64_t done_bytes = 0;
        for (uint64_t first = 0; first < units; first += batch) {
            const size_t count = size_t(std::min<uint64_t>(batch, units - first));
            for (size_t i = 0; i < count; ++i) {
                const int status = fill(first + i, slots[i]);
                if (status != NWC_OK)
                    return cleanup(contexts, status);
            }
            const auto work = [&](size_t worker) {
                if (qos)
                    pthread_set_qos_class_self_np(qos_class_t(qos), 0);
                for (size_t i = worker; i < count; i += contexts.size()) {
                    Unit &u = slots[i];
                    if (pack) {
                        u.out_len = pack(contexts[worker], u, u.out.data(), u.out.size());
                        continue;
                    }
                    const size_t n = ZSTD_compress2(contexts[worker], u.out.data(), u.out.size(), u.in.data(), u.in_len);
                    u.out_len = (ZSTD_isError(n) || n >= u.in_len) ? 0 : n;
                }
            };
            std::vector<std::thread> workers;
            for (size_t w = 1; w < contexts.size() && w < count; ++w)
                workers.emplace_back(work, w);
            work(0);
            for (auto &t : workers)
                t.join();
            for (size_t i = 0; i < count; ++i) {
                const int status = store(first + i, slots[i]);
                if (status != NWC_OK)
                    return cleanup(contexts, status);
                done_bytes += slots[i].in_len;
            }
            if (progress && !progress(user, std::min(done_bytes, total_bytes), total_bytes))
                return cleanup(contexts, NWC_CANCELED);
        }
        return cleanup(contexts, NWC_OK);
    }

    static int cleanup(std::vector<ZSTD_CCtx *> &contexts, int status) {
        for (auto *c : contexts)
            ZSTD_freeCCtx(c);
        contexts.clear();
        return status;
    }
};

void apply_options(Pipeline &p, const NWCOptions *options, int default_level) {
    p.level = (options && options->level) ? options->level : default_level;
    p.threads = (options && options->threads > 0) ? std::min(options->threads, 8) : 2;
    p.qos = options ? options->qosClass : 0;
    if (!p.qos)
        p.qos = int(qos_class_self());
}

class InputFile {
public:
    ~InputFile() {
        if (fd_ >= 0)
            ::close(fd_);
    }
    bool open(const char *path) {
        fd_ = ::open(path, O_RDONLY | O_CLOEXEC);
        if (fd_ < 0)
            return false;
        struct stat st {};
        if (fstat(fd_, &st) != 0 || !S_ISREG(st.st_mode))
            return false;
        size_ = uint64_t(st.st_size);
        return true;
    }
    bool read(uint64_t offset, void *dst, size_t size) const { return pread_all(fd_, dst, size, offset); }
    uint64_t size() const { return size_; }
    int fd() const { return fd_; }

private:
    int fd_ = -1;
    uint64_t size_ = 0;
};

constexpr uint32_t kDefaultHunkBytes = 32768;
constexpr uint32_t kUnitBytes = 2048;
constexpr uint32_t kChdHeaderBytes = 124;
constexpr uint8_t kChdTypeCodec0 = 0;
constexpr uint8_t kChdTypeNone = 4;

uint16_t chd_crc16(const uint8_t *data, size_t size) {
    static const auto table = [] {
        std::array<uint16_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint16_t c = uint16_t(i << 8);
            for (int k = 0; k < 8; ++k)
                c = (c & 0x8000) ? uint16_t((c << 1) ^ 0x1021) : uint16_t(c << 1);
            t[i] = c;
        }
        return t;
    }();
    uint16_t crc = 0xFFFF;
    while (size--)
        crc = uint16_t((crc << 8) ^ table[(crc >> 8) ^ *data++]);
    return crc;
}

class BitWriter {
public:
    void put(uint32_t value, int bits) {
        for (int i = bits - 1; i >= 0; --i) {
            acc_ = uint8_t((acc_ << 1) | ((value >> i) & 1));
            if (++count_ == 8) {
                bytes_.push_back(acc_);
                acc_ = 0;
                count_ = 0;
            }
        }
    }
    std::vector<uint8_t> finish() {
        if (count_)
            bytes_.push_back(uint8_t(acc_ << (8 - count_)));
        count_ = 0;
        acc_ = 0;
        return std::move(bytes_);
    }

private:
    std::vector<uint8_t> bytes_;
    uint8_t acc_ = 0;
    int count_ = 0;
};

struct ChdHunk {
    uint8_t type;
    uint32_t length;
    uint64_t offset;
    uint16_t crc;
};

std::vector<uint8_t> chd_map(const std::vector<ChdHunk> &hunks, uint64_t first_offset) {
    uint32_t max_length = 0;
    for (const auto &h : hunks)
        if (h.type == kChdTypeCodec0)
            max_length = std::max(max_length, h.length);
    int length_bits = 0;
    while (length_bits < 32 && (uint64_t(1) << length_bits) <= max_length)
        ++length_bits;

    BitWriter bits;
    for (int code = 0; code < 16; ++code)
        bits.put(4, 4);
    for (const auto &h : hunks)
        bits.put(h.type, 4);
    for (const auto &h : hunks) {
        if (h.type == kChdTypeCodec0)
            bits.put(h.length, length_bits);
        bits.put(h.crc, 16);
    }
    std::vector<uint8_t> stream = bits.finish();

    std::vector<uint8_t> raw(hunks.size() * 12);
    for (size_t i = 0; i < hunks.size(); ++i) {
        uint8_t *e = raw.data() + i * 12;
        e[0] = hunks[i].type;
        e[1] = uint8_t(hunks[i].length >> 16);
        e[2] = uint8_t(hunks[i].length >> 8);
        e[3] = uint8_t(hunks[i].length);
        for (int k = 0; k < 6; ++k)
            e[4 + k] = uint8_t(hunks[i].offset >> (40 - 8 * k));
        put16be(e + 10, hunks[i].crc);
    }
    std::vector<uint8_t> out(16);
    put32be(out.data(), uint32_t(stream.size()));
    for (int k = 0; k < 6; ++k)
        out[4 + k] = uint8_t(first_offset >> (40 - 8 * k));
    put16be(out.data() + 10, chd_crc16(raw.data(), raw.size()));
    out[12] = uint8_t(length_bits);
    out[13] = 0;
    out[14] = 0;
    out.insert(out.end(), stream.begin(), stream.end());
    return out;
}

constexpr uint32_t kZ3dsFrame = 256 * 1024;

std::vector<uint8_t> z3ds_metadata() {
    std::vector<std::pair<std::string, std::string>> items = {
        { "compressor", "NW-Emuji" },
        { "maxframesize", std::to_string(kZ3dsFrame) },
    };
    std::vector<uint8_t> out{ 1 };
    for (const auto &[name, value] : items) {
        out.push_back(1);
        out.push_back(uint8_t(name.size()));
        out.push_back(uint8_t(value.size()));
        out.push_back(uint8_t(value.size() >> 8));
        out.insert(out.end(), name.begin(), name.end());
        out.insert(out.end(), value.begin(), value.end());
    }
    out.insert(out.end(), 4, 0);
    out.resize((out.size() + 15) & ~size_t(15), 0);
    return out;
}

struct Z3dsLayout {
    uint64_t stream_offset = 0;
    uint64_t uncompressed = 0;
    std::vector<uint64_t> frame_offsets;
    std::vector<uint64_t> frame_starts;
};

bool z3ds_layout(int fd, uint64_t file_size, Z3dsLayout &layout) {
    uint8_t h[0x20];
    if (file_size < 0x20 || !pread_all(fd, h, sizeof(h), 0) || std::memcmp(h, "Z3DS", 4) != 0 || h[8] != 1)
        return false;
    const uint16_t header_size = uint16_t(h[10] | h[11] << 8);
    const uint32_t metadata_size = get32le(h + 12);
    const uint64_t compressed = get64le(h + 16);
    layout.uncompressed = get64le(h + 24);
    layout.stream_offset = uint64_t(header_size) + metadata_size;
    if (layout.stream_offset > file_size || compressed > file_size - layout.stream_offset)
        return false;
    const uint64_t end = layout.stream_offset + compressed;
    uint8_t footer[9];
    if (compressed < 9 || !pread_all(fd, footer, 9, end - 9) || get32le(footer + 5) != 0x8F92EAB1u)
        return false;
    const uint32_t frames = get32le(footer);
    const bool checksums = footer[4] & 0x80;
    const size_t entry = checksums ? 12 : 8;
    const uint64_t table_bytes = uint64_t(frames) * entry;
    if (compressed < table_bytes + 9 + 8)
        return false;
    std::vector<uint8_t> entries(static_cast<size_t>(table_bytes));
    if (!entries.empty() && !pread_all(fd, entries.data(), entries.size(), end - 9 - table_bytes))
        return false;
    layout.frame_offsets.assign(1, layout.stream_offset);
    layout.frame_starts.assign(1, 0);
    for (uint32_t i = 0; i < frames; ++i) {
        layout.frame_offsets.push_back(layout.frame_offsets.back() + get32le(entries.data() + i * entry));
        layout.frame_starts.push_back(layout.frame_starts.back() + get32le(entries.data() + i * entry + 4));
    }
    return layout.frame_starts.back() == layout.uncompressed && layout.frame_offsets.back() <= end - 9 - table_bytes - 8;
}

struct TreeItem {
    std::string rel;
    bool dir = false;
    uint64_t size = 0;
    int64_t mtime = 0;
};

int scan_tree(const std::string &root, const std::string &rel, std::vector<TreeItem> &out) {
    const std::string path = rel.empty() ? root : root + "/" + rel;
    DIR *dir = ::opendir(path.c_str());
    if (!dir)
        return NWC_READ_FAILED;
    std::vector<std::string> names;
    while (dirent *d = ::readdir(dir)) {
        const std::string name = d->d_name;
        if (name == "." || name == "..")
            continue;
        names.push_back(name);
    }
    ::closedir(dir);
    std::sort(names.begin(), names.end());
    for (const auto &name : names) {
        const std::string child_rel = rel.empty() ? name : rel + "/" + name;
        struct stat st {};
        if (::lstat((root + "/" + child_rel).c_str(), &st) != 0)
            return NWC_READ_FAILED;
        if (S_ISDIR(st.st_mode)) {
            out.push_back({ child_rel, true, 0, int64_t(st.st_mtime) });
            const int status = scan_tree(root, child_rel, out);
            if (status != NWC_OK)
                return status;
        } else if (S_ISREG(st.st_mode)) {
            out.push_back({ child_rel, false, uint64_t(st.st_size), int64_t(st.st_mtime) });
        } else {
            return NWC_UNSUPPORTED;
        }
    }
    return NWC_OK;
}

class TreeStream {
public:
    TreeStream(const std::string &root, const std::vector<TreeItem> &items)
        : root_(root), items_(items) {}
    ~TreeStream() { close_current(); }

    int read(uint8_t *dst, size_t size, size_t &got) {
        got = 0;
        while (got < size) {
            if (fd_ < 0) {
                while (next_ < items_.size() && (items_[next_].dir || items_[next_].size == 0))
                    ++next_;
                if (next_ >= items_.size())
                    return NWC_OK;
                current_ = next_++;
                fd_ = ::open((root_ + "/" + items_[current_].rel).c_str(), O_RDONLY | O_CLOEXEC);
                if (fd_ < 0)
                    return NWC_READ_FAILED;
                left_ = items_[current_].size;
            }
            const size_t want = size_t(std::min<uint64_t>(size - got, left_));
            const ssize_t n = ::read(fd_, dst + got, want);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                return NWC_READ_FAILED;
            got += size_t(n);
            left_ -= uint64_t(n);
            if (left_ == 0)
                close_current();
        }
        return NWC_OK;
    }

private:
    void close_current() {
        if (fd_ >= 0)
            ::close(fd_);
        fd_ = -1;
    }
    std::string root_;
    const std::vector<TreeItem> &items_;
    size_t next_ = 0;
    size_t current_ = 0;
    int fd_ = -1;
    uint64_t left_ = 0;
};

constexpr uint32_t kPackFrame = 128 * 1024;

}

extern "C" int NWCCompressCHD(const char *source, const char *destination, const NWCOptions *options,
                              NWCProgress progress, void *user, NWCResult *result) {
    InputFile in;
    if (!in.open(source))
        return NWC_READ_FAILED;
    if (in.size() == 0 || in.size() % kUnitBytes != 0)
        return NWC_UNSUPPORTED;
    const uint32_t kHunkBytes = (options && options->blockBytes) ? options->blockBytes : kDefaultHunkBytes;
    if (kHunkBytes % kUnitBytes != 0 || kHunkBytes > (1u << 20))
        return NWC_UNSUPPORTED;
    Output out;
    if (out.open(destination) != NWC_OK)
        return out.status();

    uint8_t header[kChdHeaderBytes] = {};
    if (out.write(header, sizeof(header)) != NWC_OK)
        return out.status();

    Pipeline p;
    apply_options(p, options, 9);
    p.unit_size = kHunkBytes;
    p.units = (in.size() + kHunkBytes - 1) / kHunkBytes;
    p.total_bytes = in.size();
    p.progress = progress;
    p.user = user;

    CC_SHA1_CTX sha1;
    CC_SHA1_Init(&sha1);
    std::vector<ChdHunk> hunks;
    hunks.reserve(size_t(p.units));

    p.fill = [&](uint64_t index, Unit &u) {
        const uint64_t offset = index * kHunkBytes;
        const size_t n = size_t(std::min<uint64_t>(kHunkBytes, in.size() - offset));
        if (!in.read(offset, u.in.data(), n))
            return int(NWC_READ_FAILED);
        CC_SHA1_Update(&sha1, u.in.data(), CC_LONG(n));
        std::memset(u.in.data() + n, 0, kHunkBytes - n);
        u.in_len = kHunkBytes;
        return int(NWC_OK);
    };
    p.store = [&](uint64_t, const Unit &u) {
        ChdHunk h{};
        h.offset = out.position();
        h.crc = chd_crc16(u.in.data(), kHunkBytes);
        if (u.out_len) {
            h.type = kChdTypeCodec0;
            h.length = uint32_t(u.out_len);
            out.write(u.out.data(), u.out_len);
        } else {
            h.type = kChdTypeNone;
            h.length = kHunkBytes;
            out.write(u.in.data(), kHunkBytes);
        }
        hunks.push_back(h);
        return out.status();
    };
    int status = p.run();
    if (status != NWC_OK)
        return status;

    const uint64_t map_offset = out.position();
    const std::vector<uint8_t> map = chd_map(hunks, kChdHeaderBytes);
    if (out.write(map.data(), map.size()) != NWC_OK)
        return out.status();

    uint8_t raw_sha1[20], overall[20];
    CC_SHA1_Final(raw_sha1, &sha1);
    CC_SHA1(raw_sha1, sizeof(raw_sha1), overall);

    std::memcpy(header, "MComprHD", 8);
    put32be(header + 8, kChdHeaderBytes);
    put32be(header + 12, 5);
    put32be(header + 16, CHD_CODEC_ZSTD);
    put64be(header + 32, in.size());
    put64be(header + 40, map_offset);
    put64be(header + 48, 0);
    put32be(header + 56, kHunkBytes);
    put32be(header + 60, kUnitBytes);
    std::memcpy(header + 64, raw_sha1, 20);
    std::memcpy(header + 84, overall, 20);
    if (out.write_at(0, header, sizeof(header)) != NWC_OK)
        return out.status();
    const uint64_t total = out.position();
    if (out.finish() != NWC_OK)
        return out.status();
    if (result) {
        std::memset(result, 0, sizeof(*result));
        result->inputBytes = in.size();
        result->outputBytes = total;
        std::memcpy(result->digest, raw_sha1, 20);
        result->units = uint32_t(hunks.size());
    }
    return NWC_OK;
}

constexpr uint32_t kCDSector = 2352, kCDSubcode = 96, kCDFrame = kCDSector + kCDSubcode, kCDHunkFrames = 8;
constexpr uint32_t kCDHunkBytes = kCDFrame * kCDHunkFrames;

size_t cd_pack_hunk(ZSTD_CCtx *context, const Unit &u, uint8_t *out, size_t capacity) {
    std::array<uint8_t, kCDSector * kCDHunkFrames> sectors;
    std::array<uint8_t, kCDSubcode * kCDHunkFrames> subcodes;
    for (uint32_t f = 0; f < kCDHunkFrames; ++f) {
        std::memcpy(sectors.data() + f * kCDSector, u.in.data() + f * kCDFrame, kCDSector);
        std::memcpy(subcodes.data() + f * kCDSubcode, u.in.data() + f * kCDFrame + kCDSector, kCDSubcode);
    }
    constexpr size_t header = (kCDHunkFrames + 7) / 8 + 2;
    if (capacity < header)
        return 0;
    const size_t base = ZSTD_compress2(context, out + header, capacity - header, sectors.data(), sectors.size());
    if (ZSTD_isError(base) || base > 0xFFFF)
        return 0;
    const size_t sub = ZSTD_compress2(context, out + header + base, capacity - header - base, subcodes.data(), subcodes.size());
    if (ZSTD_isError(sub))
        return 0;
    std::memset(out, 0, header - 2);
    put16be(out + header - 2, uint16_t(base));
    const size_t total = header + base + sub;
    return total < kCDHunkBytes ? total : 0;
}

extern "C" int NWCCompressCDCHD(const char *const *parts, uint32_t partCount, uint32_t sectorBytes, const NWCCDTrack *tracks,
                                uint32_t trackCount, const char *note, const char *destination, const NWCOptions *options,
                                NWCProgress progress, void *user, NWCResult *result) {
    if (!parts || !partCount || !tracks || !trackCount || trackCount > 99 || (sectorBytes != kCDSector && sectorBytes != kUnitBytes)
        || (sectorBytes == kUnitBytes && (trackCount != 1 || tracks[0].audio)))
        return NWC_UNSUPPORTED;
    std::vector<std::unique_ptr<InputFile>> inputs;
    uint64_t image = 0;
    for (uint32_t i = 0; i < partCount; ++i) {
        auto in = std::make_unique<InputFile>();
        if (!in->open(parts[i]))
            return NWC_READ_FAILED;
        if (in->size() == 0 || in->size() % sectorBytes != 0)
            return NWC_UNSUPPORTED;
        image += in->size();
        inputs.push_back(std::move(in));
    }
    uint64_t sectors = 0;
    for (uint32_t t = 0; t < trackCount; ++t) {
        if (tracks[t].sectors == 0 || tracks[t].pregap >= tracks[t].sectors)
            return NWC_UNSUPPORTED;
        sectors += tracks[t].sectors;
    }
    if (sectors * sectorBytes != image)
        return NWC_UNSUPPORTED;

    struct Span { uint64_t firstFrame, firstSector, count; bool audio; };
    std::vector<Span> spans;
    uint64_t frames = 0, sector = 0;
    for (uint32_t t = 0; t < trackCount; ++t) {
        spans.push_back({frames, sector, tracks[t].sectors, tracks[t].audio != 0});
        frames += tracks[t].sectors;
        sector += tracks[t].sectors;
        frames = (frames + 3) / 4 * 4;
    }
    const uint64_t hunkCount = (frames + kCDHunkFrames - 1) / kCDHunkFrames;

    auto readSector = [&](uint64_t s, uint8_t *to) {
        uint64_t offset = s * sectorBytes;
        for (const auto &in : inputs) {
            if (offset < in->size())
                return in->read(offset, to, sectorBytes);
            offset -= in->size();
        }
        return false;
    };

    Output out;
    if (out.open(destination) != NWC_OK)
        return out.status();
    uint8_t header[kChdHeaderBytes] = {};
    if (out.write(header, sizeof(header)) != NWC_OK)
        return out.status();

    Pipeline p;
    apply_options(p, options, 19);
    p.unit_size = kCDHunkBytes;
    p.units = hunkCount;
    p.total_bytes = hunkCount * kCDHunkBytes;
    p.progress = progress;
    p.user = user;
    p.pack = cd_pack_hunk;
    CC_SHA1_CTX sha1;
    CC_SHA1_Init(&sha1);
    std::vector<ChdHunk> hunks;
    hunks.reserve(size_t(hunkCount));
    size_t span = 0;
    p.fill = [&](uint64_t index, Unit &u) {
        std::memset(u.in.data(), 0, kCDHunkBytes);
        for (uint32_t f = 0; f < kCDHunkFrames; ++f) {
            const uint64_t frame = index * kCDHunkFrames + f;
            while (span + 1 < spans.size() && frame >= spans[span + 1].firstFrame)
                ++span;
            const Span &s = spans[span];
            if (frame < s.firstFrame || frame >= s.firstFrame + s.count)
                continue;
            uint8_t *to = u.in.data() + f * kCDFrame;
            if (!readSector(s.firstSector + (frame - s.firstFrame), to))
                return int(NWC_READ_FAILED);
            if (s.audio)
                for (uint32_t b = 0; b < kCDSector; b += 2)
                    std::swap(to[b], to[b + 1]);
        }
        CC_SHA1_Update(&sha1, u.in.data(), CC_LONG(kCDHunkBytes));
        u.in_len = kCDHunkBytes;
        return int(NWC_OK);
    };
    p.store = [&](uint64_t, const Unit &u) {
        ChdHunk h{};
        h.offset = out.position();
        h.crc = chd_crc16(u.in.data(), kCDHunkBytes);
        if (u.out_len) {
            h.type = kChdTypeCodec0;
            h.length = uint32_t(u.out_len);
            out.write(u.out.data(), u.out_len);
        } else {
            h.type = kChdTypeNone;
            h.length = kCDHunkBytes;
            out.write(u.in.data(), kCDHunkBytes);
        }
        hunks.push_back(h);
        return out.status();
    };
    int status = p.run();
    if (status != NWC_OK)
        return status;

    const uint64_t mapOffset = out.position();
    const std::vector<uint8_t> map = chd_map(hunks, kChdHeaderBytes);
    if (out.write(map.data(), map.size()) != NWC_OK)
        return out.status();

    std::vector<std::array<uint8_t, 24>> metaHashes;
    uint64_t metaOffset = out.position(), first = metaOffset;
    for (uint32_t t = 0; t < trackCount; ++t) {
        char text[160];
        const char *type = tracks[t].audio ? "AUDIO" : sectorBytes == kUnitBytes ? "MODE1" : "MODE2_RAW";
        const bool pregapStored = tracks[t].pregap > 0;
        std::snprintf(text, sizeof(text), "TRACK:%u TYPE:%s SUBTYPE:NONE FRAMES:%u PREGAP:%u PGTYPE:%s PGSUB:NONE POSTGAP:0",
                      tracks[t].number, type, tracks[t].sectors, tracks[t].pregap,
                      pregapStored ? (tracks[t].audio ? "VAUDIO" : sectorBytes == kUnitBytes ? "VMODE1" : "VMODE2_RAW") : "MODE1");
        const uint32_t length = uint32_t(std::strlen(text) + 1);
        uint8_t entry[16];
        put32be(entry, CDROM_TRACK_METADATA2_TAG);
        entry[4] = 0x01;
        entry[5] = uint8_t(length >> 16);
        entry[6] = uint8_t(length >> 8);
        entry[7] = uint8_t(length);
        const uint64_t next = t + 1 < trackCount || note ? metaOffset + 16 + length : 0;
        put64be(entry + 8, next);
        if (out.write(entry, sizeof(entry)) != NWC_OK || out.write(text, length) != NWC_OK)
            return out.status();
        std::array<uint8_t, 24> hash{};
        put32be(hash.data(), CDROM_TRACK_METADATA2_TAG);
        CC_SHA1(text, CC_LONG(length), hash.data() + 4);
        metaHashes.push_back(hash);
        metaOffset += 16 + length;
    }

    if (note) {
        const uint32_t length = uint32_t(std::strlen(note) + 1);
        if (length > 0xFFFFFF)
            return NWC_UNSUPPORTED;
        uint8_t entry[16];
        put32be(entry, CHD_MAKE_TAG('N', 'W', 'E', 'J'));
        entry[4] = 0;
        entry[5] = uint8_t(length >> 16);
        entry[6] = uint8_t(length >> 8);
        entry[7] = uint8_t(length);
        put64be(entry + 8, 0);
        if (out.write(entry, sizeof(entry)) != NWC_OK || out.write(note, length) != NWC_OK)
            return out.status();
    }

    uint8_t rawSha1[20], overall[20];
    CC_SHA1_Final(rawSha1, &sha1);
    std::sort(metaHashes.begin(), metaHashes.end());
    CC_SHA1_CTX all;
    CC_SHA1_Init(&all);
    CC_SHA1_Update(&all, rawSha1, sizeof(rawSha1));
    for (const auto &hash : metaHashes)
        CC_SHA1_Update(&all, hash.data(), CC_LONG(hash.size()));
    CC_SHA1_Final(overall, &all);

    std::memcpy(header, "MComprHD", 8);
    put32be(header + 8, kChdHeaderBytes);
    put32be(header + 12, 5);
    put32be(header + 16, CHD_CODEC_CD_ZSTD);
    put64be(header + 32, hunkCount * kCDHunkBytes);
    put64be(header + 40, mapOffset);
    put64be(header + 48, first);
    put32be(header + 56, kCDHunkBytes);
    put32be(header + 60, kCDFrame);
    std::memcpy(header + 64, rawSha1, 20);
    std::memcpy(header + 84, overall, 20);
    if (out.write_at(0, header, sizeof(header)) != NWC_OK)
        return out.status();
    const uint64_t total = out.position();
    if (out.finish() != NWC_OK)
        return out.status();
    if (result) {
        std::memset(result, 0, sizeof(*result));
        result->inputBytes = image;
        result->outputBytes = total;
        std::memcpy(result->digest, rawSha1, 20);
        result->units = uint32_t(hunks.size());
    }
    return NWC_OK;
}

extern "C" int NWCVerifyCHD(const char *path, const NWCResult *expected, NWCProgress progress, void *user) {
    chd_file *chd = nullptr;
    if (chd_open(path, CHD_OPEN_READ, nullptr, &chd) != CHDERR_NONE || !chd)
        return NWC_VERIFY_FAILED;
    const chd_header *h = chd_get_header(chd);
    int status = NWC_OK;
    if (h->version != 5 || h->hunkbytes % kUnitBytes != 0 || h->unitbytes != kUnitBytes ||
        (expected && h->logicalbytes != expected->inputBytes)) {
        chd_close(chd);
        return NWC_VERIFY_FAILED;
    }
    std::vector<uint8_t> hunk(h->hunkbytes);
    CC_SHA1_CTX sha1;
    CC_SHA1_Init(&sha1);
    const uint64_t logical = h->logicalbytes;
    for (uint32_t i = 0; i < h->totalhunks && status == NWC_OK; ++i) {
        if (chd_read(chd, i, hunk.data()) != CHDERR_NONE) {
            status = NWC_VERIFY_FAILED;
            break;
        }
        const uint64_t start = uint64_t(i) * h->hunkbytes;
        if (start >= logical)
            break;
        const size_t n = size_t(std::min<uint64_t>(h->hunkbytes, logical - start));
        CC_SHA1_Update(&sha1, hunk.data(), CC_LONG(n));
        if (progress && (i % 256 == 255) && !progress(user, start + n, logical))
            status = NWC_CANCELED;
    }
    uint8_t digest[20];
    CC_SHA1_Final(digest, &sha1);
    if (status == NWC_OK && (std::memcmp(digest, h->rawsha1, 20) != 0 ||
                             (expected && std::memcmp(digest, expected->digest, 20) != 0)))
        status = NWC_VERIFY_FAILED;
    chd_close(chd);
    return status;
}

extern "C" int NWCCompressZ3DS(const char *source, const char *destination, const char *magic, const NWCOptions *options,
                               NWCProgress progress, void *user, NWCResult *result) {
    if (!magic || std::strlen(magic) != 4)
        return NWC_UNSUPPORTED;
    InputFile in;
    if (!in.open(source))
        return NWC_READ_FAILED;
    if (in.size() == 0)
        return NWC_UNSUPPORTED;
    Output out;
    if (out.open(destination) != NWC_OK)
        return out.status();
    const std::vector<uint8_t> metadata = z3ds_metadata();
    uint8_t header[0x20] = {};
    if (out.write(header, sizeof(header)) != NWC_OK || out.write(metadata.data(), metadata.size()) != NWC_OK)
        return out.status();
    const uint64_t stream_start = out.position();

    Pipeline p;
    apply_options(p, options, 9);
    p.unit_size = kZ3dsFrame;
    p.units = (in.size() + kZ3dsFrame - 1) / kZ3dsFrame;
    p.total_bytes = in.size();
    p.progress = progress;
    p.user = user;
    CC_SHA256_CTX sha;
    CC_SHA256_Init(&sha);
    std::vector<uint8_t> table;
    table.reserve(size_t(p.units) * 8);
    std::vector<uint8_t> raw_frame;
    p.fill = [&](uint64_t index, Unit &u) {
        const uint64_t offset = index * kZ3dsFrame;
        const size_t n = size_t(std::min<uint64_t>(kZ3dsFrame, in.size() - offset));
        if (!in.read(offset, u.in.data(), n))
            return int(NWC_READ_FAILED);
        CC_SHA256_Update(&sha, u.in.data(), CC_LONG(n));
        u.in_len = n;
        return int(NWC_OK);
    };
    p.store = [&](uint64_t, const Unit &u) {
        const uint8_t *data = u.out.data();
        size_t size = u.out_len;
        if (!size) {
            raw_frame.resize(ZSTD_compressBound(u.in_len));
            ZSTD_CCtx *raw = ZSTD_createCCtx();
            if (!raw)
                return int(NWC_NO_MEMORY);
            ZSTD_CCtx_setParameter(raw, ZSTD_c_compressionLevel, -1);
            ZSTD_CCtx_setParameter(raw, ZSTD_c_contentSizeFlag, 1);
            size = ZSTD_compress2(raw, raw_frame.data(), raw_frame.size(), u.in.data(), u.in_len);
            ZSTD_freeCCtx(raw);
            if (ZSTD_isError(size))
                return int(NWC_NO_MEMORY);
            data = raw_frame.data();
        }
        uint8_t entry[8];
        put32le(entry, uint32_t(size));
        put32le(entry + 4, uint32_t(u.in_len));
        table.insert(table.end(), entry, entry + 8);
        return out.write(data, size);
    };
    int status = p.run();
    if (status != NWC_OK)
        return status;
    const uint32_t frames = uint32_t(table.size() / 8);
    uint8_t skip[8];
    put32le(skip, 0x184D2A5Eu);
    put32le(skip + 4, uint32_t(table.size() + 9));
    uint8_t footer[9];
    put32le(footer, frames);
    footer[4] = 0;
    put32le(footer + 5, 0x8F92EAB1u);
    out.write(skip, 8);
    out.write(table.data(), table.size());
    out.write(footer, 9);
    if (out.status() != NWC_OK)
        return out.status();
    const uint64_t total = out.position();
    std::memcpy(header, "Z3DS", 4);
    std::memcpy(header + 4, magic, 4);
    header[8] = 1;
    header[9] = 0;
    put16le(header + 10, 0x20);
    put32le(header + 12, uint32_t(metadata.size()));
    put64le(header + 16, total - stream_start);
    put64le(header + 24, in.size());
    if (out.write_at(0, header, sizeof(header)) != NWC_OK || out.finish() != NWC_OK)
        return out.status();
    if (result) {
        std::memset(result, 0, sizeof(*result));
        result->inputBytes = in.size();
        result->outputBytes = total;
        CC_SHA256_Final(result->digest, &sha);
        result->units = frames;
    }
    return NWC_OK;
}

extern "C" int NWCVerifyZ3DS(const char *path, const NWCResult *expected, NWCProgress progress, void *user) {
    InputFile in;
    if (!in.open(path))
        return NWC_VERIFY_FAILED;
    Z3dsLayout layout;
    if (!z3ds_layout(in.fd(), in.size(), layout) || (expected && layout.uncompressed != expected->inputBytes))
        return NWC_VERIFY_FAILED;
    ZSTD_DCtx *dctx = ZSTD_createDCtx();
    if (!dctx)
        return NWC_NO_MEMORY;
    CC_SHA256_CTX sha;
    CC_SHA256_Init(&sha);
    std::vector<uint8_t> packed, plain;
    int status = NWC_OK;
    const size_t frames = layout.frame_offsets.size() - 1;
    for (size_t i = 0; i < frames && status == NWC_OK; ++i) {
        packed.resize(size_t(layout.frame_offsets[i + 1] - layout.frame_offsets[i]));
        plain.resize(size_t(layout.frame_starts[i + 1] - layout.frame_starts[i]));
        if (!in.read(layout.frame_offsets[i], packed.data(), packed.size())) {
            status = NWC_VERIFY_FAILED;
            break;
        }
        const size_t n = ZSTD_decompressDCtx(dctx, plain.data(), plain.size(), packed.data(), packed.size());
        if (ZSTD_isError(n) || n != plain.size()) {
            status = NWC_VERIFY_FAILED;
            break;
        }
        CC_SHA256_Update(&sha, plain.data(), CC_LONG(n));
        if (progress && (i % 64 == 63) && !progress(user, layout.frame_starts[i + 1], layout.uncompressed))
            status = NWC_CANCELED;
    }
    ZSTD_freeDCtx(dctx);
    uint8_t digest[32];
    CC_SHA256_Final(digest, &sha);
    if (status == NWC_OK && expected && std::memcmp(digest, expected->digest, 32) != 0)
        status = NWC_VERIFY_FAILED;
    return status;
}

extern "C" int NWCCompressFolder(const char *folder, const char *destination, const NWCOptions *options,
                                 NWCProgress progress, void *user, NWCResult *result) {
    std::vector<TreeItem> items;
    int status = scan_tree(folder, "", items);
    if (status != NWC_OK)
        return status;
    uint64_t data_size = 0;
    for (const auto &item : items)
        data_size += item.size;

    Output out;
    if (out.open(destination) != NWC_OK)
        return out.status();
    uint8_t header[nwpack::kHeaderSize] = {};
    if (out.write(header, sizeof(header)) != NWC_OK)
        return out.status();

    Pipeline p;
    apply_options(p, options, 9);
    p.checksum = true;
    p.unit_size = kPackFrame;
    p.units = (data_size + kPackFrame - 1) / kPackFrame;
    p.total_bytes = data_size;
    p.progress = progress;
    p.user = user;
    TreeStream stream(folder, items);
    CC_SHA256_CTX sha;
    CC_SHA256_Init(&sha);
    std::vector<uint8_t> table;
    table.reserve(size_t(p.units) * 4);
    p.fill = [&](uint64_t index, Unit &u) {
        const size_t want = size_t(std::min<uint64_t>(kPackFrame, data_size - index * kPackFrame));
        size_t got = 0;
        const int s = stream.read(u.in.data(), want, got);
        if (s != NWC_OK || got != want)
            return int(NWC_READ_FAILED);
        CC_SHA256_Update(&sha, u.in.data(), CC_LONG(got));
        u.in_len = got;
        return int(NWC_OK);
    };
    p.store = [&](uint64_t, const Unit &u) {
        uint8_t entry[4];
        if (u.out_len) {
            put32le(entry, uint32_t(u.out_len));
            out.write(u.out.data(), u.out_len);
        } else {
            put32le(entry, uint32_t(u.in_len) | nwpack::kRawFrame);
            out.write(u.in.data(), u.in_len);
        }
        table.insert(table.end(), entry, entry + 4);
        return out.status();
    };
    status = p.run();
    if (status != NWC_OK)
        return status;

    std::vector<uint8_t> index;
    uint64_t offset = 0;
    for (const auto &item : items) {
        uint8_t e[32] = {};
        e[0] = item.dir ? nwpack::kKindDir : nwpack::kKindFile;
        put16le(e + 2, uint16_t(item.rel.size()));
        put64le(e + 8, item.size);
        put64le(e + 16, item.dir ? 0 : offset);
        put64le(e + 24, uint64_t(item.mtime));
        if (item.rel.size() > 0xFFFF)
            return NWC_UNSUPPORTED;
        index.insert(index.end(), e, e + 32);
        index.insert(index.end(), item.rel.begin(), item.rel.end());
        offset += item.size;
    }
    std::vector<uint8_t> packed_index(ZSTD_compressBound(index.size()));
    const size_t packed_size = ZSTD_compress(packed_index.data(), packed_index.size(), index.data(), index.size(), 19);
    if (ZSTD_isError(packed_size))
        return NWC_NO_MEMORY;

    const uint64_t table_offset = out.position();
    out.write(table.data(), table.size());
    const uint64_t index_offset = out.position();
    out.write(packed_index.data(), packed_size);
    if (out.status() != NWC_OK)
        return out.status();
    const uint64_t total = out.position();

    uint8_t digest[32];
    CC_SHA256_Final(digest, &sha);
    std::memcpy(header, "NWPK", 4);
    put16le(header + 4, nwpack::kVersion);
    put16le(header + 6, nwpack::kHeaderSize);
    put32le(header + 8, kPackFrame);
    put32le(header + 12, 0);
    put64le(header + 16, data_size);
    put64le(header + 24, p.units);
    put64le(header + 32, table_offset);
    put64le(header + 40, index_offset);
    put32le(header + 48, uint32_t(packed_size));
    put32le(header + 52, uint32_t(index.size()));
    put32le(header + 56, uint32_t(items.size()));
    put32le(header + 60, nwpack::crc32(index.data(), index.size()));
    std::memcpy(header + 64, digest, 32);
    put32le(header + 96, nwpack::crc32(table.data(), table.size()));
    put32le(header + 124, nwpack::crc32(header, 124));
    if (out.write_at(0, header, sizeof(header)) != NWC_OK || out.finish() != NWC_OK)
        return out.status();
    if (result) {
        std::memset(result, 0, sizeof(*result));
        result->inputBytes = data_size;
        result->outputBytes = total;
        std::memcpy(result->digest, digest, 32);
        result->units = uint32_t(p.units);
    }
    return NWC_OK;
}

extern "C" int NWCVerifyFolderPack(const char *path, const char *folder, const NWCResult *expected,
                                   NWCProgress progress, void *user) {
    auto pack = nwpack::Pack::open(path);
    if (!pack)
        return NWC_VERIFY_FAILED;
    if (expected && (pack->data_size() != expected->inputBytes || std::memcmp(pack->content_sha256(), expected->digest, 32) != 0))
        return NWC_VERIFY_FAILED;
    if (folder) {
        std::vector<TreeItem> items;
        if (scan_tree(folder, "", items) != NWC_OK || items.size() != pack->entries().size())
            return NWC_VERIFY_FAILED;
        for (size_t i = 0; i < items.size(); ++i) {
            const auto &e = pack->entries()[i];
            if (e.path != items[i].rel || e.is_dir() != items[i].dir || e.size != items[i].size)
                return NWC_VERIFY_FAILED;
        }
    }
    CC_SHA256_CTX sha;
    CC_SHA256_Init(&sha);
    std::vector<uint8_t> buffer(pack->frame_size());
    const uint64_t size = pack->data_size();
    uint64_t frame = 0;
    for (uint64_t at = 0; at < size; at += buffer.size(), ++frame) {
        const size_t n = size_t(std::min<uint64_t>(buffer.size(), size - at));
        if (pack->read_stream(at, buffer.data(), n, false) != int64_t(n))
            return NWC_VERIFY_FAILED;
        CC_SHA256_Update(&sha, buffer.data(), CC_LONG(n));
        if (progress && (frame % 128 == 127) && !progress(user, at + n, size))
            return NWC_CANCELED;
    }
    uint8_t digest[32];
    CC_SHA256_Final(digest, &sha);
    return std::memcmp(digest, pack->content_sha256(), 32) == 0 ? NWC_OK : NWC_VERIFY_FAILED;
}

struct NWCImage {
    chd_file *chd = nullptr;
    uint32_t hunk_bytes = 0;
    InputFile file;
    Z3dsLayout z3ds;
    ZSTD_DCtx *dctx = nullptr;
    uint64_t size = 0;
    int64_t cached = -1;
    std::vector<uint8_t> block;
    std::vector<uint8_t> packed;
};

extern "C" NWCImage *NWCImageOpen(const char *path) {
    auto image = std::make_unique<NWCImage>();
    if (!image->file.open(path))
        return nullptr;
    uint8_t magic[8] = {};
    image->file.read(0, magic, sizeof(magic));
    if (std::memcmp(magic, "MComprHD", 8) == 0) {
        if (chd_open(path, CHD_OPEN_READ, nullptr, &image->chd) != CHDERR_NONE)
            return nullptr;
        const chd_header *h = chd_get_header(image->chd);
        image->hunk_bytes = h->hunkbytes;
        image->size = h->logicalbytes;
        if (h->unitbytes != 2048) {
            chd_close(image->chd);
            return nullptr;
        }
        return image.release();
    }
    if (std::memcmp(magic, "Z3DS", 4) == 0 && z3ds_layout(image->file.fd(), image->file.size(), image->z3ds)) {
        image->dctx = ZSTD_createDCtx();
        image->size = image->z3ds.uncompressed;
        return image->dctx ? image.release() : nullptr;
    }
    return nullptr;
}

extern "C" uint64_t NWCImageSize(const NWCImage *image) { return image ? image->size : 0; }

extern "C" int64_t NWCImageRead(NWCImage *image, uint64_t offset, void *buffer, size_t size) {
    if (!image || offset >= image->size)
        return 0;
    size = size_t(std::min<uint64_t>(size, image->size - offset));
    auto *out = static_cast<uint8_t *>(buffer);
    size_t done = 0;
    while (done < size) {
        const uint64_t at = offset + done;
        int64_t index;
        uint64_t start;
        if (image->chd) {
            index = int64_t(at / image->hunk_bytes);
            start = uint64_t(index) * image->hunk_bytes;
            if (index != image->cached) {
                image->block.resize(image->hunk_bytes);
                if (chd_read(image->chd, uint32_t(index), image->block.data()) != CHDERR_NONE)
                    return -1;
                image->cached = index;
            }
        } else {
            const auto &starts = image->z3ds.frame_starts;
            index = int64_t(std::upper_bound(starts.begin(), starts.end(), at) - starts.begin()) - 1;
            start = starts[size_t(index)];
            if (index != image->cached) {
                const auto &offsets = image->z3ds.frame_offsets;
                image->packed.resize(size_t(offsets[size_t(index) + 1] - offsets[size_t(index)]));
                image->block.resize(size_t(starts[size_t(index) + 1] - start));
                if (!image->file.read(offsets[size_t(index)], image->packed.data(), image->packed.size()))
                    return -1;
                const size_t n = ZSTD_decompressDCtx(image->dctx, image->block.data(), image->block.size(),
                                                     image->packed.data(), image->packed.size());
                if (ZSTD_isError(n) || n != image->block.size())
                    return -1;
                image->cached = index;
            }
        }
        const size_t inner = size_t(at - start);
        const size_t n = std::min(size - done, image->block.size() - inner);
        std::memcpy(out + done, image->block.data() + inner, n);
        done += n;
    }
    return int64_t(done);
}

extern "C" void NWCImageClose(NWCImage *image) {
    if (!image)
        return;
    if (image->chd)
        chd_close(image->chd);
    if (image->dctx)
        ZSTD_freeDCtx(image->dctx);
    delete image;
}

extern "C" int64_t NWCPackReadFile(const char *pack_path, const char *relative, void *buffer, size_t capacity) {
    auto pack = nwpack::Pack::open(pack_path);
    if (!pack || !relative)
        return -1;
    const nwpack::Entry *entry = pack->find(relative);
    if (!entry || entry->is_dir())
        return -1;
    if (!buffer)
        return int64_t(entry->size);
    const size_t n = size_t(std::min<uint64_t>(capacity, entry->size));
    return pack->read(*entry, 0, buffer, n);
}

extern "C" int64_t NWCPackList(const char *pack_path, NWCPackEntry entry, void *user) {
    auto pack = nwpack::Pack::open(pack_path);
    if (!pack)
        return -1;
    int64_t count = 0;
    for (const auto &e : pack->entries()) {
        if (e.is_dir())
            continue;
        if (entry)
            entry(user, e.path.c_str(), e.size);
        ++count;
    }
    return count;
}

extern "C" int64_t NWCPackReadRange(const char *pack_path, const char *relative, uint64_t offset, void *buffer, size_t size) {
    auto pack = nwpack::Pack::open(pack_path);
    if (!pack || !relative || !buffer)
        return -1;
    const nwpack::Entry *entry = pack->find(relative);
    if (!entry || entry->is_dir())
        return -1;
    return pack->read(*entry, offset, buffer, size);
}

namespace {

constexpr size_t kExpandChunk = 4u << 20;

#ifdef NW_NOSWITCH
struct ZnupLayout {
    uint8_t sha256[32] = {};
    Z3dsLayout frames;
};

bool znup_layout(const InputFile &, ZnupLayout &) {
    return false;
}
#else
struct ZnupLayout {
    uint32_t block_bytes = 0;
    uint64_t original = 0;
    uint8_t sha256[32] = {};
    Z3dsLayout frames;
};

bool znup_layout(const InputFile &in, ZnupLayout &layout) {
    uint8_t h[0x60];
    if (in.size() < sizeof(h) || !in.read(0, h, sizeof(h)) || std::memcmp(h, "ZNUP", 4) != 0 || (h[4] | h[5] << 8) != 1)
        return false;
    const uint16_t header_size = uint16_t(h[6] | h[7] << 8);
    layout.block_bytes = get32le(h + 8);
    layout.original = get64le(h + 0x10);
    const uint64_t stream_offset = get64le(h + 0x18), stream_size = get64le(h + 0x20);
    std::memcpy(layout.sha256, h + 0x28, 32);
    if (header_size < sizeof(h) || stream_offset != header_size || stream_offset > in.size() || stream_size > in.size() - stream_offset ||
        stream_size < 17)
        return false;
    const uint64_t end = stream_offset + stream_size;
    uint8_t footer[9];
    if (!in.read(end - 9, footer, 9) || get32le(footer + 5) != 0x8F92EAB1u)
        return false;
    const uint32_t count = get32le(footer);
    const size_t entry = (footer[4] & 0x80) ? 12 : 8;
    const uint64_t table_bytes = uint64_t(count) * entry;
    if (stream_size < table_bytes + 9 + 8)
        return false;
    std::vector<uint8_t> entries(static_cast<size_t>(table_bytes));
    if (!entries.empty() && !in.read(end - 9 - table_bytes, entries.data(), entries.size()))
        return false;
    layout.frames.stream_offset = stream_offset;
    layout.frames.uncompressed = layout.original;
    layout.frames.frame_offsets.assign(1, stream_offset);
    layout.frames.frame_starts.assign(1, 0);
    for (uint32_t i = 0; i < count; ++i) {
        layout.frames.frame_offsets.push_back(layout.frames.frame_offsets.back() + get32le(entries.data() + i * entry));
        layout.frames.frame_starts.push_back(layout.frames.frame_starts.back() + get32le(entries.data() + i * entry + 4));
    }
    return layout.frames.frame_starts.back() == layout.original && layout.frames.frame_offsets.back() <= end - 9 - table_bytes - 8;
}
#endif

int expand_frames(const InputFile &in, const Z3dsLayout &layout, Output &out, CC_SHA256_CTX &sha, NWCProgress progress, void *user) {
    ZSTD_DCtx *dctx = ZSTD_createDCtx();
    if (!dctx)
        return NWC_NO_MEMORY;
    std::vector<uint8_t> packed, plain;
    int status = NWC_OK;
    const size_t frames = layout.frame_offsets.size() - 1;
    for (size_t i = 0; i < frames && status == NWC_OK; ++i) {
        packed.resize(size_t(layout.frame_offsets[i + 1] - layout.frame_offsets[i]));
        plain.resize(size_t(layout.frame_starts[i + 1] - layout.frame_starts[i]));
        if (!in.read(layout.frame_offsets[i], packed.data(), packed.size())) {
            status = NWC_READ_FAILED;
            break;
        }
        const size_t n = ZSTD_decompressDCtx(dctx, plain.data(), plain.size(), packed.data(), packed.size());
        if (ZSTD_isError(n) || n != plain.size()) {
            status = NWC_VERIFY_FAILED;
            break;
        }
        CC_SHA256_Update(&sha, plain.data(), CC_LONG(n));
        status = out.write(plain.data(), n);
        if (status == NWC_OK && progress && (i % 16 == 15) && !progress(user, layout.frame_starts[i + 1], layout.uncompressed))
            status = NWC_CANCELED;
    }
    ZSTD_freeDCtx(dctx);
    return status;
}

bool safe_relative(const std::string &path) {
    if (path.empty() || path.front() == '/')
        return false;
    size_t start = 0;
    while (start <= path.size()) {
        const size_t end = std::min(path.find('/', start), path.size());
        const std::string part = path.substr(start, end - start);
        if (part.empty() || part == "." || part == "..")
            return false;
        start = end + 1;
    }
    return true;
}

int read_back(int fd, uint64_t size, bool sha1, uint8_t digest[32], NWCProgress progress, void *user, uint64_t &done, uint64_t total) {
    std::vector<uint8_t> buffer(kExpandChunk);
    CC_SHA1_CTX s1;
    CC_SHA256_CTX s256;
    if (sha1) CC_SHA1_Init(&s1); else CC_SHA256_Init(&s256);
    for (uint64_t at = 0; at < size;) {
        const size_t n = size_t(std::min<uint64_t>(buffer.size(), size - at));
        if (!pread_all(fd, buffer.data(), n, at))
            return NWC_VERIFY_FAILED;
        if (sha1) CC_SHA1_Update(&s1, buffer.data(), CC_LONG(n)); else CC_SHA256_Update(&s256, buffer.data(), CC_LONG(n));
        at += n;
        done += n;
        if (progress && !progress(user, done, total))
            return NWC_CANCELED;
    }
    std::memset(digest, 0, 32);
    if (sha1) CC_SHA1_Final(digest, &s1); else CC_SHA256_Final(digest, &s256);
    return NWC_OK;
}

}

extern "C" uint64_t NWCExpandedSize(const char *path) {
    InputFile in;
    if (!path || !in.open(path))
        return 0;
    uint8_t magic[8] = {};
    if (!in.read(0, magic, sizeof(magic)))
        return 0;
    if (std::memcmp(magic, "MComprHD", 8) == 0) {
        chd_file *chd = nullptr;
        if (chd_open(path, CHD_OPEN_READ, nullptr, &chd) != CHDERR_NONE || !chd)
            return 0;
        const chd_header *h = chd_get_header(chd);
        static const uint8_t zero[20] = {};
        const bool exact = h->version == 5 && h->unitbytes == kUnitBytes && h->hunkbytes % kUnitBytes == 0 &&
                           std::memcmp(h->rawsha1, zero, 20) != 0;
        const uint64_t size = exact ? h->logicalbytes : 0;
        chd_close(chd);
        return size;
    }
    if (std::memcmp(magic, "Z3DS", 4) == 0) {
        Z3dsLayout layout;
        return z3ds_layout(in.fd(), in.size(), layout) ? layout.uncompressed : 0;
    }
#ifndef NW_NOSWITCH
    if (std::memcmp(magic, "ZNUP", 4) == 0) {
        ZnupLayout layout;
        return znup_layout(in, layout) ? layout.original : 0;
    }
#endif
    if (std::memcmp(magic, "NWPK", 4) == 0) {
        auto pack = nwpack::Pack::open(path);
        return pack ? pack->data_size() : 0;
    }
    return 0;
}

extern "C" int NWCExpandImage(const char *source, const char *destination, NWCProgress progress, void *user, NWCResult *result) {
    InputFile in;
    if (!in.open(source))
        return NWC_READ_FAILED;
    uint8_t magic[8] = {};
    if (!in.read(0, magic, sizeof(magic)))
        return NWC_READ_FAILED;
    Output out;
    NWCResult made {};
    if (std::memcmp(magic, "MComprHD", 8) == 0) {
        chd_file *chd = nullptr;
        if (chd_open(source, CHD_OPEN_READ, nullptr, &chd) != CHDERR_NONE || !chd)
            return NWC_READ_FAILED;
        const chd_header *h = chd_get_header(chd);
        static const uint8_t zero[20] = {};
        if (h->version != 5 || h->unitbytes != kUnitBytes || h->hunkbytes % kUnitBytes != 0 || std::memcmp(h->rawsha1, zero, 20) == 0) {
            chd_close(chd);
            return NWC_UNSUPPORTED;
        }
        if (out.open(destination) != NWC_OK) {
            chd_close(chd);
            return out.status();
        }
        std::vector<uint8_t> hunk(h->hunkbytes);
        CC_SHA1_CTX sha1;
        CC_SHA1_Init(&sha1);
        const uint64_t logical = h->logicalbytes;
        int status = NWC_OK;
        for (uint32_t i = 0; i < h->totalhunks && status == NWC_OK; ++i) {
            const uint64_t start = uint64_t(i) * h->hunkbytes;
            if (start >= logical)
                break;
            if (chd_read(chd, i, hunk.data()) != CHDERR_NONE) {
                status = NWC_VERIFY_FAILED;
                break;
            }
            const size_t n = size_t(std::min<uint64_t>(h->hunkbytes, logical - start));
            CC_SHA1_Update(&sha1, hunk.data(), CC_LONG(n));
            status = out.write(hunk.data(), n);
            if (status == NWC_OK && progress && (i % 32 == 31) && !progress(user, start + n, logical))
                status = NWC_CANCELED;
        }
        uint8_t digest[20];
        CC_SHA1_Final(digest, &sha1);
        if (status == NWC_OK && std::memcmp(digest, h->rawsha1, 20) != 0)
            status = NWC_VERIFY_FAILED;
        chd_close(chd);
        if (status != NWC_OK)
            return status;
        made.inputBytes = logical;
        std::memcpy(made.digest, digest, 20);
#ifdef NW_NOSWITCH
    } else if (std::memcmp(magic, "Z3DS", 4) == 0) {
        const bool znup = false;
#else
    } else if (std::memcmp(magic, "Z3DS", 4) == 0 || std::memcmp(magic, "ZNUP", 4) == 0) {
        const bool znup = magic[0] == 'Z' && magic[1] == 'N';
#endif
        Z3dsLayout layout;
        ZnupLayout container;
        if (znup ? !znup_layout(in, container) : !z3ds_layout(in.fd(), in.size(), layout))
            return NWC_UNSUPPORTED;
        if (znup)
            layout = container.frames;
        if (out.open(destination) != NWC_OK)
            return out.status();
        CC_SHA256_CTX sha;
        CC_SHA256_Init(&sha);
        const int status = expand_frames(in, layout, out, sha, progress, user);
        if (status != NWC_OK)
            return status;
        CC_SHA256_Final(made.digest, &sha);
        if (znup && std::memcmp(made.digest, container.sha256, 32) != 0)
            return NWC_VERIFY_FAILED;
        made.inputBytes = layout.uncompressed;
    } else {
        return NWC_UNSUPPORTED;
    }
    if (out.position() != made.inputBytes)
        return NWC_VERIFY_FAILED;
    if (out.finish() != NWC_OK)
        return out.status();
    made.outputBytes = made.inputBytes;
    if (result)
        *result = made;
    return NWC_OK;
}

extern "C" int NWCVerifyExpanded(const char *path, const NWCResult *expected, int sha1, NWCProgress progress, void *user) {
    InputFile in;
    if (!expected || !in.open(path) || in.size() != expected->inputBytes)
        return NWC_VERIFY_FAILED;
    uint8_t digest[32];
    uint64_t done = 0;
    const int status = read_back(in.fd(), in.size(), sha1 != 0, digest, progress, user, done, in.size());
    if (status != NWC_OK)
        return status;
    return std::memcmp(digest, expected->digest, sha1 ? 20 : 32) == 0 ? NWC_OK : NWC_VERIFY_FAILED;
}

extern "C" int NWCExpandFolderPack(const char *pack_path, const char *folder, NWCProgress progress, void *user, NWCResult *result) {
    auto pack = nwpack::Pack::open(pack_path);
    if (!pack)
        return NWC_READ_FAILED;
    if (::mkdir(folder, 0755) != 0 && errno != EEXIST)
        return write_error(errno);
    std::vector<uint8_t> buffer(kExpandChunk);
    CC_SHA256_CTX sha;
    CC_SHA256_Init(&sha);
    uint64_t done = 0;
    const uint64_t total = pack->data_size();
    std::vector<std::pair<std::string, int64_t>> dirs;
    for (const auto &e : pack->entries()) {
        if (!safe_relative(e.path))
            return NWC_UNSUPPORTED;
        const std::string path = std::string(folder) + "/" + e.path;
        if (e.is_dir()) {
            if (::mkdir(path.c_str(), 0755) != 0 && errno != EEXIST)
                return write_error(errno);
            dirs.emplace_back(path, e.mtime);
            continue;
        }
        Output out;
        if (out.open(path.c_str()) != NWC_OK)
            return out.status();
        for (uint64_t at = 0; at < e.size;) {
            const size_t want = size_t(std::min<uint64_t>(buffer.size(), e.size - at));
            if (pack->read(e, at, buffer.data(), want, true) != int64_t(want))
                return NWC_VERIFY_FAILED;
            CC_SHA256_Update(&sha, buffer.data(), CC_LONG(want));
            if (out.write(buffer.data(), want) != NWC_OK)
                return out.status();
            at += want;
            done += want;
            if (progress && !progress(user, done, total))
                return NWC_CANCELED;
        }
        if (out.finish() != NWC_OK)
            return out.status();
        const struct timespec times[2] = { { e.mtime, 0 }, { e.mtime, 0 } };
        ::utimensat(AT_FDCWD, path.c_str(), times, 0);
    }
    for (auto it = dirs.rbegin(); it != dirs.rend(); ++it) {
        const struct timespec times[2] = { { it->second, 0 }, { it->second, 0 } };
        ::utimensat(AT_FDCWD, it->first.c_str(), times, 0);
    }
    uint8_t digest[32];
    CC_SHA256_Final(digest, &sha);
    if (done != total || std::memcmp(digest, pack->content_sha256(), 32) != 0)
        return NWC_VERIFY_FAILED;
    if (result) {
        std::memset(result, 0, sizeof(*result));
        result->inputBytes = total;
        result->outputBytes = total;
        std::memcpy(result->digest, digest, 32);
        result->units = uint32_t(pack->entries().size());
    }
    return NWC_OK;
}

extern "C" int NWCVerifyExpandedFolder(const char *pack_path, const char *folder, NWCProgress progress, void *user) {
    auto pack = nwpack::Pack::open(pack_path);
    if (!pack)
        return NWC_VERIFY_FAILED;
    std::vector<TreeItem> items;
    if (scan_tree(folder, "", items) != NWC_OK || items.size() != pack->entries().size())
        return NWC_VERIFY_FAILED;
    for (size_t i = 0; i < items.size(); ++i) {
        const auto &e = pack->entries()[i];
        if (e.path != items[i].rel || e.is_dir() != items[i].dir || (!e.is_dir() && e.size != items[i].size))
            return NWC_VERIFY_FAILED;
    }
    std::vector<uint8_t> buffer(kExpandChunk);
    CC_SHA256_CTX sha;
    CC_SHA256_Init(&sha);
    uint64_t done = 0;
    const uint64_t total = pack->data_size();
    for (const auto &item : items) {
        if (item.dir)
            continue;
        InputFile in;
        if (!in.open((std::string(folder) + "/" + item.rel).c_str()) || in.size() != item.size)
            return NWC_VERIFY_FAILED;
        for (uint64_t at = 0; at < item.size;) {
            const size_t n = size_t(std::min<uint64_t>(buffer.size(), item.size - at));
            if (!in.read(at, buffer.data(), n))
                return NWC_VERIFY_FAILED;
            CC_SHA256_Update(&sha, buffer.data(), CC_LONG(n));
            at += n;
            done += n;
            if (progress && !progress(user, done, total))
                return NWC_CANCELED;
        }
    }
    uint8_t digest[32];
    CC_SHA256_Final(digest, &sha);
    return done == total && std::memcmp(digest, pack->content_sha256(), 32) == 0 ? NWC_OK : NWC_VERIFY_FAILED;
}

namespace {

uint16_t get16be(const uint8_t *p) { return uint16_t(p[0] << 8 | p[1]); }
uint32_t get32be(const uint8_t *p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | uint32_t(p[3]); }
uint64_t get64be(const uint8_t *p) { return uint64_t(get32be(p)) << 32 | uint64_t(get32be(p + 4)); }

constexpr size_t kZarBlock = 64 * 1024;
constexpr size_t kZarRecord = 40;
constexpr size_t kZarNode = 16;
constexpr size_t kZarFooter = 144;
constexpr uint32_t kZarMagic = 0x169f52d6;
constexpr uint32_t kZarVersion = 0x61bf3a01;

int fold(char c) { return (c >= 'A' && c <= 'Z') ? c + 32 : uint8_t(c); }

int zar_compare(const std::string &a, const std::string &b) {
    const size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i)
        if (fold(a[i]) != fold(b[i]))
            return fold(a[i]) < fold(b[i]) ? -1 : 1;
    return a.size() == b.size() ? 0 : a.size() < b.size() ? -1 : 1;
}

struct ZarFile {
    std::string path;
    bool dir = false;
    uint64_t offset = 0;
    uint64_t size = 0;
};

class ZarReader {
public:
    ~ZarReader() {
        if (dctx_)
            ZSTD_freeDCtx(dctx_);
    }
    bool open(const char *path) {
        uint8_t f[kZarFooter];
        if (!in_.open(path) || in_.size() <= sizeof(f) || !in_.read(in_.size() - sizeof(f), f, sizeof(f)))
            return false;
        if (get32be(f + 140) != kZarMagic || get32be(f + 136) != kZarVersion || get64be(f + 128) != in_.size())
            return false;
        uint64_t at[4], bytes[4];
        for (int i = 0; i < 4; ++i) {
            at[i] = get64be(f + i * 16);
            bytes[i] = get64be(f + i * 16 + 8);
            if (at[i] > in_.size() || bytes[i] > in_.size() - at[i])
                return false;
        }
        if (bytes[1] % kZarRecord || bytes[3] % kZarNode || !bytes[3] || bytes[1] > 1u << 30 || bytes[2] > 1u << 28 || bytes[3] > 1u << 28)
            return false;
        data_ = at[0];
        data_size_ = bytes[0];
        records_.resize(size_t(bytes[1]));
        names_.resize(size_t(bytes[2]));
        nodes_.resize(size_t(bytes[3]));
        if ((!records_.empty() && !in_.read(at[1], records_.data(), records_.size())) ||
            (!names_.empty() && !in_.read(at[2], names_.data(), names_.size())) || !in_.read(at[3], nodes_.data(), nodes_.size()))
            return false;
        dctx_ = ZSTD_createDCtx();
        return dctx_ && walk(0, "", 0);
    }
    const std::vector<ZarFile> &files() const { return files_; }
    uint64_t bytes() const { return total_; }

    int read(uint64_t offset, uint8_t *dst, size_t size) {
        while (size > 0) {
            const uint64_t index = offset / kZarBlock;
            const size_t inner = size_t(offset % kZarBlock);
            const int status = load(index);
            if (status != NWC_OK)
                return status;
            const size_t n = std::min(size, kZarBlock - inner);
            std::memcpy(dst, block_.data() + inner, n);
            dst += n;
            size -= n;
            offset += n;
        }
        return NWC_OK;
    }

private:
    bool walk(uint32_t index, const std::string &path, int depth) {
        const uint32_t count = uint32_t(nodes_.size() / kZarNode);
        if (index >= count || depth > 64 || files_.size() > count)
            return false;
        const uint8_t *n = nodes_.data() + size_t(index) * kZarNode;
        if (get32be(n) & 0x80000000u)
            return false;
        const uint32_t start = get32be(n + 4), children = get32be(n + 8);
        if (start > count || children > count - start || (children && start <= index))
            return false;
        for (uint32_t i = start; i < start + children; ++i) {
            const uint8_t *c = nodes_.data() + size_t(i) * kZarNode;
            const uint32_t head = get32be(c);
            size_t name = head & 0x7FFFFFFF;
            if (name >= names_.size())
                return false;
            size_t length = names_[name++];
            if (length & 0x80) {
                if (name >= names_.size())
                    return false;
                length = (length & 0x7F) | size_t(names_[name++]) << 7;
            }
            if (length > names_.size() - name)
                return false;
            const std::string text(reinterpret_cast<const char *>(names_.data() + name), length);
            if (text.empty() || text == "." || text == ".." || text.find('/') != std::string::npos || text.find('\0') != std::string::npos)
                return false;
            ZarFile file;
            file.path = path.empty() ? text : path + "/" + text;
            file.dir = !(head & 0x80000000u);
            if (!file.dir) {
                const uint32_t high = get32be(c + 12);
                file.offset = uint64_t(get32be(c + 4)) | uint64_t(high & 0xFFFF) << 32;
                file.size = uint64_t(get32be(c + 8)) | uint64_t(high >> 16) << 32;
                total_ += file.size;
            }
            files_.push_back(file);
            if (file.dir && !walk(i, file.path, depth + 1))
                return false;
        }
        return true;
    }

    int load(uint64_t index) {
        if (int64_t(index) == cached_)
            return NWC_OK;
        if (index / 16 >= records_.size() / kZarRecord)
            return NWC_VERIFY_FAILED;
        const uint8_t *r = records_.data() + size_t(index / 16) * kZarRecord;
        uint64_t at = get64be(r);
        for (uint64_t i = 0; i < index % 16; ++i)
            at += uint64_t(get16be(r + 8 + i * 2)) + 1;
        const size_t size = size_t(get16be(r + 8 + (index % 16) * 2)) + 1;
        if (at > data_size_ || size > data_size_ - at)
            return NWC_VERIFY_FAILED;
        block_.resize(kZarBlock);
        cached_ = -1;
        if (size == kZarBlock) {
            if (!in_.read(data_ + at, block_.data(), size))
                return NWC_READ_FAILED;
        } else {
            packed_.resize(size);
            if (!in_.read(data_ + at, packed_.data(), size))
                return NWC_READ_FAILED;
            const size_t n = ZSTD_decompressDCtx(dctx_, block_.data(), block_.size(), packed_.data(), size);
            if (ZSTD_isError(n) || n != kZarBlock)
                return NWC_VERIFY_FAILED;
        }
        cached_ = int64_t(index);
        return NWC_OK;
    }

    InputFile in_;
    uint64_t data_ = 0, data_size_ = 0, total_ = 0;
    std::vector<uint8_t> records_, names_, nodes_, block_, packed_;
    std::vector<ZarFile> files_;
    ZSTD_DCtx *dctx_ = nullptr;
    int64_t cached_ = -1;
};

struct ZarNode {
    std::string name;
    int item = -1;
    bool dir = true;
    std::vector<size_t> children;
};

int zar_digest(ZarReader &zar, const std::vector<TreeItem> &items, const std::string &prefix, const std::string &folder, uint8_t digest[32],
               NWCProgress progress, void *user) {
    const auto &files = zar.files();
    std::vector<size_t> order;
    size_t inside = 0;
    for (size_t i = 0; i < files.size(); ++i)
        if (files[i].path.rfind(prefix, 0) == 0) {
            ++inside;
            order.push_back(i);
        }
    if (inside != items.size())
        return NWC_VERIFY_FAILED;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return files[a].path < files[b].path; });
    std::vector<size_t> plan(items.size());
    for (size_t i = 0; i < items.size(); ++i)
        plan[i] = i;
    std::sort(plan.begin(), plan.end(), [&](size_t a, size_t b) { return items[a].rel < items[b].rel; });
    std::vector<uint64_t> offsets(items.size());
    uint64_t total = 0;
    for (size_t i = 0; i < order.size(); ++i) {
        const auto &f = files[order[i]];
        const auto &item = items[plan[i]];
        if (f.path != prefix + item.rel || f.dir != item.dir || f.size != item.size)
            return NWC_VERIFY_FAILED;
        offsets[plan[i]] = f.offset;
        total += item.size;
    }
    std::vector<uint8_t> buffer(1u << 20), disk;
    CC_SHA256_CTX sha;
    CC_SHA256_Init(&sha);
    uint64_t done = 0;
    for (size_t i = 0; i < items.size(); ++i) {
        InputFile in;
        if (!folder.empty() && !items[i].dir) {
            if (!in.open((folder + "/" + items[i].rel).c_str()) || in.size() != items[i].size)
                return NWC_VERIFY_FAILED;
            disk.resize(buffer.size());
        }
        for (uint64_t at = 0; at < items[i].size;) {
            const size_t n = size_t(std::min<uint64_t>(buffer.size(), items[i].size - at));
            const int status = zar.read(offsets[i] + at, buffer.data(), n);
            if (status != NWC_OK)
                return NWC_VERIFY_FAILED;
            if (!folder.empty() && (!in.read(at, disk.data(), n) || std::memcmp(disk.data(), buffer.data(), n) != 0))
                return NWC_VERIFY_FAILED;
            CC_SHA256_Update(&sha, buffer.data(), CC_LONG(n));
            at += n;
            done += n;
            if (progress && !progress(user, done, total))
                return NWC_CANCELED;
        }
    }
    CC_SHA256_Final(digest, &sha);
    return NWC_OK;
}

}

extern "C" int NWCArchiveFolder(const char *folder, const char *root, const char *destination, const NWCOptions *options,
                                NWCProgress progress, void *user, NWCResult *result) {
    std::vector<TreeItem> items;
    int status = scan_tree(folder, "", items);
    if (status != NWC_OK)
        return status;
    const std::string prefix = root ? root : "";
    std::vector<ZarNode> nodes(1);
    size_t top = 0;
    if (!prefix.empty()) {
        nodes.push_back({ prefix, -1, true, {} });
        nodes[0].children.push_back(1);
        top = 1;
    }
    std::vector<std::pair<std::string, size_t>> stack { { "", top } };
    uint64_t data_size = 0;
    std::vector<uint64_t> offsets(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        const auto &item = items[i];
        const size_t slash = item.rel.rfind('/');
        const std::string parent = slash == std::string::npos ? "" : item.rel.substr(0, slash);
        while (stack.back().first != parent) {
            stack.pop_back();
            if (stack.empty())
                return NWC_UNSUPPORTED;
        }
        const std::string name = slash == std::string::npos ? item.rel : item.rel.substr(slash + 1);
        if (name.size() > 0x7FFF || item.size >> 48)
            return NWC_UNSUPPORTED;
        nodes.push_back({ name, int(i), item.dir, {} });
        nodes[stack.back().second].children.push_back(nodes.size() - 1);
        if (item.dir)
            stack.emplace_back(item.rel, nodes.size() - 1);
        offsets[i] = data_size;
        data_size += item.size;
    }
    if (!data_size || data_size >> 48)
        return NWC_UNSUPPORTED;
    for (auto &node : nodes) {
        std::sort(node.children.begin(), node.children.end(), [&](size_t a, size_t b) { return zar_compare(nodes[a].name, nodes[b].name) < 0; });
        for (size_t i = 1; i < node.children.size(); ++i)
            if (zar_compare(nodes[node.children[i - 1]].name, nodes[node.children[i]].name) == 0)
                return NWC_UNSUPPORTED;
    }

    Output out;
    if (out.open(destination) != NWC_OK)
        return out.status();
    CC_SHA256_CTX whole, content;
    CC_SHA256_Init(&whole);
    CC_SHA256_Init(&content);
    const auto emit = [&](const void *data, size_t size) {
        CC_SHA256_Update(&whole, data, CC_LONG(size));
        return out.write(data, size);
    };
    Pipeline p;
    apply_options(p, options, 6);
    p.unit_size = kZarBlock;
    p.units = (data_size + kZarBlock - 1) / kZarBlock;
    p.total_bytes = data_size;
    p.progress = progress;
    p.user = user;
    TreeStream stream(folder, items);
    std::vector<uint8_t> records;
    p.fill = [&](uint64_t index, Unit &u) {
        const size_t want = size_t(std::min<uint64_t>(kZarBlock, data_size - index * kZarBlock));
        size_t got = 0;
        if (stream.read(u.in.data(), want, got) != NWC_OK || got != want)
            return int(NWC_READ_FAILED);
        CC_SHA256_Update(&content, u.in.data(), CC_LONG(got));
        std::memset(u.in.data() + got, 0, kZarBlock - got);
        u.in_len = kZarBlock;
        return int(NWC_OK);
    };
    p.store = [&](uint64_t index, const Unit &u) {
        if (index % 16 == 0) {
            records.resize(records.size() + kZarRecord);
            put64be(records.data() + records.size() - kZarRecord, out.position());
        }
        const size_t size = u.out_len ? u.out_len : u.in_len;
        put16be(records.data() + records.size() - kZarRecord + 8 + (index % 16) * 2, uint16_t(size - 1));
        return emit(u.out_len ? u.out.data() : u.in.data(), size);
    };
    status = p.run();
    if (status != NWC_OK)
        return status;

    uint8_t footer[kZarFooter] = {};
    int section = 0;
    const auto mark = [&](uint64_t start) {
        put64be(footer + section * 16, start);
        put64be(footer + section * 16 + 8, out.position() - start);
        ++section;
    };
    mark(0);
    const uint8_t zero[8] = {};
    if (out.position() % 8)
        emit(zero, size_t(8 - out.position() % 8));
    uint64_t start = out.position();
    emit(records.data(), records.size());
    mark(start);

    std::vector<uint8_t> names;
    std::vector<uint32_t> name_offsets(nodes.size(), 0x7FFFFFFF);
    for (size_t i = 1; i < nodes.size(); ++i) {
        const std::string &name = nodes[i].name;
        name_offsets[i] = uint32_t(names.size());
        if (name.size() >= 0x80) {
            names.push_back(uint8_t(name.size() & 0x7F) | 0x80);
            names.push_back(uint8_t(name.size() >> 7));
        } else {
            names.push_back(uint8_t(name.size()));
        }
        names.insert(names.end(), name.begin(), name.end());
    }
    start = out.position();
    emit(names.data(), names.size());
    mark(start);

    std::vector<size_t> order { 0 };
    std::vector<uint8_t> tree;
    uint32_t next = 1;
    for (size_t i = 0; i < order.size(); ++i) {
        const ZarNode &node = nodes[order[i]];
        uint8_t e[kZarNode] = {};
        put32be(e, name_offsets[order[i]] | (node.dir ? 0 : 0x80000000u));
        if (node.dir) {
            put32be(e + 4, next);
            put32be(e + 8, uint32_t(node.children.size()));
            next += uint32_t(node.children.size());
            order.insert(order.end(), node.children.begin(), node.children.end());
        } else {
            const uint64_t offset = offsets[size_t(node.item)], size = items[size_t(node.item)].size;
            put32be(e + 4, uint32_t(offset));
            put32be(e + 8, uint32_t(size));
            put32be(e + 12, uint32_t(offset >> 32 & 0xFFFF) | uint32_t(size >> 32 & 0xFFFF) << 16);
        }
        tree.insert(tree.end(), e, e + sizeof(e));
    }
    start = out.position();
    emit(tree.data(), tree.size());
    mark(start);
    mark(out.position());
    mark(out.position());
    put64be(footer + 128, out.position() + sizeof(footer));
    put32be(footer + 136, kZarVersion);
    put32be(footer + 140, kZarMagic);
    CC_SHA256_Update(&whole, footer, sizeof(footer));
    CC_SHA256_Final(footer + 96, &whole);
    out.write(footer, sizeof(footer));
    const uint64_t total = out.position();
    if (out.finish() != NWC_OK)
        return out.status();
    if (result) {
        std::memset(result, 0, sizeof(*result));
        result->inputBytes = data_size;
        result->outputBytes = total;
        CC_SHA256_Final(result->digest, &content);
        result->units = uint32_t(items.size());
    }
    return NWC_OK;
}

extern "C" int NWCVerifyArchive(const char *path, const char *folder, const char *root, const NWCResult *expected, NWCProgress progress, void *user) {
    ZarReader zar;
    std::vector<TreeItem> items;
    if (!expected || !zar.open(path) || scan_tree(folder, "", items) != NWC_OK)
        return NWC_VERIFY_FAILED;
    uint8_t digest[32];
    const int status = zar_digest(zar, items, root && *root ? std::string(root) + "/" : "", "", digest, progress, user);
    if (status != NWC_OK)
        return status;
    return std::memcmp(digest, expected->digest, 32) == 0 ? NWC_OK : NWC_VERIFY_FAILED;
}

extern "C" int NWCArchiveInfo(const char *path, char *root, size_t capacity, char *executable, size_t executable_capacity, uint64_t *bytes) {
    ZarReader zar;
    if (!zar.open(path))
        return NWC_READ_FAILED;
    int roots = 0;
    if (root && capacity)
        root[0] = 0;
    if (executable && executable_capacity)
        executable[0] = 0;
    for (const auto &f : zar.files()) {
        if (f.path.find('/') == std::string::npos) {
            if (++roots == 1 && root && f.path.size() < capacity)
                std::memcpy(root, f.path.c_str(), f.path.size() + 1);
            continue;
        }
        const std::string inner = f.path.substr(f.path.find('/') + 1);
        if (!f.dir && executable && inner.size() > 9 && inner.size() < executable_capacity && inner.rfind("code/", 0) == 0 &&
            zar_compare(inner.substr(inner.size() - 4), ".rpx") == 0)
            std::memcpy(executable, inner.c_str(), inner.size() + 1);
    }
    if (bytes)
        *bytes = zar.bytes();
    return roots;
}

extern "C" int NWCExpandArchive(const char *path, const char *root, const char *folder, NWCProgress progress, void *user, NWCResult *result) {
    ZarReader zar;
    if (!zar.open(path))
        return NWC_READ_FAILED;
    if (::mkdir(folder, 0755) != 0 && errno != EEXIST)
        return write_error(errno);
    const std::string prefix = root && *root ? std::string(root) + "/" : "";
    uint64_t total = 0, done = 0;
    for (const auto &f : zar.files())
        if (f.path.rfind(prefix, 0) == 0)
            total += f.size;
    if (!total)
        return NWC_UNSUPPORTED;
    std::vector<uint8_t> buffer(1u << 20);
    for (const auto &f : zar.files()) {
        if (f.path.rfind(prefix, 0) != 0)
            continue;
        const std::string target = std::string(folder) + "/" + f.path.substr(prefix.size());
        if (f.dir) {
            if (::mkdir(target.c_str(), 0755) != 0 && errno != EEXIST)
                return write_error(errno);
            continue;
        }
        Output out;
        if (out.open(target.c_str()) != NWC_OK)
            return out.status();
        for (uint64_t at = 0; at < f.size;) {
            const size_t n = size_t(std::min<uint64_t>(buffer.size(), f.size - at));
            const int status = zar.read(f.offset + at, buffer.data(), n);
            if (status != NWC_OK)
                return status;
            if (out.write(buffer.data(), n) != NWC_OK)
                return out.status();
            at += n;
            done += n;
            if (progress && !progress(user, done, total))
                return NWC_CANCELED;
        }
        if (out.finish() != NWC_OK)
            return out.status();
    }
    if (result) {
        std::memset(result, 0, sizeof(*result));
        result->inputBytes = total;
        result->outputBytes = total;
    }
    return NWC_OK;
}

extern "C" int NWCVerifyExpandedArchive(const char *path, const char *root, const char *folder, NWCProgress progress, void *user) {
    ZarReader zar;
    std::vector<TreeItem> items;
    if (!zar.open(path) || scan_tree(folder, "", items) != NWC_OK)
        return NWC_VERIFY_FAILED;
    uint8_t digest[32];
    return zar_digest(zar, items, root && *root ? std::string(root) + "/" : "", folder, digest, progress, user);
}

extern "C" double NWCFolderRatio(const char *folder) {
    std::vector<TreeItem> items;
    if (scan_tree(folder, "", items) != NWC_OK)
        return 1;
    uint64_t total = 0;
    for (const auto &item : items)
        total += item.size;
    if (!total)
        return 1;
    constexpr uint64_t kSamples = 400;
    const uint64_t step = std::max<uint64_t>(total / kSamples, kZarBlock);
    std::vector<uint8_t> in(kZarBlock), packed(ZSTD_compressBound(kZarBlock));
    uint64_t start = 0, next = step / 2, plain = 0, small = 0;
    for (const auto &item : items) {
        InputFile file;
        while (next < start + item.size) {
            if (!file.size() && !file.open((std::string(folder) + "/" + item.rel).c_str()))
                return 1;
            const uint64_t at = next - start;
            const size_t n = size_t(std::min<uint64_t>(kZarBlock, item.size - at));
            if (!file.read(at, in.data(), n))
                return 1;
            const size_t c = ZSTD_compress(packed.data(), packed.size(), in.data(), n, 3);
            plain += n;
            small += ZSTD_isError(c) ? n : std::min(c, n);
            next += step;
        }
        start += item.size;
    }
    return plain ? double(small) / double(plain) : 1;
}

namespace {

constexpr size_t kRvzHeader1 = 0x48;
constexpr size_t kRvzHeader2 = 0xDC;
constexpr uint32_t kRvzNone = 0;
constexpr uint32_t kRvzZstd = 5;
constexpr uint32_t kRvzListMax = 2 + 3328 * 22;

struct RvzGroup {
    uint32_t offset = 0;
    uint32_t size = 0;
    uint32_t packed = 0;
};

struct RvzImage {
    InputFile in;
    uint8_t h1[kRvzHeader1];
    uint8_t h2[kRvzHeader2];
    uint32_t type = 0, chunk = 0;
    std::vector<uint8_t> partitions, raw;
    std::vector<RvzGroup> groups;
    std::vector<uint32_t> lists;
    ZSTD_DCtx *dctx = nullptr;
    std::vector<uint8_t> scratch;

    ~RvzImage() {
        if (dctx)
            ZSTD_freeDCtx(dctx);
    }

    bool inflate(const std::vector<uint8_t> &from, std::vector<uint8_t> &to, size_t limit) {
        ZSTD_DCtx_reset(dctx, ZSTD_reset_session_only);
        to.resize(std::min<size_t>(limit, 256 * 1024));
        ZSTD_inBuffer src { from.data(), from.size(), 0 };
        size_t made = 0;
        for (;;) {
            ZSTD_outBuffer dst { to.data(), to.size(), made };
            const size_t before_in = src.pos;
            const size_t left = ZSTD_decompressStream(dctx, &dst, &src);
            if (ZSTD_isError(left))
                return false;
            const bool moved = dst.pos != made || src.pos != before_in;
            made = dst.pos;
            if (left == 0)
                break;
            if (made == to.size()) {
                if (to.size() >= limit)
                    return false;
                to.resize(std::min(limit, to.size() * 2));
            } else if (!moved) {
                return false;
            }
        }
        to.resize(made);
        return src.pos == from.size();
    }

    bool table(uint64_t offset, uint32_t size, size_t expected, std::vector<uint8_t> &to) {
        std::vector<uint8_t> packed(size);
        if (offset > in.size() || size > in.size() - offset || (size && !in.read(offset, packed.data(), size)))
            return false;
        if (type == kRvzNone)
            to = std::move(packed);
        else if (!inflate(packed, to, expected + 1))
            return false;
        return to.size() == expected;
    }

    int open(const char *path) {
        if (!in.open(path) || !in.read(0, h1, sizeof(h1)) || std::memcmp(h1, "RVZ\1", 4) != 0)
            return NWC_UNSUPPORTED;
        uint8_t digest[20];
        CC_SHA1(h1, 0x34, digest);
        if (std::memcmp(digest, h1 + 0x34, 20) != 0 || get64be(h1 + 0x2C) != in.size() || get32be(h1 + 0x0C) != kRvzHeader2 ||
            !in.read(kRvzHeader1, h2, sizeof(h2)))
            return NWC_UNSUPPORTED;
        CC_SHA1(h2, sizeof(h2), digest);
        type = get32be(h2 + 4);
        chunk = get32be(h2 + 0x0C);
        if (std::memcmp(digest, h1 + 0x10, 20) != 0 || (type != kRvzNone && type != kRvzZstd) || chunk < 0x8000 || chunk > 64u << 20 ||
            get32be(h2 + 0x94) != 0x30)
            return NWC_UNSUPPORTED;
        dctx = ZSTD_createDCtx();
        if (!dctx)
            return NWC_NO_MEMORY;
        const uint32_t parts = get32be(h2 + 0x90), raws = get32be(h2 + 0xB4), count = get32be(h2 + 0xC4);
        if (parts > 4096 || raws > 1u << 20 || count > 1u << 24)
            return NWC_UNSUPPORTED;
        partitions.resize(size_t(parts) * 0x30);
        if (!partitions.empty() && !in.read(get64be(h2 + 0x98), partitions.data(), partitions.size()))
            return NWC_READ_FAILED;
        CC_SHA1(partitions.data(), CC_LONG(partitions.size()), digest);
        if (std::memcmp(digest, h2 + 0xA0, 20) != 0)
            return NWC_VERIFY_FAILED;
        std::vector<uint8_t> entries;
        if (!table(get64be(h2 + 0xB8), get32be(h2 + 0xC0), size_t(raws) * 0x18, raw) ||
            !table(get64be(h2 + 0xC8), get32be(h2 + 0xD0), size_t(count) * 12, entries))
            return NWC_VERIFY_FAILED;
        groups.resize(count);
        for (size_t i = 0; i < count; ++i)
            groups[i] = { get32be(entries.data() + i * 12), get32be(entries.data() + i * 12 + 4), get32be(entries.data() + i * 12 + 8) };
        lists.assign(count, 0);
        const uint32_t each = std::max<uint32_t>(1, chunk / 0x200000);
        for (size_t i = 0; i < parts; ++i)
            for (int j = 0; j < 2; ++j) {
                const uint8_t *e = partitions.data() + i * 0x30 + 16 + j * 16;
                const uint64_t first = get32be(e + 8), number = get32be(e + 12);
                if (first + number > count)
                    return NWC_UNSUPPORTED;
                for (uint64_t g = first; g < first + number; ++g)
                    lists[size_t(g)] = each;
            }
        return NWC_OK;
    }

    static bool lists_size(const std::vector<uint8_t> &data, uint32_t lists, size_t &size) {
        size = 0;
        for (uint32_t i = 0; i < lists; ++i) {
            if (size + 2 > data.size())
                return false;
            size += 2 + size_t(get16be(data.data() + size)) * 22;
            if (size > data.size())
                return false;
        }
        return true;
    }

    size_t limit(size_t index) const { return size_t(chunk) + size_t(chunk) / 2 + size_t(lists[index]) * kRvzListMax + 4096; }

    int load(size_t index, std::vector<uint8_t> &to, size_t &head) {
        const RvzGroup &g = groups[index];
        const uint64_t at = uint64_t(g.offset) << 2;
        const uint32_t size = g.size & 0x7FFFFFFF;
        const bool packed = type == kRvzZstd && (g.size & 0x80000000u);
        if (at > in.size() || size > in.size() - at || size > limit(index))
            return NWC_VERIFY_FAILED;
        std::vector<uint8_t> &stored = packed ? scratch : to;
        stored.resize(size);
        if (!in.read(at, stored.data(), size))
            return NWC_READ_FAILED;
        if (packed && !inflate(scratch, to, limit(index)))
            return NWC_VERIFY_FAILED;
        if (!lists_size(to, lists[index], head))
            return NWC_VERIFY_FAILED;
        if (!packed && lists[index]) {
            const size_t padded = (head + 3) & ~size_t(3);
            if (padded > to.size())
                return NWC_VERIFY_FAILED;
            to.erase(to.begin() + long(head), to.begin() + long(padded));
        }
        return NWC_OK;
    }
};

struct RvzFirst {
    std::vector<size_t> first;
    std::vector<size_t> unique;
    explicit RvzFirst(const RvzImage &image) : first(image.groups.size(), SIZE_MAX) {
        std::vector<size_t> order;
        for (size_t i = 0; i < image.groups.size(); ++i)
            if (image.groups[i].size & 0x7FFFFFFF)
                order.push_back(i);
        const auto same = [&](size_t a, size_t b) {
            return image.groups[a].offset == image.groups[b].offset && image.lists[a] == image.lists[b] &&
                   image.groups[a].size == image.groups[b].size && image.groups[a].packed == image.groups[b].packed;
        };
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            const auto &x = image.groups[a], &y = image.groups[b];
            return std::tie(x.offset, image.lists[a], x.size, x.packed, a) < std::tie(y.offset, image.lists[b], y.size, y.packed, b);
        });
        for (size_t i = 0; i < order.size(); ++i)
            first[order[i]] = i && same(order[i - 1], order[i]) ? first[order[i - 1]] : order[i];
        for (size_t i = 0; i < first.size(); ++i)
            if (first[i] == i)
                unique.push_back(i);
    }
};

void rvz_hash(CC_SHA256_CTX &sha, size_t index, const RvzGroup &group, const uint8_t *data, size_t size) {
    uint8_t key[16];
    put64le(key, index);
    put32le(key + 8, group.packed);
    put32le(key + 12, uint32_t(size));
    CC_SHA256_Update(&sha, key, sizeof(key));
    CC_SHA256_Update(&sha, data, CC_LONG(size));
}

void rvz_hash_tables(CC_SHA256_CTX &sha, const RvzImage &image, const RvzFirst &map) {
    CC_SHA256_Update(&sha, image.h1 + 0x24, 8);
    CC_SHA256_Update(&sha, image.h2 + 0x0C, 0x84);
    CC_SHA256_Update(&sha, image.partitions.data(), CC_LONG(image.partitions.size()));
    CC_SHA256_Update(&sha, image.raw.data(), CC_LONG(image.raw.size()));
    for (const size_t f : map.first) {
        uint8_t value[8];
        put64le(value, f);
        CC_SHA256_Update(&sha, value, sizeof(value));
    }
}

}

extern "C" int NWCRvzState(const char *path, uint64_t *disc_bytes) {
    InputFile in;
    uint8_t h[kRvzHeader1 + 8];
    if (!path || !in.open(path) || !in.read(0, h, sizeof(h)) || std::memcmp(h, "RVZ\1", 4) != 0)
        return -1;
    const uint32_t type = get32be(h + kRvzHeader1 + 4);
    if (disc_bytes)
        *disc_bytes = get64be(h + 0x24);
    return type == kRvzNone ? 0 : type == kRvzZstd ? 1 : 2;
}

extern "C" int NWCRepackRvz(const char *source, const char *destination, int compress, const NWCOptions *options, NWCProgress progress, void *user,
                            NWCResult *result) {
    RvzImage image;
    int status = image.open(source);
    if (status != NWC_OK)
        return status;
    if ((image.type == kRvzZstd) == (compress != 0))
        return NWC_UNSUPPORTED;
    const RvzFirst map(image);
    Output out;
    if (out.open(destination) != NWC_OK)
        return out.status();
    std::vector<uint8_t> blank(kRvzHeader1 + kRvzHeader2);
    out.write(blank.data(), blank.size());
    const uint64_t partition_offset = out.position();
    out.write(image.partitions.data(), image.partitions.size());
    const uint8_t zero[4] = {};
    const auto align = [&] {
        if (out.position() % 4)
            out.write(zero, size_t(4 - out.position() % 4));
    };
    CC_SHA256_CTX sha;
    CC_SHA256_Init(&sha);
    rvz_hash_tables(sha, image, map);

    std::vector<RvzGroup> made(image.groups.size());
    uint64_t total = 0;
    size_t largest = 0;
    for (const size_t i : map.unique) {
        const uint32_t size = image.groups[i].size & 0x7FFFFFFF;
        total += size;
        largest = std::max<size_t>(largest, size);
    }
    const auto place = [&](size_t index, uint32_t size, bool packed) {
        if (out.position() >> 34)
            return false;
        made[index] = { uint32_t(out.position() >> 2), size | (packed ? 0x80000000u : 0), image.groups[index].packed };
        return true;
    };
    std::vector<uint8_t> data;
    size_t head = 0;
    if (compress) {
        Pipeline p;
        apply_options(p, options, 5);
        p.unit_size = largest + 4;
        p.units = map.unique.size();
        p.total_bytes = total;
        p.progress = progress;
        p.user = user;
        p.fill = [&](uint64_t index, Unit &u) {
            const size_t group = map.unique[size_t(index)];
            const int s = image.load(group, data, head);
            if (s != NWC_OK)
                return s;
            rvz_hash(sha, group, image.groups[group], data.data(), data.size());
            std::memcpy(u.in.data(), data.data(), data.size());
            u.in_len = data.size();
            return int(NWC_OK);
        };
        p.store = [&](uint64_t index, const Unit &u) {
            const size_t group = map.unique[size_t(index)];
            align();
            if (u.out_len) {
                if (!place(group, uint32_t(u.out_len), true))
                    return int(NWC_UNSUPPORTED);
                return out.write(u.out.data(), u.out_len);
            }
            const std::vector<uint8_t> copy(u.in.begin(), u.in.begin() + long(u.in_len));
            size_t lists = 0;
            if (!RvzImage::lists_size(copy, image.lists[group], lists))
                return int(NWC_VERIFY_FAILED);
            const size_t pad = image.lists[group] ? (4 - lists % 4) % 4 : 0;
            if (!place(group, uint32_t(u.in_len + pad), false))
                return int(NWC_UNSUPPORTED);
            out.write(copy.data(), lists);
            out.write(zero, pad);
            return out.write(copy.data() + lists, copy.size() - lists);
        };
        status = p.run();
    } else {
        uint64_t done = 0;
        size_t number = 0;
        for (const size_t group : map.unique) {
            status = image.load(group, data, head);
            if (status != NWC_OK)
                break;
            rvz_hash(sha, group, image.groups[group], data.data(), data.size());
            align();
            const size_t pad = image.lists[group] ? (4 - head % 4) % 4 : 0;
            if (!place(group, uint32_t(data.size() + pad), false)) {
                status = NWC_UNSUPPORTED;
                break;
            }
            out.write(data.data(), head);
            out.write(zero, pad);
            status = out.write(data.data() + head, data.size() - head);
            if (status != NWC_OK)
                break;
            done += image.groups[group].size & 0x7FFFFFFF;
            if (progress && ++number % 32 == 0 && !progress(user, done, total)) {
                status = NWC_CANCELED;
                break;
            }
        }
    }
    if (status != NWC_OK)
        return status;

    std::vector<uint8_t> entries(made.size() * 12);
    for (size_t i = 0; i < made.size(); ++i) {
        const RvzGroup g = map.first[i] == SIZE_MAX ? image.groups[i] : made[map.first[i]];
        put32be(entries.data() + i * 12, g.offset);
        put32be(entries.data() + i * 12 + 4, g.size);
        put32be(entries.data() + i * 12 + 8, g.packed);
    }
    std::vector<uint8_t> raw = image.raw;
    if (compress) {
        for (auto *table : { &raw, &entries }) {
            std::vector<uint8_t> packed(ZSTD_compressBound(table->size()));
            const size_t n = ZSTD_compress(packed.data(), packed.size(), table->data(), table->size(), 9);
            if (ZSTD_isError(n))
                return NWC_NO_MEMORY;
            packed.resize(n);
            *table = std::move(packed);
        }
    }
    align();
    const uint64_t raw_offset = out.position();
    out.write(raw.data(), raw.size());
    align();
    const uint64_t entries_offset = out.position();
    out.write(entries.data(), entries.size());
    if (out.status() != NWC_OK)
        return out.status();
    const uint64_t size = out.position();

    uint8_t h1[kRvzHeader1], h2[kRvzHeader2];
    std::memcpy(h1, image.h1, sizeof(h1));
    std::memcpy(h2, image.h2, sizeof(h2));
    put32be(h2 + 4, compress ? kRvzZstd : kRvzNone);
    put32be(h2 + 8, compress ? 5 : 0);
    put64be(h2 + 0x98, partition_offset);
    put64be(h2 + 0xB8, raw_offset);
    put32be(h2 + 0xC0, uint32_t(raw.size()));
    put64be(h2 + 0xC8, entries_offset);
    put32be(h2 + 0xD0, uint32_t(entries.size()));
    std::memset(h2 + 0xD4, 0, 8);
    CC_SHA1(h2, sizeof(h2), h1 + 0x10);
    put64be(h1 + 0x2C, size);
    CC_SHA1(h1, 0x34, h1 + 0x34);
    if (out.write_at(0, h1, sizeof(h1)) != NWC_OK || out.write_at(sizeof(h1), h2, sizeof(h2)) != NWC_OK || out.finish() != NWC_OK)
        return out.status();
    if (result) {
        std::memset(result, 0, sizeof(*result));
        result->inputBytes = image.in.size();
        result->outputBytes = size;
        CC_SHA256_Final(result->digest, &sha);
        result->units = uint32_t(map.unique.size());
    }
    return NWC_OK;
}

extern "C" int NWCVerifyRvz(const char *path, const NWCResult *expected, NWCProgress progress, void *user) {
    RvzImage image;
    if (!expected || image.open(path) != NWC_OK || image.in.size() != expected->outputBytes)
        return NWC_VERIFY_FAILED;
    const RvzFirst map(image);
    CC_SHA256_CTX sha;
    CC_SHA256_Init(&sha);
    rvz_hash_tables(sha, image, map);
    std::vector<uint8_t> data;
    size_t head = 0, number = 0;
    for (const size_t group : map.unique) {
        if (image.load(group, data, head) != NWC_OK)
            return NWC_VERIFY_FAILED;
        rvz_hash(sha, group, image.groups[group], data.data(), data.size());
        if (progress && ++number % 32 == 0 && !progress(user, number, map.unique.size()))
            return NWC_CANCELED;
    }
    uint8_t digest[32];
    CC_SHA256_Final(digest, &sha);
    return std::memcmp(digest, expected->digest, 32) == 0 ? NWC_OK : NWC_VERIFY_FAILED;
}
