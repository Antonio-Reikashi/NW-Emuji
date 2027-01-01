// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <bit>
#include <cerrno>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <pthread.h>
#include <sys/qos.h>
#endif

#include <zstd.h>

#include "common/digest.h"
#include "core/file_sys/nup_compressed.h"
#include "core/file_sys/vfs/vfs.h"

namespace FileSys::Nup {
namespace {

constexpr std::array<u8, 4> Signature{'Z', 'N', 'U', 'P'};
constexpr u16 FormatVersion = 1;
constexpr u64 HeaderSize = 0x60;
constexpr u32 FrameMagic = 0xFD2FB528;
constexpr u32 SeekTableMagic = 0x184D2A5E;
constexpr u32 SeekFooterMagic = 0x8F92EAB1;
constexpr u64 SeekFooterSize = 9;
constexpr u32 MinBlockSize = 64 * 1024;
constexpr u32 MaxBlockSize = 4 * 1024 * 1024;
constexpr u32 MaxRawBlock = 128 * 1024;
constexpr std::size_t CachedBlocks = 8;
constexpr u32 MinSavingShift = 6;

constexpr u32 FlagRawFramesInPlace = 1u << 0;

using Digest = std::array<u8, 32>;

std::size_t RawHeaderSize(u64 size) {
    return 4 + 1 + (size < 256 ? 1 : size < 65536 + 256 ? 2 : 4);
}

std::size_t RawFrameSize(u64 size) {
    return RawHeaderSize(size) + std::size_t((size + MaxRawBlock - 1) / MaxRawBlock) * 3 +
           std::size_t(size);
}

void Put16(u8* p, u16 v) {
    p[0] = u8(v);
    p[1] = u8(v >> 8);
}
void Put32(u8* p, u32 v) {
    for (int i = 0; i < 4; ++i) {
        p[i] = u8(v >> (8 * i));
    }
}
void Put64(u8* p, u64 v) {
    for (int i = 0; i < 8; ++i) {
        p[i] = u8(v >> (8 * i));
    }
}
u16 Get16(const u8* p) {
    return u16(p[0] | p[1] << 8);
}
u32 Get32(const u8* p) {
    return u32(p[0]) | u32(p[1]) << 8 | u32(p[2]) << 16 | u32(p[3]) << 24;
}
u64 Get64(const u8* p) {
    return u64(Get32(p)) | u64(Get32(p + 4)) << 32;
}

bool PreadAll(int fd, void* dst, std::size_t size, u64 offset) {
    auto* out = static_cast<u8*>(dst);
    while (size > 0) {
        const ssize_t n = ::pread(fd, out, size, off_t(offset));
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        out += n;
        size -= std::size_t(n);
        offset += u64(n);
    }
    return true;
}

PackStatus WriteError(int err) {
    return err == ENOSPC || err == EDQUOT ? PackStatus::NoSpace : PackStatus::WriteFailed;
}

class FileDescriptor {
public:
    FileDescriptor() = default;
    explicit FileDescriptor(int fd_) : fd{fd_} {}
    ~FileDescriptor() {
        Reset();
    }
    FileDescriptor(const FileDescriptor&) = delete;
    FileDescriptor& operator=(const FileDescriptor&) = delete;
    FileDescriptor(FileDescriptor&& other) noexcept : fd{other.Release()} {}
    FileDescriptor& operator=(FileDescriptor&& other) noexcept {
        if (this != &other) {
            Reset();
            fd = other.Release();
        }
        return *this;
    }

    int Get() const {
        return fd;
    }
    int Release() {
        return std::exchange(fd, -1);
    }
    void Reset() {
        if (fd >= 0) {
            ::close(fd);
        }
        fd = -1;
    }

private:
    int fd = -1;
};

class Reader {
public:
    explicit Reader(VirtualFile file_) : file{std::move(file_)}, size{file->GetSize()} {
        const auto path = file->GetFullPath();
        if (path.empty()) {
            return;
        }
        FileDescriptor candidate{::open(path.c_str(), O_RDONLY | O_CLOEXEC)};
        struct stat st{};
        if (candidate.Get() >= 0 && ::fstat(candidate.Get(), &st) == 0 && S_ISREG(st.st_mode) &&
            u64(st.st_size) == size) {
            fd = candidate.Release();
        }
    }
    explicit Reader(int fd_, u64 size_) : size{size_}, fd{fd_} {}
    ~Reader() {
        if (fd >= 0) {
            ::close(fd);
        }
    }
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    u64 Size() const {
        return size;
    }

