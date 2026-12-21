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
    if (std::memcmp(magic, "ZNUP", 4) == 0) {
        ZnupLayout layout;
        return znup_layout(in, layout) ? layout.original : 0;
    }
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
    } else if (std::memcmp(magic, "Z3DS", 4) == 0 || std::memcmp(magic, "ZNUP", 4) == 0) {
        const bool znup = magic[0] == 'Z' && magic[1] == 'N';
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