    bool Read(void* out, std::size_t length, u64 offset) const {
        if (offset > size || length > size - offset) {
            return false;
        }
        if (fd >= 0) {
            return PreadAll(fd, out, length, offset);
        }
        return file->Read(static_cast<u8*>(out), length, offset) == length;
    }

private:
    VirtualFile file;
    u64 size;
    int fd = -1;
};

struct Layout {
    u32 block_size{};
    u32 block_count{};
    u64 content_size{};
    u64 stream_offset{};
    u64 stream_size{};
    Digest digest{};
    u32 flags{};
    std::vector<u64> frame_offsets;

    bool IsRawFrame(u32 index) const {
        return (flags & FlagRawFramesInPlace) &&
               frame_offsets[index + 1] - frame_offsets[index] == RawFrameSize(BlockLength(index));
    }

    u32 BlockLength(u32 index) const {
        return index + 1 < block_count ? block_size
                                       : u32(content_size - u64(block_size) * (block_count - 1));
    }
};

std::optional<Layout> ParseLayout(const Reader& reader, std::string* error) {
    const auto fail = [&](const char* reason) -> std::optional<Layout> {
        if (error) {
            *error = reason;
        }
        return std::nullopt;
    };
    std::array<u8, HeaderSize> h{};
    if (!reader.Read(h.data(), h.size(), 0)) {
        return fail("file too short for a compressed container header");
    }
    if (!std::equal(Signature.begin(), Signature.end(), h.begin())) {
        return fail("not a compressed container");
    }
    if (Get16(&h[4]) != FormatVersion || Get16(&h[6]) != HeaderSize) {
        return fail("unknown compressed container version");
    }
    if ((Get32(&h[0x48]) & ~FlagRawFramesInPlace) != 0 ||
        std::any_of(h.begin() + 0x4C, h.end(), [](u8 b) { return b != 0; })) {
        return fail("compressed container reserved bytes are not zero");
    }
    Layout l;
    l.block_size = Get32(&h[0x08]);
    l.block_count = Get32(&h[0x0C]);
    l.content_size = Get64(&h[0x10]);
    l.stream_offset = Get64(&h[0x18]);
    l.stream_size = Get64(&h[0x20]);
    std::memcpy(l.digest.data(), &h[0x28], l.digest.size());
    l.flags = Get32(&h[0x48]);

    if (!std::has_single_bit(l.block_size) || l.block_size < MinBlockSize ||
        l.block_size > MaxBlockSize) {
        return fail("bad block size");
    }
    if (l.content_size == 0 ||
        l.block_count != (l.content_size + l.block_size - 1) / l.block_size) {
        return fail("block count does not match the content size");
    }
    if (l.stream_offset != HeaderSize || l.stream_size > reader.Size() ||
        reader.Size() - l.stream_size != l.stream_offset) {
        return fail("frame stream does not fill the file");
    }

    const u64 end = reader.Size();
    std::array<u8, SeekFooterSize> footer{};
    if (l.stream_size < SeekFooterSize + 8 ||
        !reader.Read(footer.data(), footer.size(), end - SeekFooterSize) ||
        Get32(&footer[5]) != SeekFooterMagic) {
        return fail("seek table footer missing");
    }
    const u32 frames = Get32(&footer[0]);
    const u8 descriptor = footer[4];
    if ((descriptor & 0x7F) != 0) {
        return fail("unknown seek table descriptor");
    }
    if (frames != l.block_count) {
        return fail("seek table does not list every block");
    }
    const u64 entry_size = (descriptor & 0x80) ? 12 : 8;
    const u64 table_size = u64(frames) * entry_size;
    if (l.stream_size - SeekFooterSize - 8 < table_size) {
        return fail("seek table larger than the stream");
    }
    const u64 table_frame = end - SeekFooterSize - table_size - 8;
    std::array<u8, 8> table_header{};
    if (!reader.Read(table_header.data(), table_header.size(), table_frame) ||
        Get32(&table_header[0]) != SeekTableMagic ||
        Get32(&table_header[4]) != table_size + SeekFooterSize) {
        return fail("seek table frame header missing");
    }
    std::vector<u8> table(table_size);
    if (!reader.Read(table.data(), table.size(), table_frame + 8)) {
        return fail("cannot read the seek table");
    }
    l.frame_offsets.resize(std::size_t(frames) + 1);
    u64 offset = l.stream_offset;
    for (u32 i = 0; i < frames; ++i) {
        const u8* e = table.data() + std::size_t(i) * entry_size;
        const u32 stored = Get32(e);
        const u32 original = Get32(e + 4);
        if (original != l.BlockLength(i)) {
            return fail("seek table block sizes do not match the header");
        }
        if (stored == 0 || stored > ZSTD_compressBound(original) || stored > table_frame - offset) {
            return fail("seek table frame sizes out of range");
        }
        l.frame_offsets[i] = offset;
        offset += stored;
    }
    if (offset != table_frame) {
        return fail("seek table frame sizes do not add up");
    }
    l.frame_offsets[frames] = offset;
    return l;
}

struct DCtxDeleter {
    void operator()(ZSTD_DCtx* ctx) const {
        ZSTD_freeDCtx(ctx);
    }
};
struct CCtxDeleter {
    void operator()(ZSTD_CCtx* ctx) const {
        ZSTD_freeCCtx(ctx);
    }
};

struct ThreadDecoder {
    std::unique_ptr<ZSTD_DCtx, DCtxDeleter> ctx{ZSTD_createDCtx()};
    std::vector<u8> input;
};

ThreadDecoder& Decoder() {
    thread_local ThreadDecoder decoder;
    return decoder;
}

bool DecodeBlock(const Reader& reader, const Layout& l, u32 index, u8* out) {
    auto& d = Decoder();
    if (!d.ctx) {
        return false;
    }
    const u64 stored = l.frame_offsets[index + 1] - l.frame_offsets[index];
    d.input.resize(std::size_t(stored));
    if (!reader.Read(d.input.data(), d.input.size(), l.frame_offsets[index])) {
        return false;
    }
    const std::size_t length = l.BlockLength(index);
    const std::size_t n = ZSTD_decompressDCtx(d.ctx.get(), out, length, d.input.data(), d.input.size());
    return !ZSTD_isError(n) && n == length;
}

bool ReadRawRange(const Reader& reader, const Layout& l, u32 index, u32 within, std::size_t length,
                  u8* out) {
    const u64 frame = l.frame_offsets[index] + RawHeaderSize(l.BlockLength(index));
    while (length > 0) {
        const u32 chunk = within / MaxRawBlock;
        const u32 in_chunk = within % MaxRawBlock;
        const std::size_t n = std::min<std::size_t>(MaxRawBlock - in_chunk, length);
        if (!reader.Read(out, n, frame + u64(chunk) * (MaxRawBlock + 3) + 3 + in_chunk)) {
            return false;
        }
        out += n;
        within += u32(n);
        length -= n;
    }
    return true;
}

class CompressedFile final : public VfsFile {
public:
    CompressedFile(VirtualFile file_, std::unique_ptr<Reader> reader_, Layout layout_)
        : file{std::move(file_)}, reader{std::move(reader_)}, layout{std::move(layout_)} {}

    std::string GetName() const override {
        return file->GetName();
    }
    std::string GetFullPath() const override {
        return {};
    }
    std::size_t GetSize() const override {
        return std::size_t(layout.content_size);
    }
    bool Resize(std::size_t) override {
        return false;
    }
    VirtualDir GetContainingDirectory() const override {
        return file->GetContainingDirectory();
    }
    bool IsWritable() const override {
        return false;
    }
    bool IsReadable() const override {
        return true;
    }
    std::size_t Write(const u8*, std::size_t, std::size_t) override {
        return 0;
    }
    bool Rename(std::string_view) override {
        return false;
    }

    std::size_t Read(u8* data, std::size_t length, std::size_t offset) const override {
        if (offset >= layout.content_size) {
            return 0;
        }
        length = std::size_t(std::min<u64>(length, layout.content_size - offset));
        std::size_t done = 0;
        while (done < length) {
            const u64 position = offset + done;
            const u32 index = u32(position / layout.block_size);
            const u32 within = u32(position % layout.block_size);
            const u32 block_length = layout.BlockLength(index);
            const std::size_t n = std::min<std::size_t>(block_length - within, length - done);
            if (layout.IsRawFrame(index)) {
                if (!ReadRawRange(*reader, layout, index, within, n, data + done)) {
                    break;
                }
            } else if (within == 0 && n == block_length) {
                if (!DecodeBlock(*reader, layout, index, data + done)) {
                    break;
                }
            } else {
                const auto block = CachedBlock(index);
                if (!block) {
                    break;
                }
                std::memcpy(data + done, block->data() + within, n);
            }
            done += n;
        }
        return done;
    }

private:
    struct Slot {
        u32 index = 0;
        u64 last_use = 0;
        std::shared_ptr<const std::vector<u8>> data;
    };

    std::shared_ptr<const std::vector<u8>> CachedBlock(u32 index) const {
        {
            std::scoped_lock lk{cache_lock};
            for (auto& slot : cache) {
                if (slot.data && slot.index == index) {
                    slot.last_use = ++clock;
                    return slot.data;
                }
            }
        }
        auto block = std::make_shared<std::vector<u8>>(layout.BlockLength(index));
        if (!DecodeBlock(*reader, layout, index, block->data())) {
            return nullptr;
        }
        std::scoped_lock lk{cache_lock};
        auto victim = std::min_element(cache.begin(), cache.end(), [](const Slot& a, const Slot& b) {
            return a.last_use < b.last_use;
        });
        *victim = Slot{index, ++clock, block};
        return block;
    }

    VirtualFile file;
    std::unique_ptr<Reader> reader;
    Layout layout;
    mutable std::mutex cache_lock;
    mutable std::array<Slot, CachedBlocks> cache{};
    mutable u64 clock = 0;
};

std::size_t RawFrame(std::span<const u8> data, u8* out) {
    std::size_t p = 0;
    Put32(out, FrameMagic);
    p += 4;
    const u64 size = data.size();
    if (size < 256) {
        out[p++] = 0x20;
        out[p++] = u8(size);
    } else if (size < 65536 + 256) {
        out[p++] = 0x60;
        Put16(out + p, u16(size - 256));
        p += 2;
    } else {
        out[p++] = 0xA0;
        Put32(out + p, u32(size));
        p += 4;
    }
    std::size_t done = 0;
    do {
        const std::size_t n = std::min<std::size_t>(MaxRawBlock, data.size() - done);
        const bool last = done + n == data.size();
        const u32 block_header = (last ? 1u : 0u) | u32(n) << 3;
        out[p++] = u8(block_header);
        out[p++] = u8(block_header >> 8);
        out[p++] = u8(block_header >> 16);
        std::memcpy(out + p, data.data() + done, n);
        p += n;
        done += n;
    } while (done < data.size());
    return p;
}


bool ValidOptions(const PackOptions& o) {
    return std::has_single_bit(o.block_size) && o.block_size >= MinBlockSize &&
           o.block_size <= MaxBlockSize;
}

class BlockCoder {
public:
    explicit BlockCoder(const PackOptions& options) : ctx{ZSTD_createCCtx()} {
        if (ctx) {
            ZSTD_CCtx_setParameter(ctx.get(), ZSTD_c_compressionLevel,
                                   std::clamp(options.level, 1, ZSTD_maxCLevel()));
            ZSTD_CCtx_setParameter(ctx.get(), ZSTD_c_contentSizeFlag, 1);
            ZSTD_CCtx_setParameter(ctx.get(), ZSTD_c_checksumFlag, 0);
        }
    }
    bool Valid() const {
        return ctx != nullptr;
    }
    static std::size_t Bound(std::size_t size) {
        return std::max(ZSTD_compressBound(size), RawFrameSize(size));
    }
    std::size_t Encode(std::span<const u8> in, u8* out, std::size_t capacity) {
        const std::size_t n = ZSTD_compress2(ctx.get(), out, capacity, in.data(), in.size());
        if (!ZSTD_isError(n) && n <= in.size() - (in.size() >> MinSavingShift) &&
            n != RawFrameSize(in.size())) {
            return n;
        }
        return RawFrame(in, out);
    }

private:
    std::unique_ptr<ZSTD_CCtx, CCtxDeleter> ctx;
};

class Output {
public:
    PackStatus Open(const std::string& path) {
        fd.Reset();
        const int f = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (f < 0) {
            return WriteError(errno);
        }
        fd = FileDescriptor{f};
        position = 0;
        return PackStatus::Ok;
    }
    PackStatus Write(const u8* data, std::size_t size) {
        while (size > 0) {
            const ssize_t n = ::write(fd.Get(), data, size);
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n <= 0) {
                return WriteError(n < 0 ? errno : ENOSPC);
            }
            data += n;
            size -= std::size_t(n);
            position += u64(n);
        }
        return PackStatus::Ok;
    }
    PackStatus WriteAt(u64 offset, const u8* data, std::size_t size) {
        while (size > 0) {
            const ssize_t n = ::pwrite(fd.Get(), data, size, off_t(offset));
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n <= 0) {
                return WriteError(n < 0 ? errno : ENOSPC);
            }
            data += n;
            size -= std::size_t(n);
            offset += u64(n);
        }
        return PackStatus::Ok;
    }
    PackStatus Finish() {
#if defined(__APPLE__)
        if (::fcntl(fd.Get(), F_FULLFSYNC) != 0 && ::fsync(fd.Get()) != 0) {
            return WriteError(errno);
        }
#else
        if (::fsync(fd.Get()) != 0) {
            return WriteError(errno);
        }
#endif
        if (::close(fd.Release()) != 0) {
            return WriteError(errno);
        }
        return PackStatus::Ok;
    }
    u64 Position() const {
        return position;
    }

private:
    FileDescriptor fd;
    u64 position = 0;
};

std::optional<u64> OpenSource(const std::string& source, FileDescriptor& fd, PackStatus& status) {
    fd = FileDescriptor{::open(source.c_str(), O_RDONLY | O_CLOEXEC)};
    struct stat st{};
    if (fd.Get() < 0 || ::fstat(fd.Get(), &st) != 0 || !S_ISREG(st.st_mode)) {
        status = PackStatus::ReadFailed;
        return std::nullopt;
    }
    std::array<u8, 4> magic{};
    if (st.st_size < 0x80 || !PreadAll(fd.Get(), magic.data(), magic.size(), 0) ||
        magic != std::array<u8, 4>{'N', 'U', 'P', 1}) {
        status = PackStatus::Unsupported;
        return std::nullopt;
    }
    return u64(st.st_size);
}

void AdoptCallerQos([[maybe_unused]] int qos) {
#if defined(__APPLE__)
    pthread_set_qos_class_self_np(qos_class_t(qos), 0);
#endif
}

int CallerQos() {
#if defined(__APPLE__)
    return int(qos_class_self());
#else
    return 0;
#endif
}

}

bool HasCompressedSignature(const VirtualFile& file) {
    std::array<u8, 4> magic{};
    return file && file->GetSize() >= HeaderSize &&
           file->Read(magic.data(), magic.size(), 0) == magic.size() && magic == Signature;
}

VirtualFile OpenCompressed(VirtualFile file, std::string* error) {
    if (!file) {
        if (error) {
            *error = "no file";
        }
        return nullptr;
    }
    auto reader = std::make_unique<Reader>(file);
    auto layout = ParseLayout(*reader, error);
    if (!layout) {
        return nullptr;
    }
    return std::make_shared<CompressedFile>(std::move(file), std::move(reader), std::move(*layout));
}

PackStatus Compress(const std::string& source, const std::string& destination,
                    const PackOptions& options, const PackProgress& progress, PackResult* result) {
    if (!ValidOptions(options)) {
        return PackStatus::Unsupported;
    }
    FileDescriptor in;
    PackStatus status = PackStatus::Ok;
    const auto size = OpenSource(source, in, status);
    if (!size) {
        return status;
    }
    const u32 block = options.block_size;
    const u64 blocks = (*size + block - 1) / block;
    if (blocks > 0xFFFFFFFFu) {
        return PackStatus::Unsupported;
    }

    Output out;
    if ((status = out.Open(destination)) != PackStatus::Ok) {
        return status;
    }
    std::array<u8, HeaderSize> header{};
    if ((status = out.Write(header.data(), header.size())) != PackStatus::Ok) {
        return status;
    }

    const int workers = std::clamp(options.threads, 1, 8);
    const std::size_t batch = std::size_t(workers) * 16;
    struct Unit {
        std::vector<u8> in;
        std::vector<u8> out;
        std::size_t in_length = 0;
        std::size_t out_length = 0;
    };
    std::vector<Unit> units(batch);
    for (auto& u : units) {
        u.in.resize(block);
        u.out.resize(BlockCoder::Bound(block));
    }
    std::vector<std::unique_ptr<BlockCoder>> coders;
    for (int i = 0; i < workers; ++i) {
        coders.push_back(std::make_unique<BlockCoder>(options));
        if (!coders.back()->Valid()) {
            return PackStatus::NoMemory;
        }
    }
    const int qos = CallerQos();
    Common::Digest::Sha256Stream hasher;
    std::vector<u8> table;
    table.reserve(std::size_t(blocks) * 8);

    for (u64 first = 0; first < blocks; first += batch) {
        const std::size_t count = std::size_t(std::min<u64>(batch, blocks - first));
        for (std::size_t i = 0; i < count; ++i) {
            const u64 offset = (first + i) * block;
            auto& u = units[i];
            u.in_length = std::size_t(std::min<u64>(block, *size - offset));
            if (!PreadAll(in.Get(), u.in.data(), u.in_length, offset)) {
                return PackStatus::ReadFailed;
            }
            hasher.Update({u.in.data(), u.in_length});
        }
        const auto work = [&](int worker) {
            if (worker != 0) {
                AdoptCallerQos(qos);
            }
            for (std::size_t i = std::size_t(worker); i < count; i += std::size_t(workers)) {
                auto& u = units[i];
                u.out_length = coders[worker]->Encode({u.in.data(), u.in_length}, u.out.data(),
                                                      u.out.size());
            }
        };
        std::vector<std::thread> threads;
        for (int w = 1; w < workers && std::size_t(w) < count; ++w) {
            threads.emplace_back(work, w);
        }
        work(0);
        for (auto& t : threads) {
            t.join();
        }
        for (std::size_t i = 0; i < count; ++i) {
            const auto& u = units[i];
            if ((status = out.Write(u.out.data(), u.out_length)) != PackStatus::Ok) {
                return status;
            }
            std::array<u8, 8> entry{};
            Put32(&entry[0], u32(u.out_length));
            Put32(&entry[4], u32(u.in_length));
            table.insert(table.end(), entry.begin(), entry.end());
        }
        const u64 done = std::min<u64>((first + count) * block, *size);
        if (progress && !progress(done, *size)) {
            return PackStatus::Canceled;
        }
    }

    std::array<u8, 8> table_header{};
    Put32(&table_header[0], SeekTableMagic);
    Put32(&table_header[4], u32(table.size() + SeekFooterSize));
    std::array<u8, SeekFooterSize> footer{};
    Put32(&footer[0], u32(blocks));
    footer[4] = 0;
    Put32(&footer[5], SeekFooterMagic);
    if ((status = out.Write(table_header.data(), table_header.size())) != PackStatus::Ok ||
        (status = out.Write(table.data(), table.size())) != PackStatus::Ok ||
        (status = out.Write(footer.data(), footer.size())) != PackStatus::Ok) {
        return status;
    }
    const u64 total = out.Position();
    const Digest digest = hasher.Finish();
    std::copy(Signature.begin(), Signature.end(), header.begin());
    Put16(&header[0x04], FormatVersion);
    Put16(&header[0x06], u16(HeaderSize));
    Put32(&header[0x08], block);
    Put32(&header[0x0C], u32(blocks));
    Put64(&header[0x10], *size);
    Put64(&header[0x18], HeaderSize);
    Put64(&header[0x20], total - HeaderSize);
    std::copy(digest.begin(), digest.end(), header.begin() + 0x28);
    Put32(&header[0x48], FlagRawFramesInPlace);
    if ((status = out.WriteAt(0, header.data(), header.size())) != PackStatus::Ok ||
        (status = out.Finish()) != PackStatus::Ok) {
        return status;
    }
    if (result) {
        result->input_bytes = *size;
        result->output_bytes = total;
        result->digest = digest;
        result->blocks = u32(blocks);
    }
    return PackStatus::Ok;
}

PackStatus VerifyCompressed(const std::string& path, const PackResult* expected,
                            const PackProgress& progress) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st{};
    if (fd < 0) {
        return PackStatus::VerifyFailed;
    }
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        ::close(fd);
        return PackStatus::VerifyFailed;
    }
    const Reader reader{fd, u64(st.st_size)};
    const auto layout = ParseLayout(reader, nullptr);
    if (!layout || (expected && (layout->content_size != expected->input_bytes ||
                                 layout->digest != expected->digest))) {
        return PackStatus::VerifyFailed;
    }
    auto ctx = std::unique_ptr<ZSTD_DCtx, DCtxDeleter>{ZSTD_createDCtx()};
    if (!ctx) {
        return PackStatus::NoMemory;
    }
    constexpr u64 RunBytes = 8ULL << 20;
    std::vector<u8> run;
    std::vector<u8> plain(layout->block_size);
    Common::Digest::Sha256Stream hasher;
    u32 index = 0;
    while (index < layout->block_count) {
        const u64 start = layout->frame_offsets[index];
        u32 last = index + 1;
        while (last < layout->block_count && layout->frame_offsets[last + 1] - start <= RunBytes) {
            ++last;
        }
        run.resize(std::size_t(layout->frame_offsets[last] - start));
        if (!reader.Read(run.data(), run.size(), start)) {
            return PackStatus::VerifyFailed;
        }
        for (; index < last; ++index) {
            const u8* frame = run.data() + (layout->frame_offsets[index] - start);
            const std::size_t stored =
                std::size_t(layout->frame_offsets[index + 1] - layout->frame_offsets[index]);
            const std::size_t length = layout->BlockLength(index);
            const std::size_t n = ZSTD_decompressDCtx(ctx.get(), plain.data(), length, frame, stored);
            if (ZSTD_isError(n) || n != length) {
                return PackStatus::VerifyFailed;
            }
            if (layout->IsRawFrame(index)) {
                const u8* content = frame + RawHeaderSize(length);
                for (std::size_t at = 0; at < length; at += MaxRawBlock) {
                    const std::size_t n_chunk = std::min<std::size_t>(MaxRawBlock, length - at);
                    if (std::memcmp(content + 3, plain.data() + at, n_chunk) != 0) {
                        return PackStatus::VerifyFailed;
                    }
                    content += 3 + n_chunk;
                }
            }
            hasher.Update({plain.data(), length});
        }
        const u64 done = std::min<u64>(u64(index) * layout->block_size, layout->content_size);
        if (progress && !progress(done, layout->content_size)) {
            return PackStatus::Canceled;
        }
    }
    return hasher.Finish() == layout->digest ? PackStatus::Ok : PackStatus::VerifyFailed;
}

PackStatus EstimateCompressed(const std::string& source, const PackOptions& options, u32 stride,
                              u64* estimated_bytes) {
    if (!ValidOptions(options) || stride == 0 || !estimated_bytes) {
        return PackStatus::Unsupported;
    }
    FileDescriptor in;
    PackStatus status = PackStatus::Ok;
    const auto size = OpenSource(source, in, status);
    if (!size) {
        return status;
    }
    BlockCoder coder{options};
    if (!coder.Valid()) {
        return PackStatus::NoMemory;
    }
    const u32 block = options.block_size;
    const u64 blocks = (*size + block - 1) / block;
    std::vector<u8> input(block);
    std::vector<u8> output(BlockCoder::Bound(block));
    u64 sampled_in = 0;
    u64 sampled_out = 0;
    for (u64 index = 0; index < blocks; index += stride) {
        const u64 offset = index * block;
        const std::size_t length = std::size_t(std::min<u64>(block, *size - offset));
        if (!PreadAll(in.Get(), input.data(), length, offset)) {
            return PackStatus::ReadFailed;
        }
        sampled_in += length;
        sampled_out += coder.Encode({input.data(), length}, output.data(), output.size());
    }
    const double ratio = double(sampled_out) / double(sampled_in);
    *estimated_bytes = HeaderSize + u64(double(*size) * ratio) + 8 + blocks * 8 + SeekFooterSize;
    return PackStatus::Ok;
}

}
